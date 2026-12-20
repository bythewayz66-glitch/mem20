# kiln machine interface — JSON-RPC 2.0 over stdio

An external agent process can drive kiln end to end: author geometry, edit meshes,
frame the camera, set render quality, render and export — and get a structured,
parseable result back from every single call.

```bash
./kiln --rpc        # one JSON-RPC 2.0 request per line on stdin, one response per line on stdout
```

## Why this shape

kiln's op pipeline is already JSON-shaped: `apply_op(Document&, const json& op)`
takes one op object and returns `OpResult{ok, message}`. The machine interface is
therefore a thin JSON-RPC loop that hands op objects **straight to that same
function**, with no allowlist and no translation layer — so it can never fall out
of step with the DSL the REPL accepts, and an op added to `ops.cpp` is reachable
here the moment it compiles.

A Python binding is included as well (`bindings/kiln_rpc.py`), but it is a
*client* of this protocol rather than a second implementation: standard library
only, no compiled extension, no dependencies to install. That keeps one source of
truth for what an op means.

Additive by construction: `--rpc` is a fourth entry point into the same `Session`
and the same `Document`. The CLI, the REPL and the GUI are untouched.

## Framing

- One request per line, one response per line. No server-initiated messages.
- No banner, no prompt, no logging on stdout: **stdout carries protocol JSON and
  nothing else**. Anything diagnostic goes to stderr.
- Trailing `\n` after every response; flushed per line, so a client blocked on
  `read()` is never left waiting on a buffer.
- Requests are JSON-RPC 2.0 objects. A notification (no `id`) gets no response,
  per the spec — except a parse/invalid-request failure, which is always reported.

## Message shapes

### Request

```json
{"jsonrpc": "2.0", "id": 1, "method": "op", "params": {"op": "create", "primitive": "cube", "name": "Box"}}
```

`id` may be any JSON scalar; it is echoed back verbatim.

### Success response

```json
{"jsonrpc": "2.0", "id": 1, "result": {"ok": true, "message": "created Box"}}
```

### Failure response

```json
{"jsonrpc": "2.0", "id": 1, "error": {"code": -32005, "message": "samples 99 is outside [1, 16]",
  "data": {"min": 1, "max": 16, "default": 2}}}
```

Two failure channels, deliberately:

| Channel | Use | Shape |
|---|---|---|
| `error` | protocol-level failure — bad frame, unknown method, bad param, io | `{code, message, data?}` |
| `result.ok = false` | an op *ran* and reported failure | `{ok: false, message, data?}` |

An op that fails does not raise a protocol error, so a client can send a batch and
read an honest success/failure per call. Nothing is ever a silent success.

## Methods

| Method | `params` | `result` |
|---|---|---|
| `op` | one op object | `{ok, message}` |
| `ops` | array of op objects | `{ok, message, data.applied[]}` — stops at the first failure; each entry carries `index` |
| `command` | `"create cube Box"` or `{"line": "..."}` | `{ok, message, data.line}` — the full REPL path: DSL, English, raw JSON, meta commands |
| `describe` | — | the scene summary: `selection`, `edit_mode`, `nodes[]`, `bone_count` |
| `list` | — | `{count, selection, nodes[{index,name,type,selected,t}]}` |
| `info` | `"Box"` or `{"name": "Box"}` or omitted (uses selection) | one node's detail: transform, `faces`, `verts`, `lod`, `lods`, `face_sel`, `edit_mode` |
| `samples` | — to read, or `{"value": N}` | `{samples, min, max, default}` |
| `render` | `{path, width?, height?, samples?}` | `{path, width, height, samples}` |
| `export` | `{path}` | `{path, nodes, meshes}` — glTF/GLB |
| `save` | `{path}` | `{path, session: true}` — whole-session JSON: the scene plus a `_session` record (undo, redo, journal, tick). Written streamed (#581); undo snapshots are stored in-engine as compressed deltas with disk spill past `KILNZ_SNAPSHOT_RAM_MB` (default 256 MB) and written out as plain JSON, so session files stay readable across versions. Journal entries keep op + verdict whole; result payloads over 64 KB are replaced by a named truncation record |
| `open` | `{path}` | `{path, nodes, session_restored}` — a session document restores scene, undo, redo, journal and tick exactly (the P16 agent handoff); a plain scene JSON with no `_session` record loads undoably, like the REPL's `open` |
| `reset` | — | `{nodes: 0}` |
| `ping` | — | `{protocol, version, engine_version, ops, methods[], ready}` (`version` is the wire-protocol envelope, `engine_version` the product version, 6.0.0) |
| `initialize` / `help` | — | full capability payload: method list, all op names, samples range, notes |
| `shutdown` | — | `{bye: true}`, then the loop ends |

A client that has never seen kiln should start with `initialize`: it returns every
op name, every method and the samples range, so a first valid call needs no
out-of-band documentation.

## Op reference

Every op is an object whose `"op"` field names it. The names below are exactly
what `apply_op` dispatches on; `ping`/`initialize` report the same list, and
kiln answers a typo with the list of valid names rather than a bare rejection.

**Session & history**

| op | arguments | example |
|---|---|---|
| `new` | — | `{"op":"new"}` |
| `undo` / `redo` | — | `{"op":"undo"}` |

**Objects**

| op | arguments | example |
|---|---|---|
| `create` | `primitive` (`cube\|plane\|sphere\|cylinder\|cone\|torus\|camera\|light\|sun\|point\|spot\|empty`), `name`, `size`, `translation`, `rotation`, `scale`, `albedo`, `roughness`, `metallic`, `fov`, `intensity`, `range`, `angle` | `{"op":"create","primitive":"cube","name":"Box","size":[1,1,1],"translation":[0,0.5,0]}` — a `spot` primitive creates a Spot light (see `light_add`); `range` is in world units (0 = unlimited) and `angle` is the spot's full cone angle in degrees. |
| `delete` | `target` | `{"op":"delete","target":"Box"}` |
| `duplicate` | `target` | `{"op":"duplicate","target":"Box"}` |
| `rename` | `target`, `to` | `{"op":"rename","target":"Box","to":"Hero"}` |
| `select` | `target` or `id` | `{"op":"select","target":"Box"}` |
| `mode` | `mode` (`object\|face\|edge\|vert`) | `{"op":"mode","mode":"face"}` |
| `parent` | `target`, `parent` | `{"op":"parent","target":"Child","parent":"Root"}` |

**Transforms & materials**

| op | arguments | example |
|---|---|---|
| `move` / `set_translation` | `target`, `translation` | `{"op":"move","target":"Box","translation":[0,1,0]}` |
| `translate` | `target`, `delta` (or `delta` alone in vertex mode) | `{"op":"translate","target":"Box","delta":[0,0.2,0]}` — moves the scene node's transform, not the vertices (vertex mode moves selected verts). The graph node that bakes an offset into vertices is `mesh_translate`, renamed in v4.5 so no name means two operations. |
| `rotate` / `set_rotation` | `target`, `rotation` (degrees) or `delta` | `{"op":"rotate","target":"Box","rotation":[0,45,0]}` |
| `scale` / `set_scale` | `target`, `scale` or `delta` | `{"op":"scale","target":"Box","scale":[1.5,1,1]}` |
| `color` / `set_material` | `target`, `albedo`, `roughness`, `metallic`, `emission`, `sss` (0–1, default 0), `sss_scale` (> 0, default 0.2 world units), `opacity` (0–1, default 1), `alpha_mode` (`opaque\|mask\|blend`, default `opaque`), `alpha_cutoff` (in (0, 1), default 0.5, MASK only), `double_sided` (default false), `normal_scale` (> 0, default 1), `occlusion_strength` (0–1, default 1) | `{"op":"color","target":"Box","albedo":[0.88,0.42,0.18]}` — `sss` is the subsurface-transmission strength (v2.0 P11 slice 2): a backlit slab with `sss` 1 transmits direct light from its exit face attenuated by exp(−thickness/`sss_scale`); 0 is opaque. The PBR fields (v4.0 P5) are the glTF 2.0 core material properties: `opacity` rides as baseColorFactor's alpha, `alpha_mode` writes `alphaMode` (`MASK` carries `alphaCutoff`), `double_sided` writes `doubleSided`, `normal_scale` writes `normalTexture.scale`, `occlusion_strength` writes `occlusionTexture.strength`. Out-of-range values are refused, not clamped. Result carries `warnings` (#584): albedo on a textured material multiplies the texture (tint, glTF baseColorFactor semantics — white shows the texture as-is), and a shared material recolours every sibling using it, named in `shared_with`. |
| `apply` | — | `{"op":"apply"}` — bake the transform |

**Textures**

| op | arguments | example |
|---|---|---|
| `texture_import` | `path`, `slot` (`base_color\|metallic_roughness\|normal\|occlusion\|emissive`, default `base_color`), `material` or `target`, `name`, `role` (`hero\|normal\|modular\|small`, default `normal`) | `{"op":"texture_import","path":"brick.png","target":"Box"}` — loads a real PNG/JPEG, reads width/height from the header, and refuses it when the longest edge exceeds the role's budget (hero 2048, normal/modular 1024, small 512) |
| `texture_create` | `name`, `kind` (`checker\|gradient\|noise`), `size`, `colors` ([[r,g,b],[r,g,b]]), `cells` (checker), `seed`, `octaves` (1-8), `frequency`, `mode` (`fbm\|billow\|ridged`, noise), `slot`, `material` or `target`, `role` | `{"op":"texture_create","name":"T_Checker","kind":"checker","size":256,"cells":8}` — generates a real PNG in memory, so a DSL-built model can be textured with no external file. `noise` is deterministic 2D value-noise fBm through the a→b colour ramp (same seed → byte-identical PNG) |
| `set_texture` | `texture` (name or index), `slot`, `material` or `target`, `texcoord` | `{"op":"set_texture","target":"Box","slot":"base_color","texture":"T_Checker"}` — result carries `warnings` (#584): meshes using the material with no UVs (texture would sample one texel everywhere) and near-black albedo multiplying a `base_color` texture to black are named at assignment time. `texture_import`/`texture_create` with a target carry the same warnings |
| `normal_strength` | `material` or `target`, exactly one of `scale` (> 0) or `target_mean_deg` (in (0, 90)) | `{"op":"normal_strength","target":"Box","target_mean_deg":23.5}` — v4.5 kernel op. Sets the material's `normal_scale` directly (`scale`), or solves it from the PNG normal map so the effective mean angular deviation (texel XY scaled by `normal_scale`, glTF `normalTexture.scale` semantics) hits `target_mean_deg`, measured with the same code the gate judges by. Refuses a flat map (scaling cannot create detail), a JPEG map for solving (no decoder; `scale` still works), and a solve needing scale over 64 (the map is too flat to strengthen honestly). Result carries `normal_scale_before`, `normal_scale`, `mean_deg_before`, `mean_deg` (null when there is no decodable map to measure) |
| `material_merge` | `into`, `from` (material names) | `{"op":"material_merge","into":"Hero","from":"HeroAlt"}` — v4.5 kernel op. Semantics: `into` wins every scalar and PBR property; a texture slot empty on `into` adopts `from`'s texture, a filled slot keeps its own; `texcoord` follows `into` unless `into` had no slots and adopted some, when it takes `from`'s. Nodes using `from` are reassigned to `into`, `from` is removed (material indices remapped), and textures the merge leaves unreferenced are dropped from the store and named in `textures_removed` (undo restores them). Result carries `materials_before`/`materials_after`, `nodes_reassigned`, `slots_adopted`. Material names resolve to the first match (auto-created materials all start named `Material`) |
| `slot_clear` | `material` or `target`, `slot` | `{"op":"slot_clear","target":"Box","slot":"emissive"}` — v4.5 kernel op. Empties one texture slot; clearing an already-empty slot succeeds with `was_set: false`. A texture left unreferenced by the clear is dropped from the store and named in `texture_removed` (undo restores it); a texture another slot still references stays. `set_texture` replacement deliberately does not drop the replaced texture — `slot_clear` is the releasing op |
| `uv_box` | `target`, `scale` (default 1) | `{"op":"uv_box","target":"Box"}` — box projection, one repeat across the mesh bounds per scale unit |
| `uv_planar` | `target`, `axis` (`x\|y\|z`, default `z`), `scale` (default 1) | `{"op":"uv_planar","target":"Ground","axis":"y"}` |
| `uv_unwrap` | `target`, `seams` (`"auto"` default, `"none"`, or a list of `[a, b]` vertex pairs), `padding` (default 0.01) | `{"op":"uv_unwrap","target":"Ball","seams":"auto"}` — seam-based LSCM unwrap (least-squares conformal maps, one chart at a time, shelf-packed into [0,1]^2); returns per-chart area stretch (RMS log stretch), conformal ratio, flipped-triangle and overlap counts, plus CG iterations/residual and the atlas fit scale. The seams used are stored on the mesh (`uv_seams`) and survive save/load, so the unwrap is reproducible. A chart that is a closed surface with no boundary is refused until seams cut it open |
| `uv_report` | `target` | `{"op":"uv_report","target":"Ball"}` — measures the UVs a mesh already carries (same per-chart numbers as `uv_unwrap` returns), so a box/planar layout can be compared against an unwrap. Refuses a mesh with no UVs |
| `texture_bake` | `target`, `source` (mesh node name, default the target), `size` (default 256, 1..2048), `slot` (default `base_color`), `filter` (`nearest\|bilinear`, default `bilinear`), `name` (default `T_Baked`) | `{"op":"texture_bake","target":"BallB","source":"BallA","size":256}` — resamples the source mesh's texture onto the target's UV layout and stores the result as a new PNG texture in the scene (assign it with `set_texture`; the exporters then carry it like any other texture). Same-mesh baking samples the texture at the texel's own UV; cross-mesh baking matches each target texel to the closest point on the source mesh and samples the source UV there. Only PNG sources bake — a JPEG source is refused, because kiln has no JPEG decoder |

Textures are stored as their encoded PNG/JPEG bytes and exported as-is: colour textures are sRGB and data textures are linear by the slot they land in, so an imported texture is never converted and round-trips byte-identically. The GLB exporter links `baseColorTexture`, `metallicRoughnessTexture`, `normalTexture`, `occlusionTexture` and `emissiveTexture`; the OBJ exporter writes `vt` lines, faces as `v/vt/vn`, and a `.mtl` with `map_Kd` / `map_Bump` / `map_Ke` pointing at the texture files it writes alongside the `.obj`; the FBX exporter embeds the diffuse (and normal) texture bytes in the file and links them as `*N` references. The bake path is the one place kiln decodes an image: `decode_png_rgba` expands PNG (grey, RGB, palette, grey+alpha, RGBA; bit depths 1/2/4/8/16) to RGBA8 pixels for sampling, and refuses interlaced PNGs; JPEG sources are refused at the op, never decoded.

Per-material colour space: every material records whether its `albedo` numbers are sRGB or linear (`albedo_space`, visible in `describe`). DSL-authored colours are sRGB; glTF and FBX imports record linear, because both formats store their factors/colours linear. Exporters convert only sRGB-stored albedo — GLB `baseColorFactor` / `emissiveFactor` are linear, FBX diffuse is linear, MTL `Kd` is sRGB — so an imported material re-exported keeps its factor instead of darkening (0.477 -> 0.193 before this tracking existed).

**Selection**

| op | arguments | example |
|---|---|---|
| `select_faces` | `target`, `region` (`top\|bottom\|left\|right\|front\|back\|all`) or `faces[]` | `{"op":"select_faces","target":"Box","region":"top"}` |
| `select_edges` | `region`, `axis`, or `edges[[a,b]]` | `{"op":"select_edges","axis":"y"}` |
| `select_edge_loop` / `select_edge_ring` | `region` / `axis` | `{"op":"select_edge_ring","axis":"y"}` |
| `select_verts` / `select_vertices` | `region` or `verts[]` | `{"op":"select_verts","region":"top"}` |
| `grow` / `select_more` / `invert` / `linked` | — | `{"op":"grow"}` |

**Mesh editing**

| op | arguments | example |
|---|---|---|
| `extrude` | `amount`, `region?`, `target?` | `{"op":"extrude","amount":0.5,"region":"top"}` |
| `inset` | `amount`, `region?` | `{"op":"inset","amount":0.15}` |
| `bevel` | `amount`, `region?` | `{"op":"bevel","amount":0.12}` |
| `loop_cut` / `loopcut` | `cuts`, `axis` | `{"op":"loop_cut","cuts":1,"axis":"y"}` |
| `delete_faces` | `region` | `{"op":"delete_faces","region":"bottom"}` |
| `subdivide` / `subdiv` | `cuts`, `region` | `{"op":"subdivide","cuts":1}` |
| `merge` / `weld` | `distance?` | `{"op":"weld","distance":0.001}` |
| `weld_distance` | `distance` | `{"op":"weld_distance","distance":0.002}` — true-distance weld (#584): vertices merge on measured distance <= `distance` (spatial hash, neighbouring cells), not grid quantisation; corner UVs travel with kept faces. Result carries `verts_before/after`, `holes_before/after`, `watertight`; refusal names the hole count present |
| `fill` | — | `{"op":"fill"}` |
| `mirror` | `axis` | `{"op":"mirror","axis":"x"}` |
| `solidify` | `thickness` | `{"op":"solidify","thickness":0.08}` |
| `array` | `count`, `axis`, `spacing` or `offset` | `{"op":"array","count":4,"axis":"x","spacing":1.2}` |
| `spin` | `steps`, `angle`, `axis` | `{"op":"spin","steps":8,"angle":360,"axis":"y"}` |
| `bridge` | — | `{"op":"bridge"}` |
| `join` | `other` | `{"op":"join","other":"Sphere"}` |
| `ground` / `to_ground` | — | `{"op":"ground"}` — drop onto y=0 |
| `origin` | — | `{"op":"origin"}` |
| `triangulate` / `poke` / `flip` / `dissolve` | — | `{"op":"triangulate"}` |
| `duplicate_faces` | `amount` | `{"op":"duplicate_faces","amount":0.2}` |
| `separate` | — | `{"op":"separate"}` |
| `smooth` | `factor`, `iters` (alias `iterations`) | `{"op":"smooth","factor":0.5,"iters":2}` — coincident unwelded vertices move as one (#584), so smooth-before-weld no longer tears holes open. Result carries `holes_before/after`, `watertight`, and warns if holes increased |
| `push` | `amount` | `{"op":"push","amount":0.1}` |
| `sphere` / `to_sphere` | `factor` | `{"op":"sphere","factor":1}` |
| `flatten` | `axis` | `{"op":"flatten","axis":"y"}` |
| `randomize` | `amount` | `{"op":"randomize","amount":0.05}` |
| `bisect` | `axis`, `distance` | `{"op":"bisect","axis":"y","distance":0}` |
| `snap` | `grid` | `{"op":"snap","grid":0.1}` |
| `split` / `connect` | — | `{"op":"split"}` |
| `boolean` | `mode` (`union\|difference\|intersect`), `other` (node name), `resolution` | `{"op":"boolean","mode":"union","other":"Sphere"}` |
| `boundary` | — | `{"op":"boundary"}` — counts boundary faces |
| `subdivide_surface` / `subsurf` / `catmull_clark` | `levels` (1-4) or `amount` | `{"op":"subsurf","levels":2}` |
| `decimate` | `ratio` (0,1), `method` (`qem\|cluster`, default `qem`) | `{"op":"decimate","ratio":0.5}` |
| `displace` | `amplitude`, `frequency`, `seed`, `octaves` (1-8), `direction` (`normal`) | `{"op":"displace","amplitude":0.1,"frequency":2}` |
| `extrude_individual` | `amount` (needs a face selection) | `{"op":"extrude_individual","amount":0.2}` |
| `flip` / `flip_normals` | — (uses the face selection) | `{"op":"flip_normals"}` |
| `symmetrize` / `mirror_symmetry` | `axis` (`x\|y\|z`) | `{"op":"symmetrize","axis":"x"}` |
| `recalc_normals` | — | `{"op":"recalc_normals"}` |
| `remesh` | `target` (face count) or `resolution` | `{"op":"remesh","target":2000}` |
| `retopo` | `target` (mesh node) or selection, `count` (target triangles, default 1000) or numeric `target`, `max_planarity` (default 0.05) | `{"op":"retopo","target":"Ball","count":500}` — voxel surface-nets extraction to the target count, triangle pairing into near-planar convex quads, then surface-projected Laplacian relaxation; reports faces/tris/quads/quad ratio, volume before/after and error %, watertight, worst triangle aspect before/after. UVs, skin, LOD levels and the modifier stack do not survive; refuses open and non-manifold meshes |
| `rotate_verts` | `rotation` or `delta` (degrees) | `{"op":"rotate_verts","rotation":[0,45,0]}` |
| `scale_verts` | `scale` or `factor` | `{"op":"scale_verts","factor":1.2}` |
| `sculpt` | `target` (mesh node) or selection, `brush` (`grab\|smooth\|inflate`), `center` ([x,y,z], default mesh centre), `radius` (> 0), `strength` (0..1), `direction` ([x,y,z], grab), `iterations` (1-8, smooth) | `{"op":"sculpt","target":"Ball","brush":"inflate","center":[0,0.5,0],"radius":0.6,"strength":0.1}` — falloff `(1-(d/r)^2)^2`; grab pulls along `direction`, smooth is Laplacian, inflate moves along vertex normals. Only positions move, so topology and watertightness cannot break; reports affected verts, max/mean displacement in world units, watertight. Undoable through the normal undo path |
| `shear_verts` | `axis`, `factor` or `amount` | `{"op":"shear_verts","axis":"x","factor":0.3}` |
| `separate_parts` / `separate_loose` | — | `{"op":"separate_parts"}` |
| `shade_smooth` / `shade_flat` | — | `{"op":"shade_smooth"}` |
| `shrinkwrap` | `target` (mesh node), `weight` (0,1] | `{"op":"shrinkwrap","target":"Body","weight":1}` |
| `wireframe` | `thickness` or `amount` | `{"op":"wireframe","thickness":0.02}` |

**Rigging & animation**

| op | arguments | example |
|---|---|---|
| `rig` | `kind` (`biped\|quadruped\|avian\|insect\|serpent\|face`), `pose` (`tpose\|apose`) | `{"op":"rig","kind":"biped","pose":"tpose"}` |
| `bind` | — | `{"op":"bind"}` |
| `pose` | `target` (bone name), `rotation` | `{"op":"pose","target":"UpperArm.L","rotation":[0,0,40]}` |
| `rest` | — | `{"op":"rest"}` |
| `control_rig` | `mode` (`fk\|ik\|both`, default `ik`) | `{"op":"control_rig","mode":"ik"}` — creates `CTRL_<bone>` Empty nodes at the bones' world positions: every bone for `fk`, hands/feet/head/hips (plus wing/tail tips) for `ik`. A control is driven with `control_drive`. |
| `control_drive` | `control` (`CTRL_<bone>`), `translation` and/or `rotation` | `{"op":"control_drive","control":"CTRL_Foot.L","translation":[0.1,0.13,0.05]}` — a hand/foot control drives its bone through two-bone IK to the control's position; any other control copies its world transform onto its bone. |
| `constraint_add` | `type` (`parent\|point\|orient\|aim`), `target` (bone), `source` (node), `weight` (0..1, default 1) | `{"op":"constraint_add","type":"point","target":"Head","source":"Target"}` — stored in the scene, serialised in scene JSON, evaluated by `constraint_apply` and after every `set_frame`. |
| `constraint_apply` | — | `{"op":"constraint_apply"}` — evaluates every stored constraint in order; returns `applied` and `skipped` (missing target/source). |
| `foot_plant` | `target` (foot bone, or `feet` for all), `ground` (default 0) | `{"op":"foot_plant","target":"feet","ground":0.13}` — two-bone IK toward (foot.x, ground, foot.z); fails naming the residual when the leg cannot reach the plane. |
| `weight_cleanup` | `target` (optional mesh node; default the selected mesh, else the first mesh), `mode` (`smooth\|normalise\|prune\|all`, default `all`), `threshold` (default 0.01), `iterations` (default 1) | `{"op":"weight_cleanup","mode":"all"}` — smooths weights with face neighbours, binds all-zero vertices to their nearest joint, prunes weights below threshold, renormalises; returns before/after zero-weight counts, worst weight-sum deviation, pruned and changed counts. Fails if any vertex still does not sum to 1. `target` (v4.0 P4) makes the op addressable, so the gate's rig findings can fix through it. |
| `rig_check` | — | `{"op":"rig_check"}` — the rigging build gate: every skinned vertex's weights sum to 1, no zero-weight verts, no bad joint slots, every bone bound to a skinned mesh. Fails with the counts when any check fails. Since v4.0 P4 it also runs inside `gate_validate` whenever the scene has a skinned mesh (bad weights fail the gate, unbound bones warn), and `gate_fixable` fixes bad sums and zero weights through `weight_cleanup` in `normalise` mode. |
| `mocap_import` | `path` | `{"op":"mocap_import","path":"walk.bvh"}` — reads the animations of a BVH / FBX / any assimp-readable file into named clips (no geometry). Returns `clips`, `tracks`, `keys`, `fps`, `dropped_static` (constant Location/Scale tracks assimp fills per joint with the rest offset / identity scale — dropped, because applying one would set a bone's pose offset to its own rest offset), and `unmatched` channel names (nodes not in this scene; `retarget` reports those as dropped). |
| `shape` | `name`, `value` | `{"op":"shape","name":"smile","value":1}` |
| `clip_create` | `name`, `fps` | `{"op":"clip_create","name":"Walk","fps":24}` |
| `clip_list` | — | `{"op":"clip_list"}` |
| `clip_set` | `name` | `{"op":"clip_set","name":"Walk"}` |
| `clip_delete` | `name` | `{"op":"clip_delete","name":"Walk"}` |
| `key` | `target`, `frame`, `channel` (`location\|rotation\|scale`), `location` / `rotation` / `scale`, `interp` (`step\|linear\|bezier`), `ease` (see `ease_eval`), `in_tan`/`out_tan` | `{"op":"key","target":"Box","frame":1,"channel":"location","location":[0,0,0]}` |
| `set_frame` / `frame_at` | `frame` | `{"op":"set_frame","frame":12}` — evaluates active clip, then NLA strips in order, then drivers, then constraints. Reports `driven` channel count. |
| `retarget` | `clip`, optional `map` (object: source bone name → rig bone name) | `{"op":"retarget","clip":"Walk"}` — renames tracks by `map` before the name match, so mocap whose joint names differ from the rig's is not dropped wholesale; reports `mapped` and `dropped`. |
| `ease_eval` | `ease?`, `u?` (0..1) | `{"op":"ease_eval","ease":"cubic_out","u":0.5}` — 0.875 by the analytic definition. No arguments lists all 28 easings (sine/quad/cubic/quart/expo/circ/back/bounce/elastic in/out/inout, plus `none`). Read-only. |
| `curve_report` | `clip?` (default active), `target?`, `channel?`, `frame?` | `{"op":"curve_report","clip":"bob","frame":6}` — every f-curve with its keys (frame, value, interp, ease, in/out tangents) and, with `frame`, the sampled value. Read-only. |
| `curve_edit` | `action` (`delete\|move\|set_value\|set_interp\|set_ease\|set_tangents\|scale_time\|offset_time`), `target`, `channel`, `frame`, plus `to_frame` / `value` / `interp` / `ease` / `in_tan`+`out_tan` / `factor`+`anchor` / `offset` | `{"op":"curve_edit","action":"set_ease","target":"Box","channel":"location","frame":1,"ease":"cubic_out"}` — f-curve editing as data. `scale_time`/`offset_time` compute every new frame first and refuse on a key collision, leaving the curve unchanged. |
| `driver_add` | `name`, `source`, `target`, `source_channel`/`target_channel` (`location\|rotation\|scale`), `source_axis`/`target_axis` (`x\|y\|z`), `mode` (`linear\|square\|sqrt\|sine\|abs`), `scale`, `offset`, `min_value`/`max_value` (clamp) | `{"op":"driver_add","name":"gear","source":"Wheel","source_channel":"rotation","source_axis":"x","target":"Axle","target_channel":"rotation","target_axis":"x","scale":-0.5}` — one channel component computed from another by a named expression (sine takes degrees; square/sqrt are signed). Cycles are refused at add time; evaluation is in dependency order after the clip/NLA sample in `set_frame`. Bone scale cannot be driven (no pose scale). |
| `driver_remove` / `driver_report` / `driver_eval` | `name` / — / — | `{"op":"driver_eval"}` — applies every enabled driver to the live nodes now, reporting `applied`/`skipped`. |
| `nla_add` | `name`, `clip`, `start`, `repeat` (>0), `weight` (0..1), `fade_in`/`fade_out` (frames), `blend` (`replace\|additive`) | `{"op":"nla_add","name":"wave","clip":"Wave","start":10,"weight":0.5,"fade_in":6,"blend":"additive"}` — a clip placed on the timeline, blended over the active clip and lower strips in stack order. Replace lerps by influence (weight ramped by fades); additive adds the clip's delta from its first frame, so there is no jump at strip start. Repeat loops at clip speed; the exact final frame of an integer repeat is the clip end. |
| `nla_remove` / `nla_set` / `nla_report` | `name` / `name` + fields (`start`, `repeat`, `weight`, fades, `blend`, `enabled`, `move` index) / `frame?` | `{"op":"nla_report","frame":12}` — strips with placed range and influence/local frame at the given frame. |
| `anim_bake` | `name`, `source` (`stack\|clip`), `clip?`, `start`/`end`/`step`, `drivers` (bool) | `{"op":"anim_bake","name":"baked","source":"stack","drivers":true}` — samples the stack (active clip + NLA, optionally drivers) into a plain linear clip, one key per sampled frame plus the exact end frame. This is how easing, NLA and drivers reach glTF, which carries none of them; loss prediction names all three until baked. |
| `motion_path` | `target` (node or rig-root bone), `name`, `waypoints` ([x,y,z] list), `frames` (2..960), `start`, `closed`, `ease`, `face_direction` (default true), `fps` | `{"op":"motion_path","target":"Hips","name":"patrol","frames":96,"closed":true,"waypoints":[[0,1,0],[2,1,0],[2,1,2],[0,1,2]]}` — keys location (pose offset for a root bone) along an arc-length-parameterized Catmull-Rom spline, so equal frames move equal distances; rotation yaw faces travel direction (+Z forward), unwrapped for continuity. Reports measured path length and min/max step. |
| `ik` / `ik_two_bone` | `target` (bone), `at` (position) | `{"op":"ik_two_bone","target":"Hand.L","at":[0.5,1,0]}` |
| `skin` | `bones` (list of bone names; omit to bind every bone) | `{"op":"skin","bones":["Hips","Spine"]}` — binds every vertex to up to four bones with smooth falloff weights; `inv_bind` is the inverse of each bone's rest matrix (the same values `bind_mesh` computes), so at rest the skinning palette is identity and a skinned mesh keeps its shape in GLB/FBX exports — identity matrices would bake each bone's rest translation into the vertices (Dec 9, 2026 fix; a +/-0.5 sphere skinned to bones at x +/-0.4 used to export stretched to x +/-0.9) |

**Curves, text, metaballs, volumes, clouds (v4.0 P8)**

| op | arguments | example |
|---|---|---|
| `text_create` | `text`, `name`, `size` (em height, world units), `depth`, `font?` (.ttf path; default DejaVu/Liberation/Noto search) | `{"op":"text_create","text":"Kilnz","name":"Sign","size":1.0,"depth":0.2}` — extruded watertight mesh from a real TrueType font file (cleanroom glyf/cmap/hmtx/kern reader, quadratic outlines flattened and triangulated with holes). Baseline at y=0, extrusion +Z. Kern-table kerning; no GPOS, no hinting, no CFF. Missing codepoints use .notdef and are counted, never dropped; a missing font file is refused by name. Reports advance, cap height, triangles, volume, watertight. |
| `metaball_create` | `name`, `threshold`, `balls` ([{center, radius, strength}]) | `{"op":"metaball_create","name":"Blob","threshold":0.5,"balls":[{"center":[0,0.5,0],"radius":1.0}]}` — implicit field set: sum of strength*(1-(d/r)^2)^2 inside each radius, exactly 0 outside. Negative strength carves. |
| `metaball_add` | `set`, `center`, `radius`, `strength` | `{"op":"metaball_add","set":"Blob","center":[0.8,0.5,0],"radius":0.8}` |
| `metaball_field` | `set`, `point` | `{"op":"metaball_field","set":"Blob","point":[0,0.5,0]}` — analytic field value and gradient at a point. Read-only. |
| `metaball_polygonize` | `set`, `name?`, `resolution` (8..192) | `{"op":"metaball_polygonize","set":"Blob","resolution":64}` — threshold isosurface by scalar-field surface nets with interpolated crossings; reports triangles, volume, watertight, clipped_by_bounds. |
| `cloud_create` | `name`, `center`, `size`, `density`, `albedo`, `g`, `noise` (0..1), `coverage` (0..<1), `frequency`, `octaves`, `seed`, `falloff` | `{"op":"cloud_create","name":"Cumulus","center":[0,3,0],"size":[6,2,4],"density":1.5,"coverage":0.3}` — bounded heterogeneous volume: fBm value-noise extinction in a box with edge falloff. The path tracer renders it by delta tracking; shadow rays (Sun included) attenuate by exp(-tau) via deterministic quadrature. Noise 0 + falloff 0 is a constant box reproducing Beer-Lambert exactly. |
| `cloud_density` | `cloud`, `point` | `{"op":"cloud_density","cloud":"Cumulus","point":[0,3,0]}` — sigma_t at a point, deterministic. Read-only. |
| `cloud_report` | `cloud` | `{"op":"cloud_report","cloud":"Cumulus"}` — measured mean density and per-axis centre optical depth + transmittance. Read-only. |
| `curve_measure` | `curve` | `{"op":"curve_measure","curve":"Rail"}` — NURBS arc length (converged polyline) and bounds padded by measured chord bulge. Read-only. |
| `curve_mesh` | `curve`, `name?`, `radius`, `sides` (3..128), `stations` (2..4096) | `{"op":"curve_mesh","curve":"Rail","radius":0.05,"sides":12,"stations":64}` — capped bevel tube along the curve, arc-length stations, parallel-transport frames; closed curves wrap without caps. Reports length, triangles, volume, watertight. |
**Physics (v4.0 P12)**

Fixed-step deterministic CPU simulation, double precision. A simulation is a pure function of its spec (the journal records the spec, so replay re-runs it); it mutates the scene only when it bakes a clip or writes a node. Force fields (`fields`: [{kind, vector, center, axis, strength, radius}]) are analytic accelerations shared by every solver: `gravity`/`wind` constant vector, `wind_drag` strength*(vector-velocity), `drag` -strength*velocity, `vortex` strength*tangent/(1+r), `attractor` strength*unit(center-p)/(1+d^2) (negative repels); `radius` > 0 is a hard cutoff from `center`.

| op | arguments | example |
|---|---|---|
| `physics_field` | `kind`, `point`, `velocity`, `vector`, `center`, `axis`, `strength`, `radius` | `{"op":"physics_field","kind":"vortex","point":[1,0,0],"strength":2}` — acceleration of one field at a point, exact by definition. Read-only. |
| `physics_rigid` | `bodies` ([{name, shape sphere\|box, position, velocity, rotation, angular_velocity, mass, radius, half_extents, restitution, friction, damping, static}]), `planes`, `ground` (default true), `constraints` ([{kind distance\|spring, a, b, anchor, rest_length, stiffness, damping}]), `fields`, `gravity`, `dt`, `steps`, `sample_every`, `bake_clip`, `fps`, `apply` | `{"op":"physics_rigid","bodies":[{"name":"Ball","position":[0,2,0],"radius":0.5,"restitution":0.8}],"steps":480,"bake_clip":"drop"}` — velocity-Verlet rigid bodies with inertia, sequential-impulse contacts (sphere-sphere, sphere-box, box-box SAT, shapes vs planes), restitution and Coulomb friction; distance constraints are rigid rods (pendulum), springs are Hooke forces. Reports final state, contacts, max penetration, energy and momentum before/after. `bake_clip` keys location+rotation per body (creating mesh nodes for bodies that have none) so the motion ships in GLB; `apply` moves nodes to the final state. Box-box contacts build a clipped manifold (v4.5 slice 5) and the solver is accumulated sequential impulses with resting-contact damping, so stacks rest stably; no mesh-mesh collision, no CCD. `solver_iterations` defaults to 10. |
| `physics_cloth` | `nx`, `ny`, `spacing`, `origin`, `axis_u`, `axis_v`, `pin_edge` (top\|corners\|none), `pins`, `colliders` ([{kind plane\|sphere, normal, offset, center, radius, friction}]), `ground`, `fields`, `gravity`, `dt`, `steps`, `iterations`, `damping`, `thickness`, `node`, `bake_clip`, `fps` | `{"op":"physics_cloth","nx":11,"ny":11,"pin_edge":"top","steps":240,"node":"Curtain","bake_clip":"drape"}` — PBD cloth grid, structural/shear/bend distance constraints, plane/sphere colliders. Reports max constraint error, mean/max speed, bounds, collider clearance and final positions. `node` writes the final mesh; `bake_clip` writes frame-zero mesh + shape keys + a morph-weights clip that exports to GLB morph targets. |
| `physics_soft` | `target` (mesh node; omit for a generated sphere with `radius`/`center`), `pressure`, `volume_stiffness`, `edge_stiffness`, `pins`, `colliders`, `ground` (default true), `fields`, `gravity`, `dt`, `steps`, `iterations`, `damping`, `node`, `bake_clip`, `fps` | `{"op":"physics_soft","radius":0.5,"center":[0,1,0],"pressure":0.1,"steps":240,"node":"Jelly","bake_clip":"squash"}` — PBD soft body: mesh-edge distance constraints plus a volume constraint whose target is rest*(1+pressure). Reports volume before/after and ratio, max edge strain, speeds, clearance. Bake is the same morph-target path as cloth. |
| `physics_particles` | `origin`, `direction`, `speed`, `speed_spread`, `spread_deg`, `rate`, `burst`, `lifetime`, `lifetime_spread`, `drag`, `fields`, `gravity`, `planes`, `ground`, `restitution`, `friction`, `dt`, `steps`, `seed`, `sample_every`, `bake_clip`, `node_prefix`, `particle_size`, `fps` | `{"op":"physics_particles","burst":100,"rate":60,"lifetime":2,"seed":7,"steps":240,"bake_clip":"sparks"}` — seeded emitter (splitmix64; same seed replays bit-identically), cone spread, lifetime, drag, force fields, plane bounce. Reports emitted/alive/dead, alive samples, mean/bounds, a position hash and final positions. `bake_clip` (cap 256 particles) creates one small sphere node per particle with location+scale keys (scale 0 before birth/after death). |


**Sequencer + motion tracking (v4.0 P14)**

The sequencer is a strip timeline stored on the scene (serialized in scene JSON, so save/load, undo and the journal round-trip it). Strip kinds: `scene` (the live scene posed by `apply_frame` at a mapped scene frame, through a named camera node or the active camera), `color` (solid sRGB colour), `image` (a scene PNG texture, nearest-neighbour stretched to the frame; JPEG textures are refused — the engine has no JPEG decoder) and `audio` (a WAV file with `gain` and `source_offset_s`, v4.5 slice 5). Strips sit on numbered channels and composite bottom-up alpha-over on black; per-strip `opacity` plus `fade_in`/`fade_out` ramps express transitions — a crossfade is the incoming strip on a higher channel fading in over whatever is beneath it (fade-in alpha at frame f is (f-start+1)/fade_in on the first fade_in frames, fade-out mirrors it). Timeline frames are 1-based; a scene strip maps timeline frame f to scene frame `source_in + round((f-start)*speed)`. Audio strips mix sample-accurately against the frame grid (frame f starts at sample round((f-1)*sample_rate/fps); `seq_config` sets `sample_rate`/`channels`), with per-sample fade ramps mirroring the picture alpha rule; `seq_render` muxes the mix into the AVI as a PCM stream and/or writes a WAV sidecar (`audio_path`), reporting peak and clipped-sample count. WAV input is PCM 8/16/24/32-bit or float, 1-2 channels; compressed files are refused by name. With no audio strips, `seq_report`/`seq_render` report audio "none" and the AVI is picture-only. Motion tracking is classical colour template tracking: a damped Lucas-Kanade (KLT) step from the constant-velocity prediction, verified by colour normalised cross-correlation (zero-mean template per channel, one correlation over the concatenated RGB patch), with a global NCC search as the recovery path when the local step fails or scores under `min_score`, parabolic subpixel peak refinement on that path, a `lost` flag under the score floor, and a widening recovery search after a lost frame. Colour is load-bearing: distinct albedos can be luminance-matched, so a grayscale tracker sees real features as flat. The template is re-extracted from each tracked frame by default (`update_template: false` keeps the first-frame template); `track_validate` measures the drift either way. Track interior surface points on texture: geometric corners and points that get occluded are measured failure modes (their patch content itself changes as the camera moves). Scene strips and scene footage render through the software preview, which samples base-colour PNG textures (bilinear, repeat wrap, perspective-correct UVs, TEXCOORD_0) since this slice. Footage is rendered scene frames or supplied PNG files. `track_camera` solves the camera by Levenberg-Marquardt PnP over the software renderer's exact projection (camera_view + perspective, pixel = (ndc*0.5+0.5)*size) from tracked points plus known 3D points, roll included (v4.5 slice 5: roll lives in `rotation_deg.z`, both renderers honour it, `init_roll_deg` seeds the solve, bake writes roll into the rotation track). `track_validate` measures tracker drift and solve error (including `mean_roll_error_deg`, with `roll_start_deg`/`roll_end_deg` ground truth) on synthetic footage along a known camera path, with ground truth from the renderer's own projection.

| op | arguments | example |
|---|---|---|
| `seq_config` | `fps` (1–240), `width`, `height` (16x16..1920x1080), `sample_rate` (8000–192000, default 48000), `channels` (1\|2, default 2) | `{"op":"seq_config","fps":24,"width":320,"height":180}` — timeline rate and frame size. Mutating. |
| `seq_add` | `name`, `kind` (`scene\|color\|image\|audio`), `channel`, `start`, `duration`, `source_in`, `speed`, `camera`, `color`, `texture`, `opacity`, `fade_in`, `fade_out`, `path`/`gain`/`source_offset_s` (audio) | `{"op":"seq_add","name":"ShotB","kind":"scene","start":41,"duration":48,"camera":"CamB","channel":1,"fade_in":8}` — place one strip; an 8-frame crossfade over the strip beneath. Duplicate names, unknown cameras and unknown textures are refused by name. Mutating. |
| `seq_remove` | `name` | `{"op":"seq_remove","name":"ShotB"}` — remove one strip. Mutating. |
| `seq_report` | — | `{"op":"seq_report"}` — the exact cut list: timeline frames, duration, per-strip placed range and mapped scene in/out, top-strip runs, gap frames, same-channel overlaps. Read-only. |
| `seq_render` | `path` (MJPEG AVI, PCM audio muxed when audio strips exist), `frames_dir` (PNG frames), `audio_path` (WAV sidecar), `start_frame`, `end_frame` | `{"op":"seq_render","path":"cut.avi"}` — render the timeline (cap 3600 frames per call) with exact frame counts, per-strip top-frame counts, gap frames and an FNV-1a hash of the AVI; deterministic, same timeline same hash. Read-only (writes files only). |
| `track_points` | `seeds` ([{name, x, y}] first-frame pixels), `source` (`scene\|files`), `camera`, `frame_start`, `frame_end`, `frame_step`, `files` (PNG paths), `width`, `height`, `template_radius` (5), `search_radius` (24), `min_score` (0.7), `store` | `{"op":"track_points","seeds":[{"name":"corner","x":120.5,"y":80.5}],"frame_start":1,"frame_end":48,"store":"shot1"}` — per-point per-frame position/score/lost; a featureless seed is refused by name. Read-only unless `store` saves the record for `track_camera`. |
| `track_camera` | `track` (stored record) or `tracks` (inline), `points3d` ({name: [x,y,z]}), `init_eye`, `init_target`, `init_roll_deg`, `fov_deg`, `width`, `height`, `bake_clip`, `bake_camera` | `{"op":"track_camera","track":"shot1","points3d":{"corner":[0.5,1,0]},"init_eye":[4,2,6],"bake_clip":"solved"}` — LM PnP per frame (sequential init), reprojection RMS in pixels; frames with fewer than 4 known points are reported unsolved with the reason. `bake_clip` writes a camera node + location/rotation clip. Read-only without `bake_clip`. |
| `track_validate` | `points3d` ([{name, point}]), `eye_start`, `eye_end`, `target`, `frames`, `width`, `height`, `fov_deg`, `template_radius`, `search_radius`, `min_score`, `init_offset` | `{"op":"track_validate","points3d":[{"name":"corner","point":[0.5,1,0]}]}` — synthetic footage along a known path; reports tracker drift (mean/max px), lost frames, and camera eye/forward error solved from tracked points and from ground-truth projections (the solver-only floor). Read-only. |

**FreeCAD tail (v4.0 P15)**

Draft, Path/CAM, Robot, BIM, Inspection and Measure. STEP/IGES already existed (Family H faceted subset), as did the sketch solver, solid kernel, geometry-intelligence measures and character rigging; this slice builds the remaining tail in Kilnz's own idiom. Drafts, robots and BIM quantity records are stored on the scene (serialized in scene JSON, so save/load, undo and the journal round-trip them). Draft dimensions carry values measured from their endpoints. CAM G-code is millimetres (scene metres x1000, stated in the result); arcs are segmented into linear moves so the points list and the program describe the same path, and no machine is controlled. Robot IK is position-only damped least squares with joint limits; an unreachable target reports `converged: false` with the measured error. BIM analytic volume is reported beside measured mesh volume. Inspection deviation is closest-surface (sample vertices against reference triangles, world space), signed by the reference face normal.

| op | arguments | example |
|---|---|---|
| `draft_create` | `name`, `plane` (`xy\|xz\|yz`), `origin` | `{"op":"draft_create","name":"Plan"}` — named 2D entity set on a plane. Duplicate names refused. Mutating. |
| `draft_add` | `draft`, `kind` (`line\|rectangle\|circle\|arc\|polyline\|dimension\|annotation`), `points`, `corner`, `size`, `center`, `radius`, `a0`, `a1`, `closed`, `from`, `to`, `offset`, `at`, `text` | `{"op":"draft_add","draft":"Plan","kind":"rectangle","corner":[0,0],"size":[4,3]}` — perimeter 14, area 12. A dimension's `value` is measured from its endpoints. Zero-length/zero-radius entities refused. Mutating. |
| `draft_report` | `draft` | `{"op":"draft_report","draft":"Plan"}` — entity count, total geometry length (dimensions/annotations excluded), closed area, bounds, per-entity measured length/area. Read-only. |
| `draft_export` | `draft`, `path`, `format` (`svg\|dxf`) | `{"op":"draft_export","draft":"Plan","path":"plan.svg","format":"svg"}` — real SVG (y-flipped, viewBox from measured bounds) or minimal DXF ENTITIES. Read-only (writes file only). |
| `cam_toolpath` | `mode` (`profile\|pocket\|drill`), `shape` (`rectangle\|circle`), `center`, `size`, `radius`, `tool_diameter`, `depth`, `stepdown`, `feed`, `plunge_feed`, `spindle`, `safe_z`, `stepover`, `inside`, `points` (drill), `path` (.nc) | `{"op":"cam_toolpath","mode":"pocket","shape":"rectangle","size":[0.2,0.1],"tool_diameter":0.01,"depth":0.03,"stepdown":0.01,"feed":800,"spindle":12000}` — tool-centre path inset by tool radius, 3 passes to -0.03, points + cut length + time estimate + mm G-code (G21/G90/M3/G1/M5/M30). Tool larger than the profile/pocket refused. Read-only. |
| `robot_create` | `name`, `base`, `joints` ([{axis, length or link, min_deg, max_deg, angle_deg}]) | `{"op":"robot_create","name":"Arm","joints":[{"axis":"z","length":1},{"axis":"z","length":1}]}` — serial chain, reach 2. Mutating. |
| `robot_fk` | `robot`, `angles_deg` | `{"op":"robot_fk","robot":"Arm","angles_deg":[90,-90]}` — joint positions and end effector (1,1,0), exact composition. Read-only. |
| `robot_ik` | `robot`, `target`, `seed_deg`, `tolerance`, `max_iterations` | `{"op":"robot_ik","robot":"Arm","target":[1,1,0]}` — damped least squares, joint limits clamped; reports angles, end effector, measured error, iterations, converged. Read-only. |
| `bim_element` | `name`, `kind` (`wall\|slab\|column\|beam`), `length`, `height`, `thickness`, `width`, `at`, `rotation_deg`, `openings` ([{x,width,height,sill}], wall) | `{"op":"bim_element","name":"Wall1","kind":"wall","length":6,"height":3,"thickness":0.2,"openings":[{"x":1,"width":1,"height":2.1,"sill":0}]}` — mesh node with real opening cutouts; analytic volume beside measured mesh volume, face/net-face/opening areas. Overlapping or out-of-wall openings refused. Mutating. |
| `bim_report` | — | `{"op":"bim_report"}` — element records, total volume, totals by kind. Read-only. |
| `inspect_deviation` | `mesh`, `reference`, `tolerance` | `{"op":"inspect_deviation","mesh":"Part","reference":"Ref","tolerance":0.001}` — closest-surface deviation of sample vertices: max/RMS/mean, signed mean, within-tolerance %, worst point. Read-only. |
| `measure_query` | `kind` (`distance\|angle\|length\|area\|volume`), `points`, `a`, `b`, `mesh`, `curve` | `{"op":"measure_query","kind":"distance","points":[[0,0,0],[3,4,0]]}` — 5 m. Angle in degrees (vertex middle); area/volume from world triangles; length polyline or NURBS curve arc length. Read-only. |


**Collaborative agent modelling (beyond v3.0)**

Several named actors building one scene through the shared journal. Family D already had actors, locks, leases, forks and receipts; this layer adds modelling together in one scene: presence, submission against a journal head, touch-set conflict detection, per-actor undo, and journal reconstruction. `collab_join`/`collab_leave` register presence on the scene; `collab_presence` reports who is present, each actor's last journaled action, and the journal head (length + hash) to base work on. `collab_submit` takes an actor, the journal length their batch was authored against (`base`, optionally pinned with `base_hash`), and an op batch: `base` equal to the head fast-forwards; a stale base merges when the batch touches disjoint objects from every mutating entry that landed since, applying on top in journal order (the one deterministic merge order), and refuses naming every conflict (object, intervening journal index, actor, op, submission) when it does not. Refused submissions apply nothing and are journaled with their conflict record in the entry data — conflicts are first-class data, readable back through `collab_log`. Touch sets are name-based and conservative: string identity fields (`target`, `name`, `mesh`, `object`, `node`, `parent`, `child`), recursing into wrapper op arrays; selection-based, index-based and scene-wide ops touch the whole scene (`*`) and conflict with everything; read-only journal entries touch nothing (every entry now stamps its actor and whether it mutated). `collab_undo` reverts one actor's submission (latest, or by id) by replaying the journal with that submission skipped, refusing — naming the dependent entry — when later work touched the same objects, so one actor's undo never clobbers another's; the journal stays append-only and the undo is itself journaled. `collab_replay` replays the journal into a fresh document and compares the full scene JSON byte-for-byte with the live scene, naming the first differing key on divergence (a scene loaded from a file diverges exactly there: the journal holds the edits, not the load). Transport is this engine's RPC channel: actors share one engine and submissions serialize in journal order. There is no network server and no multi-process sync is claimed; a wire transport would move these same submissions. Collab ops cannot nest inside a submission batch, and an actor submits and undoes only their own work.

| op | arguments | example |
|---|---|---|
| `collab_join` | `actor` | `{"op":"collab_join","actor":"alice"}` — register presence; returns the journal head to base work on. Joining twice reports `already_present`. Mutating. |
| `collab_leave` | `actor` | `{"op":"collab_leave","actor":"alice"}` — leave the scene; presence keeps the record and last action. Mutating. |
| `collab_presence` | — | `{"op":"collab_presence"}` — actors (present/left/not_joined), last journaled action each, journal head `{length, hash, tick}`, submission count. Read-only. |
| `collab_submit` | `actor`, `base` (journal length authored against), `base_hash` (optional pin), `ops` (batch) | `{"op":"collab_submit","actor":"alice","base":12,"ops":[{"op":"create","primitive":"cube","name":"Crate"}]}` — fast-forward or merge; conflict refuses naming objects/entries/actors and applies nothing. Atomic: one failing inner op refuses the whole batch. Mutating. |
| `collab_undo` | `actor`, `submission` (optional id; default own latest) | `{"op":"collab_undo","actor":"alice"}` — revert own submission by journal replay without it; dependent later work blocks it by name. Mutating. |
| `collab_log` | `since`, `limit` | `{"op":"collab_log"}` — the shared journal read back: index, actor, op, ok, mutated, touch set, submission/conflict records. Read-only. |
| `collab_replay` | — | `{"op":"collab_replay"}` — replay the journal into a fresh document; reports byte equality with the live scene, hashes, skipped entries, first difference. Read-only. |


**Public asset marketplace (beyond v3.0)** — provenance as product

Family C already produced provenance manifests, Family J a catalogue with lifecycle, Family F gate verdicts, and Family D receipts; this layer lets an agent list an asset for other agents to discover, inspect the provenance of, and acquire with the delivered bytes verified against what was listed. `market_list` snapshots the named node's subtree as GLB bytes (frozen at listing time — later scene edits do not change what a buyer receives), SHA-256 hashes them, and records seller, title, tags, licence, price, the Family C manifest of the asset (per-mesh geometry hashes + recipe hash of the journal), and the Family F gate verdict measured at listing time. `market_search`/`market_listing` are discovery; the detail view carries the full manifest and gate record, never the payload. `market_acquire` verifies payload and manifest hashes against the listing before granting a licence, optionally writing the delivered GLB to `path`, and appends to the ledger; a hash mismatch refuses naming both hashes and grants nothing. `market_verify` checks delivered bytes (a file, or the stored payload) against a listing. `market_delist` withdraws a listing (seller only); the ledger is append-only. Price is recorded data only: **no payment rail is connected, no money moves**, and every result states settlement as "not settled — no payment rail connected" — whether this becomes a real-money shop is Jesse's master decision. Skinned assets and snapshots over 64 MiB are refused by name; animation clips are not carried in the snapshot; materials and textures are carried whole.

| op | arguments | example |
|---|---|---|
| `market_list` | `seller`, `title`, `target`, `price`, `licence`, `currency`, `tags` | `{"op":"market_list","seller":"alice","title":"Red crate","target":"Crate","price":25,"licence":"royalty-free","tags":["prop"]}` — snapshot + hash + manifest + gate record. Mutating. |
| `market_search` | `query`, `tag`, `seller`, `max_price`, `status` (`listed` default, `delisted`, `all`) | `{"op":"market_search","query":"crate","max_price":50}` — exactly the matching listing summaries. Read-only. |
| `market_listing` | `listing` | `{"op":"market_listing","listing":1}` — full listing with provenance manifest and gate record. Read-only. |
| `market_acquire` | `listing`, `buyer`, `path` (optional delivery file) | `{"op":"market_acquire","listing":1,"buyer":"bob","path":"/tmp/crate.glb"}` — hash-verified licence grant + ledger entry. Mutating. |
| `market_delist` | `listing`, `seller` | `{"op":"market_delist","listing":1,"seller":"alice"}` — withdraw; seller only. Mutating. |
| `market_verify` | `listing`, `path` (optional; default stored payload) | `{"op":"market_verify","listing":1,"path":"/tmp/crate.glb"}` — expected vs actual SHA-256, manifest check. Read-only. |
| `market_ledger` | `actor` (optional filter) | `{"op":"market_ledger"}` — transactions, per-actor sold/bought/net totals. Read-only. |


**Level of detail**

| op | arguments | example |
|---|---|---|
| `lod` | omit `level` to build; `level` to switch | `{"op":"lod"}` · `{"op":"lod","level":1}` — builds LOD1–3 with the QEM decimator at 60 / 30 / 15% of the LOD0 triangle count (budgets.py fractions). UVs, normals and skin weights are preserved through the decimation (per-vertex, averaged on collapse; skin weights merged per joint and renormalised to 1). A level that cannot reach its ceiling fails the op with the reason — a level is never shipped over budget, and a mesh with fewer than 4 triangles cannot be reduced at all. `describe` reports per-level triangles in `lod_levels`. |
| `export_lods` | `path`, `format` (`glb`, `fbx` or `obj`, default `glb`), `levels` (1–3, default 3) | `{"op":"export_lods","path":"hero.glb"}` — writes `hero_LOD0.glb` … `hero_LOD3.glb`, one file per level, in the chosen format. Delivery format decided at Stage 4: separate files, not one GLB with an MSFT_lod extension — glTF core has no LOD concept, Blender's glTF add-on does not list MSFT_lod, Godot 4 does not build LOD groups from it on import, and FBX/OBJ have no LOD extension at all. LODs build from the evaluated modifier stack (v4.5; `applied_modifiers` in the result, base scene restored whole) and shape keys decimate with the mesh, so GLB levels carry morph targets. Returns a report: per-level file, triangles, ceiling, fraction, `has_uv`, `skinned`, `morph_targets`, `lights`, plus a `dropped` list (FBX PBR limits; OBJ cannot carry lights) and a `notice` (Godot uses hand-made LODs as separate nodes with visibility ranges). GLB/OBJ exports are byte-identical across runs; FBX carries a second-resolution CreationTimeStamp, so compare parsed content, not hashes. |

**B-Rep solids (v2.0 P7 slice 1)**

A solid is a real B-Rep: faces/edges/vertices with closed, watertight topology, stored in `Scene::solids` — not a mesh relabelled. Solids have no node and no mesh until `solid_tessellate` makes one, and no node transform: they live in world space as built, so `solid_create`'s `translation` moves the vertices themselves. Booleans are exact on the polyhedral operands (the result's volume is the exact volume of the boolean of the tessellated inputs; the volume identity S1+S2−S1∩S2 holds to float rounding). The deviation from the analytic ideal-curved-primitive volume is pure input tessellation error: sphere r=0.5 is −1.6% at segments 32 and −0.4% at segments 64; the sphere–sphere lens is −2.7% at segments 32 and −0.69% at segments 64. That slice's booleans were convex-polyhedron exact CSG; **v4.0 slice 12 (manufacture-grade kernel) removed the convexity limit**: booleans are exact on any valid closed solid, convex or not — each split piece is classified against the other solid's actual surface (BVH ray parity with an exact winding-number fallback), closed intersection loops inside a face are split, and T-junction splitting is a worklist that converges at NURBS density. `solid_create` accepts a torus (a plane is still refused: it encloses no volume) and `solid_from_mesh` accepts any closed mesh. An invalid operand or an invalid result is refused with the defect named and never stored. Measured: torus size [2,1,2] segments 64 volume 0.444100 vs analytic 0.447685; torus/box union 1.330004 + intersect 0.114096 = torus + box exactly; loft at nu=64/nv=32 + box union 6.317225, intersect 0.955807, identity exact; L-bracket drilled 2.75 exact; cylinder hole through a 2-cube 6.439277, exactly the tessellated polygon prism removed. Fillets remain convex-only (below). NURBS, loft/sweep/revolve landed in P7 slice 2 (below); fillets landed in P7 slice 3 (below), and the sketch constraint solver is the final P7 slice, not this one.

| op | arguments | example |
|---|---|---|
| `solid_create` | `primitive` (`cube\|sphere\|cylinder\|cone\|torus`), `name`, `size`, `segments` (default 24), `translation` | `{"op":"solid_create","primitive":"cube","name":"Box","size":[2,2,2]}` — a 2×2×2 box: volume 8.0, 6 faces, 8 verts, 12 edges. A torus is accepted (v4.0 slice 12); a plane is refused (encloses no volume). |
| `solid_boolean` | `a`, `b`, `mode` (`union\|intersect\|difference`), `name` | `{"op":"solid_boolean","mode":"union","a":"A","b":"B","name":"U"}` — unit cubes offset 0.5 in x: union 1.5, intersection 0.5, difference 0.5, exact. Disjoint operands fail with an empty-result error; the two operands may not be the same solid; operands must be valid closed solids (convex or not, v4.0 slice 12) and a result that fails `solid_check` is never stored — the defect is named instead. |
| `solid_volume` | `solid` (or `name`) | `{"op":"solid_volume","solid":"Box"}` — volume, surface area, face and vert counts. |
| `solid_check` | `solid` (or `name`) | `{"op":"solid_check","solid":"Box"}` — fails with the reason if the solid is not a valid closed solid (not watertight, degenerate face, non-planar face, non-manifold edge). Since P7 slice 3 it also verifies per-face outward winding: an edge traversed the same way by both incident faces fails with "wound inward", a stored normal disagreeing with the winding fails, and for a convex solid each face normal must point away from the centroid. A mixed-orientation mesh with positive global volume now fails instead of passing. |
| `solid_tessellate` | `solid` (or `name`), `target` (mesh/node name) | `{"op":"solid_tessellate","solid":"Ball","target":"BallMesh"}` — makes a mesh node from the solid and reports triangles and signed volume. |
| `solid_from_mesh` | `target` (mesh node), `name` | `{"op":"solid_from_mesh","target":"BallMesh","name":"BallSolid"}` — a closed, watertight mesh becomes a solid with identical volume, convex or not (v4.0 slice 12; a torus mesh round-trips). Zero-area faces are dropped; an open mesh is refused with its boundary/non-manifold edge counts named. |
| `solid_manufacture_check` | `solid` (or `target` mesh node), `min_wall`, `max_overhang_fraction`, `overhang_angle` (default 45), `build_dir` (default [0,0,1]), `allow_voids` | `{"op":"solid_manufacture_check","solid":"Bracket","min_wall":0.1}` — "can this part be made", answered with measured evidence and a pass/fail verdict against the thresholds (the op succeeds when the part exists; the verdict is in the data). Reports watertight/boundary/non-manifold/degenerate counts, shells, enclosed voids with void volume, separate bodies, self-intersections with first crossing points, volume/area/triangles, sampled minimum and median wall thickness (inward ray from every surface triangle centroid; sample count and method stated — a sampled minimum, not a proof over the whole surface), overhang area/fraction against the build direction with base-plate area separate, held tolerances (smallest edge, smallest face, worst planarity deviation, bbox), and every defect named. Measured: unit cube pass (min wall exactly 1.0 at 12 samples, overhang 0, base area 1.0); 0.01 plate fails `min_wall` 0.02 naming thickness, location and sample count; hollow cube fails on 1 enclosed void of volume 0.125 and passes with `allow_voids`; sphere segments 48 overhang fraction 0.150596 vs analytic cap 0.146447. DSL verb: `solid_manufacture_check Part min_wall 0.002 max_overhang 0.1 overhang_angle 45 allow_voids`. |
| `solid_fillet` | `solid` (or `name`), `radius` (> 0), `edges` (`all` default, or `edge`), `edge` [v0, v1] (for `edge`), `segments` (default 8), `result` (default `<solid>_fillet`) | `{"op":"solid_fillet","solid":"Box","radius":0.1}` — all edges of a unit cube filleted at r=0.1: volume 0.975442 vs analytic 0.975587, watertight, 2246 faces. `{"op":"solid_fillet","solid":"Box","radius":0.1,"edges":"edge","edge":[0,1],"segments":16}` — one edge filleted: volume 0.997841 vs analytic 0.997854, 22 faces. A result that fails the hardened `solid_check` is never stored. |

**Fillets (v2.0 P7 slice 3)**

`solid_fillet` rounds a selected edge — or all edges — of a convex solid at a given radius, replacing the edge with a tangent cylindrical surface. All edges: the solid is eroded by r (each face plane moved inward by r), then the boundary of the Minkowski sum of the eroded solid with a ball of radius r is built — flat faces offset back out, cylindrical strips along the eroded edges (slerp between the face normals), and spherical patches over the eroded vertices (gnomonic projection onto the tangent plane at the normal cone's centre, ear-clipped, then subdivided on the sphere by a slerp grid so the patch rim meets the strip sides exactly). One edge: the two adjacent faces are trimmed back to their tangent lines (tangent distance r·cot(α/2), α the interior dihedral angle), a cylindrical strip is inserted from the cylinder centres at the two ends, and the end face at each end has its corner replaced by the arc chain. The single-edge form only builds for an extruded end — a simple vertex (exactly three faces meet) whose third face is perpendicular to the edge. Anything outside that is refused with the reason named, never built wrong and never silently shrunk: a radius too large for the solid (the erosion leaves fewer than 4 faces), a radius whose tangent point would pass the next vertex, vertices that share no edge, a curved rim (the tangent point does not lie on a straight side edge), a non-simple end vertex, an end face that is not perpendicular to the edge, or a non-convex input. Measured volumes (radius 0.1, segments 16): unit cube all edges 0.975442 vs analytic 0.975587 (−0.015%, segments 8: 0.975010); box 2×1×1 all edges 1.966808 vs analytic 1.967003 (−0.010%); unit cube one edge 0.997841 vs analytic 0.997854 (−0.0013%, segments 8: 0.997804). The faceted round surfaces sit slightly below the analytic ideal and converge with segment count. Every fillet result passes the hardened `solid_check` before it is stored. The DSL verb is `solid_fillet Box 0.1`, `solid_fillet Box 0.1 all segments 16`, `solid_fillet Box 0.1 edge 0 1`, with a `result` option for the output name.

**NURBS curves and surfaces (v2.0 P7 slice 2)**

A NURBS curve (degree, control points, knots, weights) and a NURBS surface (u/v degrees, control net, knots, weights) are real kernel data in `Scene::curves` / `Scene::surfaces`, evaluated in double precision by de Boor — not a mesh. `nurbs_circle` is the exact rational circle (degree 2, 9 control points, weights 1 / √2/2 alternating): it evaluates on the circle to 2e-8. Loft / sweep / revolve build a surface and, when the profiles close it, a solid plus a mesh node from the tessellated, capped surface. Caps need closed, planar, convex profiles (a centroid fan); anything else stores the surface only and reports the reason instead of failing — the surface is real and usable. A sweep along a closed path needs no caps (capping the seam ring would put a disc inside the tube and make its edges non-manifold); a revolve about Z needs caps only at open profile ends, and a profile point on the axis is a pole, not a cap. Booleans on NURBS-derived solids were out of scope for that slice (torus refused by convexity, loft boolean failing at default nv=32); **v4.0 slice 12 closed both** — a lofted cylinder at nu=64/nv=32 unions with a box at volume 6.317225 with the volume identity exact, and torus solids round-trip and boolean. Measured volumes (tessellation error, shrinking with `nu`/`nv`): loft of two r=1 circles 2 apart 6.273 vs 2π = 6.283 (−0.16%, nu=64); sweep of an r=0.5 circle along a straight 3-long path 2.352 vs 0.75π (−0.16%); sweep torus (R=1, r=0.25) 1.228 vs 2π²Rr² = 1.234 (−0.45%, stations 32, nv=48); revolve cylinder 6.273 (−0.16%), cone 2.091 vs 2π/3 (−0.16%), torus 1.230 (−0.32%, nv=64). Solid → mesh → solid round-trips the loft cylinder with identical volume; the same loft/sweep/revolve scene exported to GLB 3× is byte-identical.

| op | arguments | example |
|---|---|---|
| `nurbs_curve` | `name`, `degree` (default 3), `points` ([x,y,z]…), `knots` (default uniform clamped), `weights` (default 1) | `{"op":"nurbs_curve","name":"B","degree":3,"points":[[0,0,0],[1,0,0],[1,1,0],[0,1,0]]}` — a cubic Bézier; evaluated at u=0.5 it is exactly (P0+3P1+3P2+P3)/8. A bad knot vector, a non-positive weight, or a degree outside 1..10 is refused with the reason. |
| `nurbs_circle` | `name`, `center` (default origin), `radius` (> 0), `axis` (`x\|y\|z`, default `z`) | `{"op":"nurbs_circle","name":"Ring","radius":1}` — exact rational circle, closed, 9 control points. |
| `nurbs_surface` | `name`, `degree_u` / `degree_v` (default 3), `points` (rows of [x,y,z]), `knots_u` / `knots_v` (default uniform), `weights` (rows, default 1) | `{"op":"nurbs_surface","name":"Patch","degree_u":1,"degree_v":1,"points":[[[0,0,0],[2,0,0]],[[0,2,0],[2,2,1]]]}` — bilinear patch; centre (1,1,0.25), normal (−1,−1,4) normalised. A ragged net is refused. |
| `nurbs_eval` | `target` (curve or surface name), `u`, `v` | `{"op":"nurbs_eval","target":"Ring","u":0.25}` — returns `point` and `tangent` (curve) or `point` and `normal` (surface) in `data`. A parameter outside the range is refused. |
| `loft` | `profiles` (≥ 2 curve names), `name`, `target` (mesh node name), `nu` (default 64), `nv` (default 32) | `{"op":"loft","name":"Pipe","profiles":["C0","C1"]}` — surface through the profiles (global interpolation, so it passes through every profile exactly; two profiles give the exact ruled loft) plus a solid and a mesh node when every profile is closed, planar and convex. Incompatible profiles (different degree, point count, knots or weights) are refused with the mismatch named; open profiles store the surface only. |
| `sweep` | `profile`, `path_curve`, `name`, `stations` (default 16), `target`, `nu` (default 64), `nv` (default 32) | `{"op":"sweep","name":"Tube","profile":"Prof","path_curve":"Path","stations":4}` — the profile (which must lie in the XY plane) swept along the path on parallel-transport frames, plus a solid and a mesh node when the profile is cappable. A closed path needs no caps. A profile off the XY plane is refused. |
| `revolve` | `profile`, `name`, `target`, `nu` (default 64), `nv` (default 64) | `{"op":"revolve","name":"Vase","profile":"Prof"}` — the profile (which must lie in the XZ plane at radius ≥ 0) revolved about Z, plus a solid and a mesh node. A profile crossing the axis or off the XZ plane is refused. |

**Sketch constraint solver (v2.0 P7 slice 4, the final P7 slice)**

A sketch is 2D geometry (points, lines, circles, arcs) plus constraints, stored in `Scene::sketches` and solved by a real Levenberg–Marquardt solver in the kernel (`engine/src/scene/sketch.cpp`), in double precision — the kernel stores Vec3 as float, but a solver claiming a 1e-9 residual cannot iterate in float. Arc angles are radians internally (counter-clockwise from a0 to a1, a1 <= a0 wraps through 2π) and degrees in JSON/DSL. Constraint residuals are length constraints in world units and angle constraints in radians, with a 1e-9 tolerance on the largest absolute residual of either kind. The solver reports the sketch honestly as fully_constrained, under_constrained (with the remaining degrees of freedom named as free parameters), or conflicting (with the worst constraint and its residual) — never faked. Rank of the Jacobian at the solution decides fully vs under; non-pivot columns name the free parameters.

Three degeneracies were found by testing and fixed in this slice, not papered over. (1) Angle residuals first normalised by length (dy/|d|, cross/(|d1||d2|)): the solver "solved" by stretching a line enormously so sin(θ) → 0 with dy untouched. Fixed with raw unnormalised residuals — which then exposed (2): raw cross/dot residuals let the solver "solve" by collapsing a line to a point (cross and dot of a zero vector are both 0), so the other lines were never fixed. Fixed with angle residuals via atan2 — horizontal = atan2(|dy|, |dx|), vertical = atan2(|dx|, |dy|), parallel = atan2(|cross|, |dot|), perpendicular = atan2(|cross|, |dot|) − π/2 — which have no gradient in the stretch or shrink directions, so the solver must rotate. (3) The |·| in those angle residuals makes the central-difference Jacobian exactly 0 at the solution (perturbing dy by +h and −h gives the same |dy|), so the rank analysis called a fully constrained rectangle under-constrained. The LM iterations keep central differences (accurate); the final rank Jacobian uses forward differences, which see the one-sided slope. A post-solve guard also validates the solved geometry: if it fails validation (e.g. a collapsed line), the original parameters are restored and the solve fails with the reason instead of storing the collapse.

`sketch_extrude` builds a closed profile polyline (arcs sampled to a 1e-3 chord tolerance, min 4 / max 1024 segments; a circle sampled to ceil(2π·sqrt(r/(8·tol))), min 16 / max 1024), requires closure within 1e-6, refuses self-intersecting and zero-area profiles, orients CCW, builds bottom/top caps + side quads with Newell normals, and validates the result with `solid_check` before storing it. Measured: a sloppy rectangle (corners off by up to 0.1) with coincident + horizontal/vertical + equal-length + distance + fixed constraints solves fully constrained to exactly (0,0), (2,0), (2,1), (0,1) and extrudes 3 deep to volume exactly 6.0; a conflicting pair (distance 2.0 and 3.0 on the same points) reports conflicting with max residual ≈ 0.5 and the worst constraint named; a single unconstrained line reports under_constrained with dof 4 and free_vars naming all four coordinates; a unit circle extruded 2 deep gives volume within 0.01 of 2π (71-sided polygon under the chord tolerance; the shortfall is polygon-vs-circle area, measured). The same solved sketch extruded and exported to GLB 3× is byte-identical. DSL verbs: `sketch_create S`, `sketch_add S line 0 0 2 0` / `point 1 2` / `circle 0 0 1` / `arc 0 0 1 0 90`, `sketch_constrain S coincident 0 end 1 start` / `horizontal 0` / `parallel 0 1` / `distance 0 end 1 start 2.0` / `distance 0 2.0` (line length) / `fixed 0 start 1 2`, `sketch_solve S`, `sketch_report S`, `sketch_extrude S 3` / `sketch_extrude S 3 result Box`.

| op | arguments | example |
|---|---|---|
| `sketch_create` | `name` | `{"op":"sketch_create","name":"S"}` — creates an empty sketch. |
| `sketch_add` | `sketch`, `kind` (`point\|line\|circle\|arc`); point: `point` [x, y] (or `points` [[x, y]]); line: `points` [[x1, y1], [x2, y2]]; circle: `center` [cx, cy] + `radius`; arc: `center` [cx, cy] + `radius` + `a0` / `a1` (degrees) | `{"op":"sketch_add","sketch":"S","kind":"line","points":[[0,0],[2,0]]}` — adds geometry at the next index. A zero-length line or a non-positive circle radius is refused with the reason. |
| `sketch_constrain` | `sketch`, `type` (`coincident\|horizontal\|vertical\|parallel\|perpendicular\|equal\|distance\|fixed`), `a` / `b` ([geom index, part] where part is `point`/`start`/`end`/`center`), `value` (for `distance`), `at` ([x,y] for `fixed`) | `{"op":"sketch_constrain","sketch":"S","type":"coincident","a":[0,"end"],"b":[1,"start"]}` — joins two points. `distance` with one ref constrains a line's length; with two refs the distance between two points. `fixed` pins a point at `[x,y]`. A constraint on a missing geometry, or a type on the wrong geometry type, is refused with the reason. |
| `sketch_solve` | `sketch` | `{"op":"sketch_solve","sketch":"S"}` — runs the solver and returns `status` (`fully_constrained` / `under_constrained` / `conflicting`), `max_residual`, `dof`, `free_vars`, `worst_constraint`, `solve_iterations` in `data`. A missing sketch is refused; a solve that cannot reduce the residuals below tolerance reports conflicting, never silently satisfied. |
| `sketch_report` | `sketch` | `{"op":"sketch_report","sketch":"S"}` — returns `sketch_report_json` with the geometry, per-constraint residuals, and solve status in `data`. Non-mutating: it does not push an undo snapshot. |
| `sketch_extrude` | `sketch`, `depth` (> 0), `chord_tol` (default 1e-3), `result` (default `<sketch>_solid`) | `{"op":"sketch_extrude","sketch":"S","depth":3}` — extrudes a solved closed sketch into a valid closed solid through the existing B-Rep path, validated by `solid_check` before it is stored. An open profile, a self-intersecting profile, or a zero-area profile is refused with the reason. |

**Modifiers (v2.0 P9 slice 1)**

A modifier stack is a named, ordered, non-destructive list held on a mesh (`Mesh::modifiers`, `engine/src/scene/modifier.cpp`). The base mesh is never touched by the stack: evaluation copies the base and applies the enabled modifiers in order, so the stack can be reordered, toggled, removed, or baked without losing the original geometry. The evaluated result is inspectable through `modifier_eval`, which reports the geometry after the base and after each modifier — verts, triangles (fan-triangulated, the count the exporter writes), volume, bounds, watertight — so an agent can see what each step did. `describe` lists the stack on each mesh node. The stack is serialized in scene JSON, so save/load, undo and the journal round-trip it; an entry that fails validation on load is dropped, never silently repaired. Exporters still export the base mesh, so a modified result is exported only after it is applied.

The three modifiers reuse the existing destructive mesh kernels (`mirror_mesh`, `array_mesh`, `bevel_edges` in `edit.cpp`) as evaluation kernels — the stack adds the ordering, the enable flag, the per-step inspection, and the refusals the kernels do not make. Mirror is in mesh-local space (a centred cube mirrored across x is unchanged; a node translation does not move the mesh). Array duplicates the mesh `count` times (2..16) stepped by `offset`. Bevel is a chamfer: on a 2×2×2 cube at width t the volume is 8 − 12t² + (16/3)t³ (twelve edge wedges minus the eight corner tetrahedra added back once) — measured t=0.12: 24 verts, 44 tris, volume 7.836416, watertight; t=0.5: volume 17/3 = 5.666667, watertight. A lone-edge bevel leaves the two end corners open (10 boundary edges on the cube): `bevel_edges` only builds a corner fan when a corner has ≥ 3 offset verts, and a lone edge gives each end corner only 2 — the eval step reports that honestly (watertight false) instead of the stack pretending the bevel closed. Skin weights, corner attributes and LOD levels do not survive evaluation or baking: the kernels do not remap them, so keeping them would index the wrong vertices, and a baked mesh has none of them. A bevel amount wider than 0.45 × the shortest selected edge is refused at evaluation, because the kernel would silently clamp it and the modifier would then report success while building a narrower bevel than asked for. A bevel edge that is not an edge of the mesh at evaluation time (a previous modifier rebuilt the topology, or the edge was a face diagonal) is refused with the reason named. The geometry-node-equivalent op algebra is P9 slice 2, not this slice.

| op | arguments | example |
|---|---|---|
| `modifier_add` | `target` (node) or `mesh` (mesh name; else the selected mesh), `type` (`mirror\|array\|bevel`), `name` (optional; auto-named `Mirror`, `Mirror_2`, …), mirror: `axis` (`x`/`y`/`z`, default `x`); array: `count` (2..16), `offset` [x, y, z] or `axis` + `spacing` (default x, 1.2); bevel: `amount` (> 0), `edges` (`all` default, or a list of [a, b] pairs) | `{"op":"modifier_add","target":"Box","type":"array","count":3,"offset":[2,0,0]}` — a 2×2×2 cube arrayed x3: 24 verts, 36 tris, volume 24.0, bounds x [-1, 5]. `{"op":"modifier_add","target":"Box","type":"mirror","axis":"x"}` on a cube with the +x face deleted closes the open box: 10 tris, volume 20/3, open → 12 tris, volume exactly 8.0, watertight. An unknown type, a duplicate name, count outside 2..16, a zero offset, or a non-positive bevel amount is refused with the reason. |
| `modifier_remove` | `target`/`mesh`, `name` or `index` | `{"op":"modifier_remove","target":"Box","name":"Mirror"}` — removes the modifier. An unknown name fails with the reason. |
| `modifier_set` | `target`/`mesh`, `name` or `index`, parameters of that modifier's own type (`axis`/`enabled` for mirror; `count`/`offset`/`enabled` for array; `amount`/`edges`/`enabled` for bevel) | `{"op":"modifier_set","target":"Box","name":"Array","count":3}` — an array x2 becomes x3 (24 → 36 tris). A parameter from another modifier's type is refused by name, never silently ignored. |
| `modifier_move` | `target`/`mesh`, `name` or `index`, `to` (index) | `{"op":"modifier_move","target":"Box","name":"Mirror","to":0}` — order matters and is measurable: array x2 offset [3, 0, 0] then mirror x gives 36 tris, volume 24.0, bounds x [-4, 4]; mirror first then array gives 24 tris, volume 16.0, bounds x [-1, 4]. A destination out of range is refused. |
| `modifier_eval` | `target`/`mesh` | `{"op":"modifier_eval","target":"Box"}` — returns `data` with the stack and a `steps` array: the base row (index −1) plus one row per modifier with `verts`, `triangles`, `volume`, `bounds_min`/`bounds_max`, `watertight`, `boundary_edges`, `nonmanifold_edges`, `degenerate_faces`; a disabled modifier reports `applied: false` with the geometry unchanged. Non-mutating: it does not push an undo snapshot. An empty stack reports the base alone. |
| `modifier_apply` | `target`/`mesh`, `name` or `index` (optional) | `{"op":"modifier_apply","target":"Box"}` — bakes the whole evaluated stack into the base mesh and clears the stack. With a `name`, bakes the prefix through that modifier and removes only it; later modifiers stay and are evaluated against the baked base. A disabled named modifier is refused (enable it first); an evaluation failure bakes nothing. DSL verbs: `modifier_add Box array count 2 offset 3 0 0` / `modifier_add Box mirror axis x` / `modifier_add Box bevel amount 0.12 edges all`, `modifier_remove Box Mirror`, `modifier_set Box Array count 3`, `modifier_move Box Array 0`, `modifier_eval Box`, `modifier_apply Box` / `modifier_apply Box Array`. |

**Inspection**

| op | arguments | example |
|---|---|---|
| `describe` | — | `{"op":"describe"}` — returns the scene JSON as the op's message |
| `graph_create` | `name` | `{"op":"graph_create","name":"Body"}` |
| `graph_node` | `graph`, `type`, `name`, `x`, `y` | `{"op":"graph_node","graph":"Body","type":"primitive","name":"Base"}` — transform nodes are `mesh_translate` (offset), `mesh_rotate` (degrees), `mesh_scale` (factor): they bake into the mesh vertices, unlike the `translate`/`rotate`/`scale` ops, which move a scene node's transform. The old node names `translate`/`rotate`/`scale` are accepted as aliases and canonicalised to the `mesh_*` names on creation and load (v4.5 rename); they are never advertised by `graph_types`. |
| `graph_set` | `graph`, `node`, `socket`, `value` | `{"op":"graph_set","graph":"Body","node":"Base","socket":"size","value":[1,1,1]}` |
| `graph_param` | `graph`, `name`, `node`, `socket`, `value?`, `type?` | `{"op":"graph_param","graph":"Parts","name":"count","node":"Arr","socket":"count","value":3}` — exposes the named socket as a parameter of the graph, so a `group` node instantiating this graph gets a `count` input with default 3. The parameter's type is taken from the socket (here `int`) and `value` must be that type, or a number coercible to it; `type`, when given, must match. A duplicate parameter name, a missing node, a missing socket, a type mismatch, or a mesh socket is refused with the reason. A parameter's default comes from `value`, or from the socket's own literal when none is given, and is refused when neither is usable. DSL verb: `graph_param Parts count Arr count 3`. |
| `graph_link` | `graph`, `node`, `from`, `socket` | `{"op":"graph_link","graph":"Body","node":"Out","from":"Base","socket":"mesh"}` |
| `graph_unlink` | `graph`, `node`, `socket` | `{"op":"graph_unlink","graph":"Body","node":"Out","socket":"mesh"}` |
| `graph_delete_node` | `graph`, `node` | `{"op":"graph_delete_node","graph":"Body","node":"Base"}` |
| `graph_evaluate` | `graph`, `node?` | `{"op":"graph_evaluate","graph":"Body"}` — bakes the output into a scene mesh node (so the normal export path carries it) and returns `data` with the output summary plus a `nodes` array: one outcome row per node. A mesh node reports `verts`, `triangles`, `volume`, `bounds_min`/`bounds_max`, `watertight`; a value node reports its `value`; a node on no path to the output reports `evaluated: false` and nothing else. A missing input, a cycle, an unknown op, or an unset op socket fails with the reason. |
| `graph_info` | `graph` | `{"op":"graph_info","graph":"Body"}` — the graph's nodes with their sockets and literals, plus a `params` array: each exposed parameter with `name`, `type`, `node`, `socket`, `default`. |
| `graph_types` | — | `{"op":"graph_types"}` — every node type with its inputs. The `op` entry carries an `ops` array: the eight wrappable ops (mirror, array, bevel, decimate, subdivide, solidify, extrude, inset) with their parameter sockets. The `group` entry notes that a group node needs `target` (a graph name) and takes its inputs from that graph's parameters. |
| `graph_delete` | `graph` | `{"op":"graph_delete","graph":"Body"}` |
| `shader_create` | `name` | `{"op":"shader_create","name":"Brass"}` |
| `shader_node` | `graph`, `type`, `name`, `x`, `y` | `{"op":"shader_node","graph":"Brass","type":"color","name":"Gold"}` — node types: `value` (float), `color` (vec3), `texture` (texture name), `mix` (a/b vec3 or float, factor), `math` (a/b float, op add/sub/mul/div/min/max/pow/invert), `normal_map` (texture + scale), `output`. |
| `shader_set` | `graph`, `node`, `socket`, `value` | `{"op":"shader_set","graph":"Brass","node":"Gold","socket":"color","value":[0.8,0.6,0.2]}` — `value` is a number, a string, or 3 numbers, chosen by JSON type. Setting a value unlinks the socket. |
| `shader_link` | `graph`, `node`, `from`, `socket` | `{"op":"shader_link","graph":"Brass","node":"Out","from":"Gold","socket":"base_color"}` |
| `shader_unlink` | `graph`, `node`, `socket` | `{"op":"shader_unlink","graph":"Brass","node":"Out","socket":"base_color"}` — disconnects and restores the literal. |
| `shader_delete_node` | `graph`, `node` | `{"op":"shader_delete_node","graph":"Brass","node":"Gold"}` — links into the deleted node are dropped and later indices repaired. |
| `shader_delete` | `graph` | `{"op":"shader_delete","graph":"Brass"}` |
| `shader_report` | `graph?` | `{"op":"shader_report","graph":"Brass"}` — no `graph` lists every shader graph. |
| `shader_eval` | `graph`, `target?` | `{"op":"shader_eval","graph":"Brass","target":"Box"}` — evaluates the graph to a material without writing anything; the base is the target node's current material, else a default. Returns `material` plus one outcome row per node. Read-only. |
| `shader_apply` | `graph`, `target` | `{"op":"shader_apply","graph":"Brass","target":"Box"}` — evaluates and writes the material onto the target node (creating one if it has none). |
| `graph_topology_report` | `graph` | `{"op":"graph_topology_report","graph":"Body"}` — node/link census, reachability from the output, dead nodes named, max depth, fan-out, source nodes, link cycle as a named path. Read-only static analysis. |
| `graph_socket_audit` | `graph` | `{"op":"graph_socket_audit","graph":"Body"}` — predicts evaluation failures without evaluating: dangling links, link/literal type mismatches, unset mesh inputs, missing/extra sockets, unknown node types, duplicate names, output-node defects, cycles. Issues named per node/socket. Read-only. |
| `graph_parameter_audit` | `graph` | `{"op":"graph_parameter_audit","graph":"Parts"}` — exposed-parameter bindings: bound node/socket exist, types agree, defaults typed, parameters driving linked sockets named (link wins, overrides ignored), instance count. Read-only. |
| `graph_group_dependency_report` | `graph` | `{"op":"graph_group_dependency_report","graph":"Main"}` — group instantiation tree from this graph: edges, missing targets, max depth, recursion cycle as a named path. Read-only. |
| `graph_cost_report` | `graph` | `{"op":"graph_cost_report","graph":"Body"}` — really evaluates (scene untouched) and reports per-node evaluated geometry, summed face/vert work (stated heuristic, not a timing), heaviest node, work amplification vs output. Failure named, not hidden. Read-only. |
| `graph_param_sweep` | `graph`, `param`, `values` | `{"op":"graph_param_sweep","graph":"Parts","param":"count","values":[1,2,4]}` — evaluates copies of the graph across declared parameter values (max 32, type-checked) and measures output faces/verts/volume per value; scene untouched. Read-only. |
| `shader_topology_report` | `graph` | `{"op":"shader_topology_report","graph":"Brass"}` — shader-graph census: reachability from output, dead nodes, depth, fan-out, cycle path. Read-only. |
| `shader_socket_audit` | `graph` | `{"op":"shader_socket_audit","graph":"Brass"}` — dangling links, value-kind mismatches (mix a/b accept float or vec3), missing/extra sockets, unknown types, output defects, cycles. Read-only. |
| `shader_value_range_report` | `graph` | `{"op":"shader_value_range_report","graph":"Brass"}` — out-of-range material literals named (factors/colour channels 0..1, emissive/normal scale non-negative) plus measured evaluation against a default base; evaluation failure named. Read-only. |
| `graph_domain_audit` | — | `{"op":"graph_domain_audit"}` — every procedural and shader graph: node counts, socket issues, dead nodes, composed healthy verdict. Read-only. |
| `graph_dead_node_prune` | `graph` | `{"op":"graph_dead_node_prune","graph":"Body"}` — removes nodes unreachable from the output, repairing link/output indices; removed names and before/after counts. Refused when no usable output makes deadness unprovable. |
| `graph_link_repair` | `graph` | `{"op":"graph_link_repair","graph":"Body"}` — drops dangling and type-mismatched links, restoring the literal underneath; repaired list and issue counts before/after. |
| `shader_dead_node_prune` | `graph` | `{"op":"shader_dead_node_prune","graph":"Brass"}` — shader-graph dead-node prune, same contract as `graph_dead_node_prune`. |
| `shader_link_repair` | `graph` | `{"op":"shader_link_repair","graph":"Brass"}` — shader-graph bad-link repair, same contract as `graph_link_repair`. |
| `graph_domain_repair_pass` | — | `{"op":"graph_domain_repair_pass"}` — link repair + dead-node prune across every graph and shader graph, with domain summary before/after. |
| `pbr_check` | `target?` | `{"op":"pbr_check"}` — every material in the scene (or the target node's) checked against the glTF 2.0 core PBR rules: factors in 0..1, textures present, alpha mode consistent, normal scale > 0. Returns per-material `compliant`, `issues`, and what the exporter will write (`alphaMode`, `doubleSided`, normal scale, occlusion strength). Read-only. Extensions (`KHR_materials_*`) are not core properties and are reported as not held, never claimed. |

**Op nodes, scene meshes, groups (v2.0 P9 slice 2).** Three node types turn the
graph from a fixed registry into an algebra over Kilnz ops. An `op` node has
the base sockets `op` (a string naming a Kilnz op) and `mesh`; setting its
`op` socket re-seeds its inputs from that op's parameter sockets with the
op's defaults (setting it to an unknown op is refused, with the wrappable
list). The wrappable ops are the value-level mesh ops — mirror, array, bevel,
decimate, subdivide, solidify, extrude, inset — and an `op` node calls the
same kernel the same-named op calls, so a graph and the op sequence it stands
for produce the same mesh (measured in `tests/test_op_algebra.py`: same
triangle counts through the exported GLB, volumes to 1e-6 relative). Ops that
need a scene selection, a second mesh, a solid, or a sketch are not wrapped
and are refused by name. A `scene_mesh` node reads a scene mesh by name:
`stack: 1` (default) evaluates its modifier stack, `stack: 0` reads the base
mesh — the graph/stack composition. A `group` node instantiates another graph
(`target`: the graph name) and takes its inputs from that graph's parameters
(see `graph_param`); a target graph with no parameters cannot be instantiated.
Op and group nodes round-trip through scene JSON (`save`/`open`).

**Camera**

| op | arguments | example |
|---|---|---|
| `lookat` | `eye`, `center` | `{"op":"lookat","eye":[6,4,7],"center":[0,0.5,0]}` |
| `frame` / `focus` | `target` (node name, or omit for everything), `axis` (`iso\|front\|side\|top`), `margin` | `{"op":"frame","target":"Box","axis":"iso"}` |
| `set_camera` | `target`, `fov` | `{"op":"set_camera","target":"Camera","fov":50}` |
| `import` / `import_gltf` / `import_fbx` | `path`, `replace`, `auto_weld` (bool or distance) | `{"op":"import_gltf","path":"model.glb"}` — FBX (v4.5): positions, translations, inverse-bind translations and animation position keys convert to metres by the declared `UnitScaleFactor` (cm per unit; Blender declares 1.0, kiln declares 100 = metres and round-trips unchanged); the result states `unit_scale_factor`, `metres_per_unit` and a notice. Animation clips in the file import with the geometry (position/rotation/scale channels; `clips`/`tracks`/`keys` in the result; mesh/morph channels and unmatched track nodes named in `dropped_attributes`). GLB morph targets import as shape keys (names from `extras.targetNames`, values from mesh weights). `auto_weld` (#584) welds coincident vertices on the imported meshes (true = 1e-5, a number is the distance) so split-normal/UV-seam boundary edges do not read as gate holes; result carries `auto_weld.holes_before/after`. |
| `import_obj` | `path`, `replace` | `{"op":"import_obj","path":"model.obj"}` |
| `export_obj` | `path` | `{"op":"export_obj","path":"out.obj"}` — writes the evaluated modifier stack (v4.5); result names `applied_modifiers` and evaluation losses in `dropped` (skin/shape keys/corner UVs on modified meshes are not remapped by the kernels). Base mesh unchanged. |
| `export_fbx` | `path` | `{"op":"export_fbx","path":"out.fbx"}` — FBX 7.5 (binary) via assimp. Writes the evaluated modifier stack (v4.5; `applied_modifiers` in the result, evaluation losses in `dropped`; base mesh unchanged) and declares metres (`UnitScaleFactor` 100). Returns `meshes`, `materials`, `textures`, `lights`, `bones`, `clips`, plus a `dropped` list and a `notice`: metallic has no FBX/Phong slot and is not written, roughness is mapped to Phong shininess as `shininess = 100 * (1 - roughness)^2`, the emissive colour is written but assimp writes no EmissiveFactor (so an assimp re-import reads emissive 0), and the exporter's CreationTimeStamp (second resolution) means two exports a second apart are not byte-identical — compare parsed content, not hashes. Geometry, UVs, normals, skinning, diffuse colour, the embedded diffuse texture and animation curves survive; lights survive as effective colour (linear colour × intensity) with spot angle, but range is not carried (assimp has no range field) — see `TODO.md`, "Pillar 2 — Export parity" and "Lighting — v1.5 Pillar 4", for the measured evidence. |
| `light_add` | `type` (`sun\|point\|spot`, default `sun`), `name`, `color` (sRGB, or `albedo`), `intensity` (≥ 0, default 1), `range` (world units, 0 = unlimited), `angle` (spot full cone, 1–180°, default 60), `translation`, `rotation` | `{"op":"light_add","type":"spot","name":"Key","translation":[0,4,0],"rotation":[-90,0,0],"intensity":3,"angle":60}` — creates a real light node. A light exists only if an agent or an import put it there; there is no default Sun. Returns the light (`type`, `color`, `intensity`, `range`, `angle_deg`, `baked: false`). |
| `light_set` | `target` (name or `id`), `type`, `color`, `intensity`, `range`, `angle`, `translation`, `rotation` | `{"op":"light_set","target":"Sun","intensity":2}` — sets only the fields given; refuses negative intensity/range and an angle outside 1–180°. |
| `light_report` | — | `{"op":"light_report"}` — every light in the scene with type, colour (sRGB), intensity, range and angle, plus per-format coverage (`glb`: KHR_lights_punctual, all types; `fbx`: effective colour only, no range; `obj`: cannot carry lights) and the baking status: all live, none baked — baking into a texture is the `light_bake` op (v2.0 P11 slice 2), which stores the baked texture in the scene store; no light is marked baked by it. |
| `render_pathtrace` | `path` (must end `.png`), `width`/`height` (8–1024, default 320×180), `samples` (1–1024, default 16), `bounces` (0–16, default 4), `seed` (0–2^53, default 0), `exposure` (> 0, default 1), `passes` (comma list of `diffuse,specular,emission,shadow,depth`, default none), `depth_far` (0.1–1000, default 10) | `{"op":"render_pathtrace","path":"out.png","samples":64,"bounces":4,"seed":7}` — the path tracer (v2.0 P11 slice 1, passes + environment + fog in slice 2): multi-bounce diffuse + GGX specular path tracing with shadows, next-event estimation over every punctual light, emissive surfaces as area lights, base-colour, metallic-roughness, normal (UV-gradient tangent frame, `normal_scale`), occlusion (indirect light only, glTF semantics) and emissive textures sampled (v4.5 slice 5). A ray that misses returns the environment radiance (procedural sky or texture, set by `env_set`) instead of black; a homogeneous fog medium attenuates rays by exp(−density × distance) and scatters them with a Henyey–Greenstein phase function (Sun shadow rays are not attenuated — the Sun is outside the medium). Materials with `sss` > 0 transmit backlight through a slab (see `set_material`). Physically based where the preview is stylised: a Point is colour×intensity/d² (not the preview's 1/(1+0.1d²)), cut to zero past `range`. Deterministic: same scene, settings and seed render byte-identically. Returns `path`, `width`, `height`, `samples`, `bounces`, `seed`, `exposure`, `triangles`, `hit_fraction`, `mean` (linear RGB), `seconds`, `bytes`, and a `passes` array (each `name` + `path`) when `passes` is given. Read-only — pushes no undo state. |
| `env_set` | `mode` (`sky\|texture\|none`, default `sky`), `zenith`/`horizon`/`ground` (sRGB, sky), `texture` (scene texture name, texture mode, PNG only), `intensity` (≥ 0, default 1) | `{"op":"env_set","mode":"sky","zenith":[0.2,0.4,0.8],"intensity":1}` — sets the environment light the path tracer uses when a ray misses (v2.0 P11 slice 2). `sky` is a procedural gradient (zenith → horizon → ground, clamped to the horizon at y = 0, sRGB decoded to linear); `texture` is a lat–long PNG from the scene texture store (undecodable or missing textures fall back to the procedural sky); `none` clears it (miss returns black again). Mutating. |
| `fog_set` | `density` (0–100, default 0 = off), `albedo` (sRGB, default [1,1,1]), `g` (Henyey–Greenstein asymmetry −1–1, default 0) | `{"op":"fog_set","density":0.5,"albedo":[1,1,1],"g":0}` — sets the homogeneous participating medium the path tracer renders (v2.0 P11 slice 2). `density` is sigma_t per world unit; `albedo` is sigma_s/sigma_t, so a density of 0.5 over 3 units attenuates a beam by exp(−1.5) = 0.223. A density of 0 disables the fog. Mutating. |
| `render_compose` | `path` (must end `.png`), `diffuse`/`specular`/`emission` (paths to pass PNGs, at least one required) | `{"op":"render_compose","path":"final.png","diffuse":"main_diffuse.png","specular":"main_specular.png"}` — sums render passes back into the final image (v2.0 P11 slice 2). Passes are decoded to linear, summed, and encoded with the same exposure/sRGB rule as the direct render, so the composed image matches it within 8-bit quantisation. Refuses `shadow`/`depth` passes (they are not light, they cannot be summed) and size mismatches. Read-only. |
| `render_denoise` | `path` (a PNG), `out` (default `<stem>_denoised.png`), `radius` (0–8, default 2), `sigma_space` (≥ 0, default 1.5), `sigma_color` (≥ 0, default 0.1) | `{"op":"render_denoise","path":"noisy.png"}` — bilateral (edge-aware) denoise of a rendered PNG in linear space (v2.0 P11 slice 2). The filter keeps a sharp edge (a step much larger than `sigma_color` is not blurred across) while averaging the noise away. Returns `path`, `noise_before`/`noise_after` (mean squared deviation from the 3×3 local mean, in linear space) and `mean_abs_change`. Read-only. |
| `light_bake` | `target` (mesh/node name), `size` (1–2048, default 256), `name` (default `T_LightBaked`), `path` (optional, also writes the PNG) | `{"op":"light_bake","target":"Floor","size":256}` — bakes direct irradiance (punctual lights + environment, no indirect bounces) into a texture over the target's UV layout (v2.0 P11 slice 2). The baked texture is stored in the scene texture store under `name` and is sRGB-encoded; a white plane under a straight-down Sun of intensity 1 bakes to a mean linear radiance of 1/π = 0.3183, matching the direct-only render. Refuses a mesh with no UVs or an out-of-range size. Mutating — stores a texture. |

**Intent compilation, Family A (v3.0 P13 slice 1)**

Family A is a deterministic, rule-based intent compiler over a documented grammar — no neural model, no language model in the engine, no GPU on the host. The grammar is shapes (cube, sphere, cylinder, cone, torus, plane), sizes (big/small/tall/wide, numbers with m/cm/mm), colours (the built-in English colour words), finishes (rough/smooth/metallic/matte/glossy), counts, placement (next to/above/under/below/behind/in front of/on the ground/centered/in a row), styles (medieval/modern/rustic/industrial/futuristic/minimal) and negatives ("no cylinders", "no sharp edges"). A word outside that grammar is reported as unmapped and becomes a blocking question (`intent_clarify`) instead of being guessed at. The compiled spec, plan, conformance suite and style lock live in `Scene::intent` and are serialized in scene JSON, so save/load, undo and the journal round-trip them. The four state-storing ops are `intent_compile`, `intent_multimodal`, `intent_to_tests` and `intent_style_lock`; every other intent op is read-only.

| op | arguments | example |
|---|---|---|
| `intent_compile` | `brief` (required, the brief in the documented grammar) | `{"op":"intent_compile","brief":"a red cube next to a blue sphere"}` — parses the brief into a typed spec (clauses, assumptions, blocking questions, unmapped words, completeness) and builds an executable op plan stored on the scene; run the plan's steps with `ops` to build the asset. Refuses a brief with no buildable object, naming the blocking questions. Mutating — stores spec and plan. |
| `intent_clarify` | `brief` (optional; uses the stored spec when omitted) | `{"op":"intent_clarify"}` — the blocking questions for the brief, with the unmapped words that caused them. Read-only. |
| `intent_conformance` | `brief` (optional; uses the stored spec/suite when omitted) | `{"op":"intent_conformance"}` — scores the live scene against the brief clause by clause (exists/size/colour/finish/placement/count/absent/style, each 0–1 with measured values) and an overall score; conforms when the overall is 1. Provenance comes from the Document journal: a build counts as "built by a plan step" only when the journal records that planned op succeeding. Read-only. |
| `intent_deviate` | `brief` (optional, as `intent_conformance`) | `{"op":"intent_deviate"}` — the checks that fail, with measured values and the reason each failed. Read-only. |
| `intent_infer_params` | `brief` (required) | `{"op":"intent_infer_params","brief":"a big red cube"}` — the parameters the brief implies for each object (shape, size, colour, roughness, metallic, placement, count) plus the style and the assumptions made where the brief was silent. Read-only. |
| `intent_negatives` | `brief` (optional; uses the stored spec when omitted) | `{"op":"intent_negatives"}` — checks every negative constraint in the brief ("no cylinders", "no sharp edges") against the live scene; a shape is absent only when no live mesh node is that shape (a built-then-deleted shape is absent). Sharp edges are measured by a smooth-shading proxy, not a dihedral-angle census — the proxy is documented, not hidden. Read-only. |
| `intent_multimodal` | `text` (optional brief text), `image` (optional texture name in the scene), `mesh` (optional mesh node name), `sketch` (optional sketch name); at least one required | `{"op":"intent_multimodal","text":"a red cube","mesh":"Hero"}` — combines text with a reference image, a reference mesh (its measured size, vertex/face counts and material colour are read into the spec) or a sketch (recorded as a shape hint for an extruded profile). Stores the combined spec and plan on the scene. Refuses a named texture/mesh/sketch that is not in the scene. Mutating — stores spec and plan. |
| `intent_spec_diff` | `brief_a`, `brief_b` (both required) | `{"op":"intent_spec_diff","brief_a":"a red cube","brief_b":"a blue cube"}` — the semantic diff between two briefs: added/removed clauses, changed shapes (same shape, different parameters) and a 0–1 similarity from the shared clauses. Read-only. |
| `intent_to_tests` | `brief` (optional; uses the stored spec when omitted) | `{"op":"intent_to_tests"}` — compiles the brief into a conformance suite (checks) stored on the scene, so `intent_conformance` can score against it later without re-parsing. Mutating — stores the suite. |
| `intent_from_doc` | `doc` (required, the document text; requirements are list items or lines containing must/shall/should/needs to/required/has to) | `{"op":"intent_from_doc","doc":"- Build a red cube\n- The cube must be 2m wide"}` — extracts the requirements from a document, parsing each into intent clauses, and reports how many lines were ignored as prose. Read-only. |
| `intent_completeness` | `brief` (optional; uses the stored spec when omitted) | `{"op":"intent_completeness"}` — scores the brief 0–1 on how much of a buildable asset it actually states (objects, size, colour, placement, style, negatives, counts) and names what is missing. Read-only. |
| `intent_assumptions` | `brief` (optional; uses the stored spec when omitted) | `{"op":"intent_assumptions"}` — every assumption the compiler recorded where the brief was silent (default size 1 m, default colour, row placement, a ground plane when "on the ground" was said). Read-only. |
| `intent_decompose` | `brief` (optional; uses the stored spec when omitted) | `{"op":"intent_decompose"}` — the brief broken into subtasks (one per object plus a ground task and a verify task) with `depends_on` edges: a build placed next to/above/under another object depends on that object's build, and every build depends on the ground. Read-only. |
| `intent_expand_set` | `theme` (required: `medieval street`, `forest`, `village`) | `{"op":"intent_expand_set","theme":"medieval street"}` — expands a theme into a deterministic set of assets (fixed layouts, no randomness: the same theme always expands to the same set) with an executable plan. Refuses an unknown theme, naming the supported ones. Read-only. |
| `intent_ambiguity_report` | `brief` (optional; uses the stored spec when omitted) | `{"op":"intent_ambiguity_report"}` — every ambiguous word in the brief (round, light, bank, flat), the readings it could take, and which reading the parser took and why. Read-only. |
| `intent_style_lock` | `style` (a named style: `medieval`, `modern`, `rustic`, `industrial`, `futuristic`, `minimal`) OR `palette` (colour names or [r,g,b]), `roughness` ([lo,hi]), `metallic` ([lo,hi]), `banned` (shape names), `name` | `{"op":"intent_style_lock","style":"medieval"}` — binds a style lock on the scene: a palette and roughness/metallic ranges every mesh material must honour, plus banned shapes. Named styles carry fixed palettes (medieval: brown/gray/gold/beige; modern: white/black/gray/silver; rustic: brown/beige/green/gray; industrial: gray/black/silver/brown; futuristic: white/silver/blue/black; minimal: white/gray/black). Refuses an unknown style or palette colour. Mutating — stores the style lock. |

**Self-verification, Family B (v3.0 P13 slice 2)**

Family B checks the asset against itself, its brief and its own history — no vision model, no learned proportions, no ML calibration anywhere. The rules are written down in `engine/src/scene/verify.hpp` and measured from the live scene. The silhouette (B02) is the projected coverage mask rasterised from the same camera math as the preview renderer, because the preview bakes a gradient backdrop + ground grid and carries no alpha channel, so the mask cannot come from the render. Proportions (B03) come from a documented reference-ratio table (humanoid leg/height 0.48–0.53, torso 0.28–0.34), never a model. Confidence (B09) is a weighted aggregate (silhouette 0.25, topology 0.30, material 0.25, proportion 0.20), not ML calibration. B04's colour half compares channel dominance, not absolute sRGB: a render shades its pixels and the preview adds a grey ambient wash, so a red cube renders as (227, 113, 99), far from its (0.82, 0.18, 0.14) albedo in absolute terms, but stays red-dominant on every face. B01 is the only mutating verify op (it applies corrections to the live scene); B13 and B17 write files but change nothing in the scene; every other Family B op is read-only and pushes no undo step. B17's manifest is the baseline B18 diffs against and B19 gates on. B20 runs the suite `intent_to_tests` stored. The suite-ordering wart is fixed (v3.0 P13 slice 3): `intent_to_tests` with no brief reuses the stored plan instead of rebuilding it, so a suite generated after the plan ran names the plan's meshes (`Cube`/`Sphere`), not the deduped `Cube_2`/`Sphere_2` a rebuild would produce — a suite generated after the run now scores 10/10 on the A09 flow.

| op | arguments | example |
|---|---|---|
| `verify_render_critique` | `max_rounds` (1–12, default 4) | `{"op":"verify_render_critique"}` — renders, scores (silhouette + exposure + contrast), applies the correction the measurement names (too dark: add or raise a Sun; too bright: dim the Sun; framing off: move the camera), and repeats until the score is ≥ 0.95 or the improvement falls below 0.02. The dark/bright bands (0.15/0.85 mean luminance) match the B15 classifier, so the two ops agree on what "too dark" means. Mutating — applies corrections. |
| `verify_silhouette` | `width`/`height` (default 160×90) | `{"op":"verify_silhouette"}` — the projected coverage mask score: coverage, components, holes, hull ratio, 0–1 score and a verdict (`readable`/`good`/`weak`). A default unit cube scores 0.798 ("weak", coverage 0.021 — the auto-framed cube is small in frame; the check measures framing, not the mesh); a 4 m cube scores 1.0. Read-only. |
| `verify_proportion` | — | `{"op":"verify_proportion"}` — plausibility against the reference-ratio table. Basis `rig` when Hips/Head/Foot.L bones are present (heights read from world matrices, since bone translations are parent-local), `brief` when a brief states sizes, `generic` otherwise (aspect check only). Read-only. |
| `verify_conform` | — | `{"op":"verify_conform"}` — does the render match the words: the Family A intent checks plus colour presence per brief colour, combined 0.5/0.5. On "a red cube next to a blue sphere" after the plan runs: intent 1.0, colour 0.5 (red presence 0.785, blue 0.215), combined 0.75. Read-only. |
| `verify_multi_view` | — | `{"op":"verify_multi_view"}` — front/side/three-quarter/top, each scored (silhouette + coverage + exposure), worst view named. A cube's worst view is top (0.5). Read-only. |
| `verify_topology_health` | — | `{"op":"verify_topology_health"}` — every defect class per mesh (holes, non-manifold, degenerate, non-finite, inverted winding) with geometry hashes, plus a 0–1 score and verdict (`clean`/`defects`/`broken`). A cube is clean, 1.0; a plane has 4 boundary edges and one `holes` defect. Read-only. |
| `verify_repair_plan` | — | `{"op":"verify_repair_plan"}` — the ordered fix-op list for the detected defects; every fix names a real op that exists (holes → `fill`), and a defect with no fix op is listed under `unfixable`. A cube needs 0 steps; a plane needs 1. Read-only. |
| `verify_adversarial` | — | `{"op":"verify_adversarial"}` — tries to break the asset (decimate to 25%, displace 0.2, scale to 0.01) on a copy and reports what broke. On a cube: 3 stresses, 1 breaks (decimate_25: 12 faces to 2, volume drift 1.0). Read-only. |
| `verify_confidence` | — | `{"op":"verify_confidence"}` — per-asset confidence as the weighted aggregate (silhouette 0.25, topology 0.30, material 0.25, proportion 0.20) with each check's score, confidence and reason. A cube scores 0.949. Read-only. |
| `verify_uncertainty` | — | `{"op":"verify_uncertainty"}` — the same checks as `verify_confidence`, plus the weakest check named. On a cube the weakest is `proportion` (generic basis, confidence 0.4). Read-only. |
| `verify_hallucination_guard` | `claimed` (required: [{"op", ...}, ...] — the ops an agent claims to have applied) | `{"op":"verify_hallucination_guard","claimed":[{"op":"create","name":"Box"},{"op":"subsurf"}]}` — checks each claimed op against the Document journal (and, for creates, the live nodes): applied, failed, or hallucinated (no successful journal entry and no such node). Read-only. |
| `verify_convergence` | `scores` (required: at least 2 measured scores), `epsilon` (default 0.02) | `{"op":"verify_convergence","scores":[0.5,0.7,0.71]}` — stop when the last improvement is below epsilon, otherwise continue. Read-only. |
| `verify_contact_sheet` | `path` (required, must end `.png`) | `{"op":"verify_contact_sheet","path":"sheet.png"}` — front/side/three-quarter/top in one 320×180 PNG for one-shot review. Writes a file; the scene is unchanged. |
| `verify_material_critique` | — | `{"op":"verify_material_critique"}` — PBR plausibility per material (albedo luminance, roughness/metallic ranges, emission) plus the render's blown/crushed fractions. A default cube scores 1.0; a near-black albedo (0.02) scores 0.75 with "albedo near black (luminance 0.020000): renders as a hole". Read-only. |
| `verify_render_classify` | — | `{"op":"verify_render_classify"}` — the render failure class, not a vibe: `empty`, `too_dark`, `blown_out`, `low_contrast`, `framing`, `ok`, checked in priority order against measured numbers, with the measurements returned alongside. A cube classifies `ok`. Read-only. |
| `verify_oracle_synth` | `type` (required: `chair`, `table`, `character`, `vehicle`, `prop`, `building`) | `{"op":"verify_oracle_synth","type":"chair"}` — authors the pass/fail oracle (exists/size/count checks with role names) for a new asset type. A chair oracle has 6 checks (Seat, Back, Leg exist; 4 Legs; Seat and Back sizes). Read-only. |
| `verify_evidence` | `dir` (required) | `{"op":"verify_evidence","dir":"evidence"}` — bundles renders, metrics, spec and op journal per asset: `preview.png`, `contact_sheet.png`, `manifest.json` (mesh stats with geometry hashes, render and silhouette numbers, topology census, conformance when a brief is stored, journal). Writes files; the scene is unchanged. |
| `verify_self_diff` | `baseline` (required: a `manifest.json` from `verify_evidence`) | `{"op":"verify_self_diff","baseline":"evidence/manifest.json"}` — diffs the live scene against the baseline: per mesh same/changed/added/removed, with the geometry hash, volume drift and face counts. Node scale is a transform, not geometry, so it changes nothing here; a real geometry change (decimate 0.5 on a cube: 12 faces to 6) reports `changed` with volume drift 0.722. Read-only. |
| `verify_regression_gate` | `baseline` (required), `volume_tolerance` (default 0.01), `faces_tolerance` (default 0.05) | `{"op":"verify_regression_gate","baseline":"evidence/manifest.json"}` — blocks a change that degrades a known-good asset: lost watertightness, more boundary/non-manifold edges, volume drift past tolerance, or faces lost past tolerance. A regression fails the op — that is the gate working, not an error — and the data names every regression. A decimated cube fails with 2 regressions. Read-only. |
| `verify_spec_oracle_run` | `suite` (optional inline `{"checks": [...]}`) or `oracle` (same shape); when omitted, the stored Family A suite | `{"op":"verify_spec_oracle_run"}` — executes a compiled conformance suite and reports passed/total/overall, each check with its measured value, score and reason. A check passes at 0.99. On the A09 flow (suite generated before the plan runs) "a red cube next to a blue sphere" passes 10/10. Read-only. |

**Provenance and determinism, Family C (v3.0 P13 slice 3)**

Family C makes assets that can rebuild themselves, byte for byte — no vision model, no learned model, no neural anything. Lineage is derived by replaying the recorded op journal and diffing geometry; the recipe is the journal itself; minimisation is greedy replay-and-compare. Content addressing is FNV-1a over the canonical JSON dump (`fnv1a:<16 hex>`), a kiln-local hash — NOT the braid's BLAKE3 `br` CID, because the engine has no BLAKE3 and no Ed25519 and cannot mint a braid node. `prov_braid_commit` builds the commit record the braid bridge accepts (`braid_payload`, exactly what `braid_bridge.commit_fact("kilnz-lineage", ...)` takes) and keeps the hash chain in the scene; the signed submission is the Python layer's job (`mem20kilnz/braid.py::submit_lineage_commit`), which reports honestly when the braid extension is not built. `prov_cross_machine` verifies the *conditions* for cross-machine determinism (fixed seed, no absolute paths, no timestamps, replay-identical) — it does not run on another machine, and it says so in its data. Vertex lineage (C09) is exact for order-preserving ops and index-based best effort after a remeshing op reindexes the vertices; the op result states the method and names any mesh whose lineage went through a remap. The per-mesh edit chain (C14) is the exact record — which journal ops touched the mesh — and the two ops complement each other by design. Origin (C20) is derived from the journal: created by an intent plan step or a direct agent op is `generated`; created by an import op is `imported`; created by an op whose actor is `human` is `authored`; an explicit override (actor + reason) always wins. Provenance state (seed, embed flag, stamp, annotations, manifest, commit chain, origin overrides) lives in `Scene::provenance` and is serialized in scene JSON, so save/load, undo and the journal round-trip it. The seven storing ops are `prov_seed` (with a seed), `prov_recipe` (with `embed`), `prov_stamp` (with `store`), `prov_change_journal` (with `annotate`), `prov_tamper_detect` (with `store`), `prov_braid_commit` (appends to the chain; `verify` only reads it) and `prov_honest_origin` (with an override); every other prov op is read-only and pushes no undo step. The GLB exporter embeds seed, stamp, recipe, commit chain and manifest under `asset.extras.kiln` when there is anything to embed — merged with the existing `kiln_fps` extras, and null when there is nothing, so the no-provenance export stays byte-identical.

| op | arguments | example |
|---|---|---|
| `prov_seed` | `seed` (optional positive integer) | `{"op":"prov_seed","seed":42}` — sets the generation seed, embedded in GLB extras on export. Bare `{"op":"prov_seed"}` reports the seed (or that none is set). Mutating when a seed is given, read-only otherwise. |
| `prov_recipe` | `embed` (optional boolean) | `{"op":"prov_recipe"}` — the recipe: the successful journal ops, in order, with a hash and whether the journal is complete (under the 4096-entry cap). `{"op":"prov_recipe","embed":true}` turns GLB recipe embedding on. Mutating when `embed` is given, read-only otherwise. |
| `prov_replay` | `path` (optional GLB file) | `{"op":"prov_replay"}` — replays the live journal into a fresh scene and compares its signature with the live scene. `{"op":"prov_replay","path":"asset.glb"}` rebuilds from that file's embedded recipe and compares per mesh against the embedded manifest. File-writing ops are skipped and named. Read-only. |
| `prov_stamp` | `store` (optional boolean) | `{"op":"prov_stamp"}` — spec hash + engine version + op count + op-set hash. `{"op":"prov_stamp","store":true}` stores the stamp on the scene (embedded in GLB extras on export). Mutating when `store` is true, read-only otherwise. |
| `prov_environment` | — | `{"op":"prov_environment"}` — engine build, flags and platform: compiler, C++ standard, build date/time, platform/arch, CPU cores, assimp and zlib versions, op count, protocol version. Read-only. |
| `prov_rng_isolation` | `stream` (required, an asset/stream name), `count` (1–1024, default 8), `offset` (default 0) | `{"op":"prov_rng_isolation","stream":"hero","count":8}` — draws from an independent deterministic splitmix64 stream per asset: a pure function of (master seed, stream name, draw index), so no stored state can drift and advancing one stream cannot touch another. The master seed is the scene's generation seed when set, else the documented default. Same stream + offset gives the same draws; different streams give different draws. Read-only. |
| `prov_determinism_check` | `a` + `b` (two file paths) OR `build` (true) | `{"op":"prov_determinism_check","a":"x.glb","b":"y.glb"}` — are the two files byte-identical, with the first differing offset when they are not. `{"op":"prov_determinism_check","build":true}` — rebuilds the live journal twice into fresh scenes, exports both to temp files (removed afterwards) and byte-compares them. Read-only. |
| `prov_cross_machine` | — | `{"op":"prov_cross_machine"}` — the conditions for cross-machine determinism, each checked and named: fixed seed, no absolute paths in the scene JSON, no timestamp keys, RNG seeded, journal replays to the same scene signature. Reports `cross_machine_safe` only when every check passes, and states plainly that no second machine was involved. Read-only. |
| `prov_vertex_lineage` | — | `{"op":"prov_vertex_lineage"}` — traces which op produced which vertex, by replaying the journal step by step and diffing positions: a vertex that appears or moves is attributed to that journal index. Node transforms do not move mesh positions, so a `translate` does not re-attribute. An op that changes a mesh's vertex count is flagged in `remapped_at` and its lineage is index-based best effort. Read-only. |
| `prov_scene_graph_lineage` | — | `{"op":"prov_scene_graph_lineage"}` — prompt → op → node → mesh as a graph of nodes and edges: the stored brief, each plan step (or manual journal create), each scene node and the mesh it holds, with `compiles`/`creates`/`holds` edges. Read-only. |
| `prov_change_journal` | `annotate` (optional object: `journal_index`, `actor`, `reason`, `target`) | `{"op":"prov_change_journal"}` — the attributed change log: every journal entry with its actor (explicit, or `agent` by default), reason and annotations. `{"op":"prov_change_journal","annotate":{"journal_index":0,"actor":"human","reason":"client asked for red"}}` records actor + reason against one entry. Mutating when `annotate` is given, read-only otherwise. |
| `prov_rebuild_verify` | `path` (optional reference GLB file) | `{"op":"prov_rebuild_verify"}` — full reproducible-build check: replay the journal, export to a temp file, byte-compare with a fresh export of the live scene (or with `path` when given). Reports identical/bytes/first-diff. Temp files are removed afterwards. Read-only. |
| `prov_tamper_detect` | `store` (optional boolean), `baseline` (optional manifest path) | `{"op":"prov_tamper_detect","store":true}` — stores the live manifest as the baseline. `{"op":"prov_tamper_detect"}` — compares the live scene against the stored manifest (or the `baseline` file): per mesh same/changed/added/removed with geometry hash, faces and volume, plus whether the recipe or spec hash changed. The recipe hash in the baseline excludes the `prov_tamper_detect` bookkeeping ops themselves on both sides of the comparison — a tamper_detect op is journaled after it returns, so including them would invalidate a baseline the moment it is stored. Mutating when `store` is true, read-only otherwise. |
| `prov_lineage_through_edit` | `mesh` (required) | `{"op":"prov_lineage_through_edit","mesh":"Cube"}` — the op chain that touched one mesh: origin op plus every later journal op naming it, each with actor and reason. A mesh no create op names can only have arrived by import; the import op(s) are reported as the inferred creator, and the inference is labelled as one. Read-only. |
| `prov_semantic_diff` | `from`, `to` (journal indices, default 0..end) | `{"op":"prov_semantic_diff","from":0,"to":5}` — diffs the scene against its own history: replays the journal to both points and reports each mesh as added/removed/geometry-changed with face/volume deltas, plus which op kinds ran between the two points. Read-only. |
| `prov_intent_diff` | `from`, `to` (journal indices, default 0..end) | `{"op":"prov_intent_diff"}` — separates what the human changed from what the agent did: an op is human only when its actor is `human`; an op matching a stored intent-plan step is agent work from the prompt; everything else is agent work by default. Read-only. |
| `prov_braid_commit` | `message` (optional), `verify` (optional boolean) | `{"op":"prov_braid_commit"}` — content-addressed lineage commit: the manifest plus its FNV-1a hash, chained to the previous commit's hash, stored in the scene's commit chain, with the `braid_payload` the bridge accepts. Not submitted to the braid — submission is the Python layer's job. `{"op":"prov_braid_commit","verify":true}` re-derives the whole chain (hashes and parents) instead of appending. Mutating, except `verify` which is read-only. |
| `prov_recipe_portable` | — | `{"op":"prov_recipe_portable"}` — does the recipe run on another machine: no absolute paths in the recipe, every op known, journal complete under the cap, no file-writing ops (listed in `file_ops` when present). Reports `portable` only when every check passes. Read-only. |
| `prov_recipe_minimize` | — | `{"op":"prov_recipe_minimize"}` — greedy backward elimination: removes each journal entry from last to first, keeping it removed only when the replay still reproduces the scene signature exactly; file-writing ops are dropped first, failed ops never counted. A create+delete pair both survive, because removing either alone breaks the replay — that limit is reported, not hidden. Read-only. |
| `prov_honest_origin` | `override` (optional object: `mesh`, `origin` (`generated`/`authored`/`imported`), `actor`, `reason`) | `{"op":"prov_honest_origin"}` — origin per mesh, derived from the journal: creator op decides — intent-plan step or direct agent create is `generated`, create with actor `human` is `authored`, a mesh no create op names arrived by import is `imported`. The creator is matched by the holding node's name, since the mesh itself takes its primitive's name (a node called HumanBox holds a mesh called "Cube"). Origins are keyed by mesh name, and mesh names are not unique — two cube nodes hold two meshes both called "Cube", and the origins object holds one "Cube" entry. `{"op":"prov_honest_origin","override":{"mesh":"Cube","origin":"authored","actor":"human","reason":"modelled by hand"}}` records an explicit override, which always wins. Mutating when `override` is given, read-only otherwise. |

**Agent protocol, Family D (v3.0 P13 slice 4)**

Family D is the contract agents talk to each other through — no network, no server, no second process: "multi-agent" means named actors (the `actor` field) or session ids sharing one engine. Locks and leases are enforced in the dispatcher for actor-tagged ops; ops with no actor are anonymous and are blocked while a write lock is held. Time is a logical tick, +1 per successfully applied mutating op (counted from `Document::undo_seq` growth in the `apply_op` wrapper, so failed ops never advance it; a `mutated: false` data flag also suppresses the tick). Lease TTL is in ticks (ops), not seconds. Preconditions are declared in the protocol table and enforced by the protocol batch executors (transaction, plan_apply, job step, checkpoint apply, dep_resolve); single ops keep their own validation so base-op failure messages do not change. Schemas are generated from the live advertised op list at call time: full parameter tables for the 30 proto ops + 18 core ops, generic (honestly flagged) for the rest. Forks are snapshots (scene JSON with `protocol` stripped) plus the ops applied while checked out, recorded by the `apply_op` wrapper; merge replays those ops by name onto the target, and a same-name collision fails the merge naming the conflicting op. Counts are triangles, not stored faces — a unit cube is 12 triangles, 6 stored faces — because that is the unit budgets are written in and the unit Family C's semantic diff counts. A mutating op that changed nothing (duplicate idempotency key, empty transaction, all-failed partial batch, 0-op merge, checkout to the current branch) reports `data["mutated"] = false`, so the dispatcher pops its undo entry instead of advancing the tick. Protocol state (idempotency keys, locks, leases, sessions, branches, jobs, checkpoints, plans, namespaces, tick) lives in `Scene::protocol` and is serialized in scene JSON, so save/load, undo and the journal round-trip it. The journal records top-level ops only: a wrapper's entry is the record of its whole batch, and its inner ops are journal-silent while they run, because journaling both makes a replay apply them twice (once inside the wrapper, once as standalone entries) and `proto_status`'s replay check fails. The branch log is the exception that proves the rule — it notes every leaf (non-proto) op, which is what a merge replays. The tick counts every successfully applied mutating op including wrappers and inners, so a 2-op transaction advances it by 3. Receipts (D27) are content-addressed FNV-1a hash chains over the journal and are UNSIGNED in-engine; signing is the Python layer's job, the same split as `prov_braid_commit` — the proposal says "signed receipts" and the engine provides unsigned receipts with signing as the Python layer's job, recorded here as a deviation rather than a missing feature. The cost model is a static estimator with documented constants; unknown ops report `"known": false`. Decimate is selection-based (it uses the selected mesh and ignores the `mesh` field), so budget and constraint plans are `[select, decimate]`; the `mesh` field stays on the decimate for the cost estimator, which does read it. Mesh names are the primitive's name ("Sphere") while nodes carry the name the caller gave ("Ball"); the protocol's mesh lookup resolves either, the same as the rest of the engine. `proto_status` (D25) never reports ok without a verified surface: it replays the journal and runs the invariant linter, and any `claim` is checked against the live scene with evidence.

**Generation strategy, Family E (v3.0 P13 slice 5)**

Family E is search and portfolio thinking, not a neural model: there is no learned model in the engine and no GPU on this host. A "generation" is a deterministic, seeded variation of the Family A intent plan — the brief compiles to a plan once, and a seed jitters that plan's parameters (size ±5% per axis, translation ±0.1 per axis, albedo ±0.05 per channel clamped to [0, 1], sphere/cylinder/cone/torus segments from {12, 24, 32, 48}) through a splitmix64 stream, so the same seed always builds the same candidate. The Ground plane step and non-create steps are never jittered. Fitness is a named, weighted formula over measured components, never a vibe: critique is Family B's `verify_render_critique` score (0.5 exposure + 0.5 silhouette, measured on the candidate, `max_rounds: 1`; its post-score correction mutates only the disposable clone), conformance is Family A's `intent_evaluate_checks` overall against the unjittered spec and checks (so jitter away from the brief lowers the score), budget is 1 inside `max_tris` and falls linearly past it (`max(0, 1 - (tris - max) / max)`), novelty is the minimum normalized feature distance to any other candidate in the population, style is 1 minus the normalized deviation from a locked reference. Every component is reported separately, so a caller can see what a fitness is made of. Default weights are critique 0.5, conformance 0.3, budget 0.2, renormalized over the components that apply (budget only when `max_tris` is given; novelty only inside a population; style only when a reference lock is active and `reference: true`). The feature vector is [log10(triangles+1), cbrt(volume), bbox dx/dy/dz, mean albedo r/g/b], min-max normalized across the batch (a zero-range dimension carries no signal and is dropped); distance is Euclidean over the kept dimensions divided by sqrt(dims), so it is in [0, 1]. Candidates are built on fresh Documents (empty scenes), never on the live scene, so a search cannot disturb what the agent already built. Only an explicit `apply` / materialize step writes the winning plan to the live scene, atomically: the inner steps run journal-silent and collapse into the wrapper's single undo entry, the same pattern as Family D's transaction, and a failed apply restores the scene snapshot and reports the failing step. Quarantine is a record, not a trash can: a quarantined candidate keeps its full plan, so `gen_quarantine restore` can rebuild it; a failure that is quarantined is never silently retried — the record names the cause, and `gen_retry_strategy` picks a different strategy from the one that failed. Style is material parameters only (palette, roughness, metallic, emission, subsurface scattering): `gen_style_transfer` and `gen_set_coherence` move numbers between materials, they do not reshape geometry to look like the donor. Prompt learning (E14) is a fixed rewrite table over recorded failure causes, not a language model: a cause it does not recognise is reported unhandled with no rewrite, never guessed. `gen_retry_strategy` (E13) is the same kind of table (triangles/budget → budget_first with max_tris 500, colour → reference_lock, placement → re-layout with seed 1, unbuildable → clarify, style → style_transfer, diversity → novelty_search) and never repeats a strategy already in `tried`. `gen_category_templates` (E15) built-ins use only grammar shape words (cube, sphere, ball, box, cylinder, cone, torus, plane) so they always compile through Family A. `gen_curriculum` (E18) complexity is 2 per object clause + 1 per non-default placement + 1 per distinct shape, measured by parsing the brief (placement is a field on an object clause; the parser records the default placement as type "row", so only a placement whose type is neither empty nor "row" counts). `gen_batch_scoring` (E20) overall is 0.5 × mean fitness + 0.3 × diversity + 0.2 × coherence. Generation state (populations, quarantine, templates, reference lock, weight schedules, retry log, learned prompt adjustments, coverage plans, curricula, stored negatives) lives in `Scene::gen` and is serialized in scene JSON, so save/load, undo and the journal round-trip it. Read-only gen ops are `gen_seed_search` (without `apply`), `gen_novelty`, `gen_diversity` (report), `gen_coverage` (without a plan name), `gen_cluster_prompts`, `gen_category_templates` (list/get/instantiate), `gen_weight_schedule` (get/list/apply), `gen_curriculum` (next), `gen_reference_lock` (status/check), `gen_batch_scoring`, `gen_quarantine` (list); a storing op that fails writes nothing, so the dispatcher pops its undo entry. `gen_seed_search` and `gen_budget_first` also become storing when `quarantine_below` is set, because below-threshold and failed candidates are recorded in the quarantine.

Family F is verification as a service: the gate other tools call. Every gate op measures the live scene against a named rule and reports the measurement with its verdict, instead of asking the caller to believe a claim. A finding is `{code, severity, mesh, message, location}` — `severity` is `fail` (the gate fails), `warn` (should fix, gate still passes) or `info` (measured, no judgement) — and `gate_fixable` adds `fix_op` / `fix_params` to each finding. `mesh` is the node's name, not the mesh name: node names are unique in the scene and are what ops address via `target`, while mesh names come from the primitive ("Cube") and repeat across nodes. All twenty gate ops are read-only: they push no undo entry, advance no tick, and write no files. The gate never fixes anything itself; it names the fix. Default budgets (overridable per call, either top-level keys or under `budgets`): `max_tris_per_mesh` 65535, `max_total_tris` 1000000, `max_materials` 16, `max_textures` 32, `max_texture_px` 4096, `max_texture_memory_mb` 256, `max_draw_calls` 512, `max_slots_per_material` 5. LOD ceilings mirror budgets.py: LOD1 60%, LOD2 30%, LOD3 15%. `gate_validate` runs the full suite (topology, budgets, material slots, UV overlap, texel density, normal strength, LOD chain, collision, scale, naming, interpenetration, buried meshes — a mesh fully inside another, sampled points ray-parity tested, warns as `buried_mesh` naming both parts with a measured push-out, #584) and passes with zero `fail` findings. `gate_preflight` and `gate_import_sim` are fixed, documented rule tables over measured scene values — there is no target-engine SDK and no Unity, Godot or Unreal install on this host, so they predict what the target engine's documented importer does, they do not run that importer. Unity's table: 16-bit index limit 65535 vertices per mesh (fail over), texture edge 8192, Z-up to Y-up with a -90deg X rotation on import, metres in and out, quads triangulated on import. Godot's table: 32-bit indices (no 65k limit), texture edge 8192, no axis conversion (glTF is Y-up natively), metres in and out. Unreal's table: 32-bit indices, texture edge 8192, Y-up to Z-up, scale x100 on import (metres to centimetres), a COL_ / UCX_ collision proxy is required (fail without one), and a lightmap UV channel is required (fail when any mesh has no UVs). `gate_perf_predict` estimates 1 draw call per mesh node, 32 bytes per vertex, and texture bytes x 4/3 for mipmaps. `gate_shader_variants` estimates worst case 2^n over the n binary features used anywhere (base-colour texture, normal map, metallic-roughness map, occlusion map, emissive map, SSS, skinned); warn over 256, fail over 1024. `gate_uv_overlap` uses a 16x16 grid over UV space; a triangle overlaps when its UV bounding box shares a cell with another triangle, and the heatmap (16x16 triangle counts, row-major) is returned so the report can be argued with. `gate_texel_density` measures texels per world unit per face as sqrt(uv_area x texel_count / world_area) using the mesh node's base-colour texture, and reports mean / stddev / min / max and the coefficient of variation; faces over 2x the mean or under 0.5x are listed as outliers; warn over CV 0.5, fail over CV 1.0. `gate_normal_strength` decodes the PNG normal map (JPEG normal maps are refused — kiln has no JPEG decoder — and reported, never silently skipped) and measures the effective mean angular deviation of its texel normals from flat (0, 0, 1), with the material's `normal_scale` applied to the tangent-space XY (the raw map measurement rides along as `map_mean_deg`); under 2 deg effective the map is nearly flat and wasted, over 45 deg it is too strong. `gate_nonmanifold` reports edges shared by more than two faces with their endpoint positions (first 20). `gate_degenerate` reports zero-area faces (area under 1e-12), duplicate vertices (same quantised position) and non-finite vertices, with indices (first 20 each). `gate_scale_consistency` compares each mesh's world-space bounding diagonal with the scene median; over 10x either way warns. `gate_naming` enforces one convention for meshes, nodes, materials and textures alike: PascalCase letters, digits and underscores, starting with an uppercase letter, no spaces. `gate_interpenetration` tests triangle pairs in world space with a bounding-box prefilter and a segment-triangle test; coplanar overlapping triangles are NOT counted (the test has no answer for them), and a mesh pair whose triangle product exceeds 200,000 is skipped and reported as `not_checked` rather than silently passed. Collision proxies are a naming convention, not a scene type: a mesh whose name starts with `COL_` or `UCX_` is a proxy, and `gate_collision_proxy` checks that each visual mesh has a proxy whose world-space bounds contain it (1% tolerance); a scene with no proxies reports one `collision_missing` warning per visual mesh, not a failure, unless `require_collision` is set. A proxy named `COL_<visual>` / `UCX_<visual>` has an intended mesh and is not an orphan even when it fails to enclose it — only a proxy with no visual mesh at all is `collision_orphan`. `gate_fixable` follows the `verify_repair_plan` precedent: a finding whose code has a real fixing op in the kernel carries that op and its params (holes → `fill`, non-manifold → `remesh`, degenerate → `weld_distance`, inverted winding → `flip_normals`, over-budget triangles → `decimate` with ratio limit/actual, too-large texture → `texture_bake` at the budget size, UV overlap / out-of-range / texel variance → `uv_unwrap` with seams auto, LOD failures → `lod` rebuild, missing collision → `create` a box proxy sized to the visual mesh, non-enclosing proxy → `scale`, orphan proxy → `delete`, scale outlier → `scale` by median/diagonal, naming violation → `rename` to the sanitised name, interpenetration → `translate` along the least-penetration axis by the measured overlap plus 0.01 in the measured push-out direction, vertex-limit → `decimate`); a finding with no fixing op is listed under `unfixable` with the reason, never given a made-up op. One documented exception: `fill` fills a boundary loop that has no face, so a lone plane's boundary loop — which already has a face — is correctly refused by `fill` ("fill: no loop"); the `holes` → `fill` mapping applies to a missing face, not to a plane. Since v4.5 the kernel has `normal_strength`, `material_merge` and `slot_clear`, so those codes carry real repairs: `normal_strength` → `normal_strength` solving the scale to the midpoint of the weak/strong band, `material_slots_over` → `slot_clear` on the least structural slot (emissive first, base_color last), `over_budget_materials` → `material_merge` of the least-used material into the most-used, `over_budget_textures` → `slot_clear` on the only slot referencing a texture (the clear drops it from the store), `shader_variant_explosion` → `slot_clear` on the only slot contributing a feature. Counts over budget by more than one converge by re-running `gate_fixable` and applying the next named repair. What stays unfixable, with the measured reason: a flat normal map (scaling cannot create detail), a material budget below one, textures no single `slot_clear` can drop (shared by several slots, or already unreferenced), and `non_finite` (no op repairs NaN/infinite vertices).

**Novel geometry intelligence, Family G (v3.0 P13 slice 7)**

Family G is analysis and self-repair that mesh editors do not do. Thirteen geo ops measure and are read-only (`geo_explain`, `geo_defect_survey`, `geo_mesh_diff`, `geo_curvature_budget`, `geo_poly_attribution`, `geo_cost_per_pixel`, `geo_symmetry_detect`, `geo_anomaly`, `geo_health_score`, `geo_detail_allocate`, `geo_engine_breakage`, `geo_rig_from_image`, `geo_complexity_map`); seven repair and mutate, pushing undo like any other mutating op (`geo_canonicalize`, `geo_silhouette_decimate`, `geo_lod_autorepair`, `geo_symmetry_repair`, `geo_pack_feedback`, `geo_retopo_agent`, and `geo_budget_allocate` with `"apply": true`). `mesh` takes a node name, a mesh name, or a node index, the same as the gate. `geo_explain` classifies shape from measured proportions, not the primitive name: a box fills its bounding box (fill over 0.85), a sphere fills about 52% of it, a flat sheet is thin in one axis (under 5% of the longest). `geo_defect_survey` counts boundary edges, non-manifold edges, degenerate faces, duplicate vertices, non-finite vertices and flipped faces (flipped only has meaning on a closed mesh; on an open mesh it reports 0), with the first 20 locations of each class. `geo_mesh_diff` compares two meshes (`a`, `b`) by counts, volume, bounds and nearest-vertex distances both ways; when the vertex product exceeds 200,000 the distance sample is stride-capped and the cap is reported. `geo_canonicalize` centres each mesh at the origin, scales its longest edge to 1.0, and — unless `align_axes` is false — rotates its principal axes (Jacobi eigendecomposition of the covariance, sign-fixed so the largest component of each axis is positive) onto world X/Y/Z; LOD levels are transformed the same way, node transforms are untouched, and the work is in local space. `geo_curvature_budget` measures per-vertex dihedral angle (the angle between the two face normals at an edge; a boundary edge contributes 0, it is a hole, not a crease) and reports flat/low/medium/sharp buckets (under 5 / 5-30 / 30-90 / over 90 degrees), the top 10 vertices, and the share of total curvature carried by the top 10% of vertices. `geo_poly_attribution` splits faces into regions joined by edges whose dihedral is under `crease_deg` (default 30) and reports each region's triangle count, share, area, centroid and dominant-normal label (`+x face`, `top`, or `curved region` when the mean normal is short). `geo_cost_per_pixel`, `geo_budget_allocate` and `geo_detail_allocate` measure visibility with a real software rasterizer: orthographic, 64x64 by default (`resolution`, 8-512), six axis views, z-buffered; a triangle is visible when it covers at least one pixel. `geo_silhouette_decimate` does not freeze silhouette edges in the QEM solver (the solver takes no freeze set): it decimates at the requested `ratio`, measures the silhouette IoU of the result against the original over the same six views, and backs off to gentler ratios (x 0.7 per attempt, down to `min_ratio`, default 0.05) until the IoU meets `min_iou` (default 0.95); the best attempt is applied even when nothing meets the threshold, and `threshold_met` says so. It refuses a mesh that is not a closed surface. `geo_lod_autorepair` fills boundary loops in each LOD level with `fill_loops` and flips level faces whose normal opposes the nearest LOD0 triangle's normal; a repaired level drops its corner attributes rather than writing placeholder UVs for filled faces (`uvs_dropped` reports it). `geo_symmetry_detect` tests six candidate planes (x/y/z through the centroid and through the bbox centre), scoring each by the mean nearest-vertex distance of mirrored vertices, and reports the best plane and whether its score is within `tolerance` (default 0.02 of the bbox diagonal). `geo_symmetry_repair` averages each paired vertex with its mirror counterpart across the best detected plane; a vertex with no counterpart within `tolerance` (default 0.05 of the diagonal) is left alone and counted, never invented. `geo_anomaly` reports spikes (a vertex farther than `spike_factor`, default 3, times the mean edge length from its 1-ring centroid), pinches (two unconnected 1-ring neighbours closer than a quarter of the mean edge), self-intersections (segment-triangle tests with a bounding-box prefilter, adjacent triangles skipped, pair count capped at 200,000), and flipped faces. `geo_health_score` is one 0..1 number with itemised deductions: 0.05 per boundary edge (max 0.30), 0.05 per non-manifold edge (max 0.30), 0.02 per degenerate face (max 0.20), 0.02 per flipped face (max 0.20), 0.01 per duplicate vertex (max 0.10), 0.50 per non-finite vertex, 0.05 for no UVs, 0.05 for no LODs, UV overlap fraction x 0.15 (max 0.15). `geo_budget_allocate` floors every mesh at `floor_tris` (default 12), then distributes the remaining `total_tris` by visibility share, with one redistribution pass for meshes already under their allocation; with `"apply": true` it decimates the over-budget closed meshes and skips the rest with the reason named. `geo_detail_allocate` weights each triangle by area x (0.25 + 0.75 x visibility over the six views) and distributes the `texels` budget (default 1048576) by that weight, reporting the top 20 allocations. `geo_engine_breakage` is a fixed, documented Unity rule table over measured values — there is no Unity install and no target-engine SDK on this host, so it predicts what Unity's documented importer does, it does not run that importer. The table: over 65535 vertices per mesh (fail, fix `decimate`), no UVs (fail, fix `uv_unwrap`), non-uniform node scale (warn, fix `scale`), negative scale (fail, fix `scale`), texture edge over 8192 (fail, fix `texture_bake` at 8192), non-power-of-two texture (warn, fix `texture_bake`); a scene with over 16 materials warns with no fixing op (`fixable: false`, no material-merge op exists in the kernel). `geo_pack_feedback` repacks UV charts into a grid (one cell per packable unit, `padding` default 0.01), re-measuring overlap with `uv_quality` after each iteration, until overlap is at or under `max_overlap` (default 0.05) or `max_iterations` (default 5) is reached; charts are the recorded unwrap seams plus every edge where two faces disagree on a shared vertex's UV. A chart whose own measured overlap is over the threshold is split into single-face units before packing: a per-chart affine move cannot fix overlap inside a chart — a uv_box cube's faces all cover the same square inside one chart, so packing charts whole left overlap at 1.0 through all five iterations. A chart that already packs cleanly stays whole, so a good unwrap is not shredded into faces. `geo_rig_from_image` reads a PNG (`path`; JPEG is refused — kiln has no JPEG decoder) and segments the silhouette by alpha when the image carries it, otherwise by colour distance from the corner background colour (`threshold` default 48); a silhouette that is under 1% or over 95% of the image is refused as unsegmentable. It proposes a rig family from the silhouette aspect (taller than 1.5x wide is biped, wider than 1.5x tall is quadruped, anything between defaults to biped and says so) and a bone map whose limb x positions are row-width minima in the leg band (bottom 15%) and the shoulder band (25-35% of height), with joint heights at fixed fractions of silhouette height (head 0.08, neck 0.18, chest 0.32, pelvis 0.55, knees 0.75, ankles 0.97). This is silhouette proportions, not a pose estimate: there is no vision model in the engine. `geo_retopo_agent` runs `retopo` at the requested `count` (default 1000) and, while the volume error is over `max_volume_error_pct` (default 5.0) or the worst aspect is over `max_aspect` (default 10.0), re-runs at 1.5x the target and/or half the quad planarity, up to `max_attempts` (default 3), keeping the best attempt by score: volume error, plus twice the aspect excess over the limit, plus ten times the volume error over the limit — the volume penalty matters, because without it the first attempt (8.4% error, aspect 3) beat the second (4.5% error, aspect 14) although only the second met the limit; like `retopo` itself the output has no UVs, skin weights, LOD levels or modifier stack. `geo_complexity_map` scores each face as 0.5 x (max vertex dihedral / pi) + 0.5 x (1 - face area / max face area) and bins faces by centroid into a `grid` cubed voxel map (default 8) over the mesh bounds, reporting non-empty cells with mean complexity and the top 10 faces.

**Cross-engine interop, Family H (v3.0 P13 slice 8)**

Family H is format handling as intent preservation, not file shuffling. Every conversion reports what it keeps, loses, or approximates in intent terms (`metallic dropped: FBX/Phong has no metallic slot`), never in byte terms, and a loss the kernel cannot avoid is named in the result instead of silently absorbed. One capability table (`FormatCaps` in `interop.cpp`) drives `interop_lossy_predict`, `interop_intent_preserving` and `interop_material_intent`, so the three can never disagree about what a format carries. `interop_intent_preserving` writes the file with the real writer when `path` is given (GLB/OBJ through the existing exporters, FBX/STEP/IGES/USD/STL/PLY through the cleanroom writers, Alembic through the real SDK) and is a dry run otherwise. `interop_auto_format` scores formats per target from a base table (Unity: FBX 100, GLB 70; Godot: GLB 100, FBX 60; Unreal: FBX 100, GLB 60; Blender: GLB 100, FBX 80) and subtracts 50 when the format cannot carry the scene's skinning or animation, 10 when it cannot embed its textures or carry its lights. `interop_multi_target` and `interop_compat_report` (schema `kiln-compat-report/1`) run fixed, documented rule tables over measured scene values — Unity's 65535-vertex mesh limit, no-UVs errors, texture caps, Unreal's centimetre import scale; there is no Unity, Godot or Unreal install on this host, so these predict what the importers' documented rules do, they do not run those importers. `interop_roundtrip_gate` exports to each format in `formats` (default glb, fbx, obj, step, iges, usd, usdz, abc, stl, ply) under `dir` (default `/tmp/kilnz-roundtrip`), re-imports into a scratch scene, and compares mesh/triangle/vertex counts, volume and bounds; it passes when triangle counts match exactly and volume and bounds are within 1%. Formats that merge every mesh into one (STL, PLY, IGES) are compared on triangles, volume and bounds only, and the per-format result says so. `interop_extension_aware` parses a `.glb` JSON chunk or `.gltf` file and reports every extension used: Draco, meshopt and KTX2/BasisU are honestly `unsupported` — kiln has no Draco decoder (libdraco headers are not installed), no meshopt decoder and no BasisU decoder, so a primitive that exists only in compressed form is reported unusable with the reason, never silently dropped; `KHR_lights_punctual` is supported, the `KHR_materials_*` set and `KHR_texture_transform` are partial. `interop_unit_normalize` converts units (`units`: m, cm, mm, in — the unit the scene is currently in) and up axis (`up`: y, z) by baking `W^-1 * A * W` into local positions, where `W` is the node's world matrix and `A` is the conversion (unit scale, -90deg X rotation for Z-up to Y-up, optional uniform rescale so the longest world bbox edge equals `target_size`); the node transform is untouched, so the conversion is exact for any hierarchy, and a mesh shared by two nodes is refused with the reason named. `interop_axis_convert` converts between Y-up and Z-up (and, with `handedness: left`, mirrors across the YZ plane and reverses each face's winding so the mesh stays outward-facing — the defect survey still reads 0 flipped faces afterwards) and verifies by volume preservation and an inverse round-trip within 1e-4. `interop_bake_transforms` bakes each mesh node's world matrix into its positions (normals by inverse-transpose), resets the node to identity and detaches it; skinned meshes and shared meshes are refused with the reason, and a world transform that shears (non-uniform scale combined with rotation, column dot over 1e-4) is refused rather than baked. `interop_rig_map_infer` walks two bone hierarchies from `source_root` / `target_root` and matches by normalised name (1.0), synonym group (0.9: upperarm/arm, forearm/lower-arm, thigh/upper-leg, shin/calf, hand/wrist, foot/ankle, spine/torso/chest, hips/pelvis, head, neck, shoulder/clavicle, toe, finger), then same depth with bone length within 20% (0.7); unmatched bones are listed both ways. `interop_retarget_foot` remaps a clip's tracks through a supplied `map` or the inferred map, scales location keys by bone-length ratio, and preserves foot contacts with a vertical root correction at planted frames (a frame is planted when the source foot's location track is within 0.02 of its lowest height in the clip); the correction is track-level (root + foot location keys, rotations ignored) and the result says so — it is not a full IK solve. `interop_fbx_write` / `interop_fbx_read` are the cleanroom FBX 7.4 writer and reader (see the FBX section below); `interop_step` writes/reads STEP AP214 or IGES type 128 in the faceted subset (triangles as planar faces, millimetres); `interop_usd` writes/reads USDA text or USDZ (stored-entry zip of that text) — the binary .usd crate is refused. `interop_alembic` writes/reads Ogawa `.abc` via the real Alembic 1.8.12 SDK (vendored under `engine/third_party/alembic`): one OPolyMesh per mesh node under an OXform carrying the node's world matrix (skipped when identity), per-vertex normals and facevarying (per-corner) UVs — the Alembic convention, which Blender's importer reads; a vertex-scope `uv` arrives in Blender as all zeros — static single sample; skinning, animation, materials and lights are not carried, node hierarchy is flattened. The reader accepts Ogawa and HDF5-backed archives (IFactory) and applies ancestor Xform matrices on import. `interop_stl` writes/reads cleanroom STL (binary, or ASCII with `format: stl_ascii`): one merged solid, world transforms baked, facet normals stored per triangle; the reader sniffs ASCII vs binary and rebuilds flat shading. `interop_ply` writes/reads cleanroom PLY 1.0 (ASCII write, ASCII + binary little-endian read): one merged vertex/face list, world transforms baked, quads preserved as 4-index faces, per-vertex normals and UVs where the scene has them, vertex colours from the mesh material albedo (read back as the mean colour on the material albedo). File-writing ops change no scene state and are read-only; file-reading ops (`interop_fbx_read`, `interop_step` / `interop_usd` / `interop_alembic` / `interop_stl` / `interop_ply` with `action: read`) append to the scene and mutate with undo.

**Rigging and animation intelligence, Family I (v3.0 P13 slice 9)**

Family I is rigging and animation that reasons about the rig instead of just building it. `rig_from_proportions` builds a 19-bone biped from measured proportions (`height`, `leg_length`, `arm_length`, `shoulder_width`, `hip_width`, `head_height`; `stance` plantigrade or digitigrade) — the four torso offsets sum to exactly the torso, so the head bone's top lands on the requested height, and `measured_height` reports the head top, not a claim. `rig_family` wraps the existing family builders (biped 19, quadruped 18, avian 24, insect 30, serpent 11) and adds a fish rig (spine + `segments` vertebrae + tail fin + dorsal + pectoral fins). `rig_digitigrade` inserts a metatarsal under each lower leg (heel 0.13 → 0.225 on the biped) and removes it again on the way back, measuring heel height before and after from live world positions; the round trip is exact. `rig_facial` places an 11-bone face-and-ear rig from measured head-mesh bounds when `head_mesh` is given, else from the Head bone's own length. `rig_control_rig` in `auto` mode puts FK controls on the axial chain (Hips, Spine, Chest, Neck, Head) and IK controls on the limb tips (hands, feet), with the same `CTRL_` naming `drive_control` already drives; controls are empty-type nodes, and with no rig it builds 0 controls rather than failing. `rig_map_infer` greedily matches two bone hierarchies by normalised name tokens (camelCase split, separators dropped) plus hierarchy depth plus bone-length ratio — exact token match 1.0, token overlap weighted 0.55, depth 0.20, length 0.25, threshold 0.45 — and reports each match's role (hips/spine/head/leg/arm/tail/wing/face with side) and method (exact/token/structural). `rig_retarget` remaps a clip's tracks through the inferred map (or a supplied `map`), scales location keys by bone-length ratio, and corrects the target root's height at planted frames so the target foot lands on its own rest height. `rig_foot_slide` detects sliding from measured foot world positions (a foot is planted when its height is within `threshold`, default 0.03, of rest; a slide is a horizontal move over `slide_threshold`, default 0.005, between two planted frames) and, with `"apply": true`, shifts the root location keys to cancel each slide: corrections accumulate across a planted run, hold through the clip's later root keys, and release when the foot lifts, so a 0.05 slide goes to 0.0 measured afterwards. `rig_ground_align` plants the root onto a ground mesh by barycentric height under each foot (or a plane at `ground_y`), then tilts the root by the measured slope, trying both tilt signs and keeping the smaller residual. `rig_pole_vector` computes the pole from live chain geometry (bend angle and pole distance measured, not assumed) and, with `"apply": true` and a `pole` target, twists the mid joint about the start–tip axis toward it. `rig_fk_ik_blend` blends the FK and IK pose rotations (Euler lerp, documented) at `blend` 0–1: the endpoints are exact (blend 0 gives the FK tip, blend 1 the IK tip) and the IK residual is reported; an unreachable target is not refused, it returns a large residual. `rig_weight_norm` diagnoses a skinned mesh per defect class (zero-weight vertices, sums off 1, joints that do not exist) and applies the minimal `weight_cleanup` mode (`all` when zero-weight vertices exist, else `normalise`) — there is no dry-run flag; a clean mesh reports mode `none` and `changed` 0. `rig_mocap_import` wraps the assimp mocap importer, drops rotation tracks whose total range is under `static_threshold` (default 0.5 degrees), removes foot sliding the same way `rig_foot_slide` does, and renames the imported clip with `clip` (the `name` field is not read); a rename collision is refused before importing so a failed op leaves no half-imported clip. `rig_motion_blend` blends two clips at their union keyframes at `weight`, copying tracks that exist in only one clip, and — with `preserve_contacts` (default true) — corrects the root height at planted frames. `rig_procedural_gait` synthesises walk, run and idle cycles as real keyframes (swing from stride and leg length, hips bob, arms counter-swing) and measures foot lift and loop closure (walk: 12 tracks, 60 keys over 24 frames, lift 0.060, closure 0.0). `rig_motion_plan` plans `reach`, `move_to`, `crouch` or `look_at` goals via live IK/aim, keys the result into a clip (`name`, default `plan`), and reports the reached error measured afterwards. `rig_validate` checks duplicates, orphans and cycles, zero-length bones, L/R asymmetry (warning), missing expected bones, weights and unbound vertices (only when a skinned mesh exists) and dangling controls, and reports every problem with bone, code, detail and severity. `rig_solve_report` re-runs `apply_constraints` plus IK toward the controls on a pose snapshot, then restores the pose, reporting per-constraint outcomes, IK residuals, and per-bone provenance (`clip`, `constraint`, `manual`, `rest`). `rig_map_infer`, `rig_validate` and `rig_solve_report` are read-only; `rig_foot_slide` and `rig_pole_vector` mutate only with `"apply": true`; the rest mutate.

**mem20 substrate integration, Family J (v3.0 P13 slice 10)**
Family J is Kilnz as a citizen of mem20, not a standalone binary that happens to live in the repo. There is no live mem20 server, no network and no second process in this engine: "the fleet", "the crew", "other agents" and "the orchestrator" are named actors sharing one engine, and a record that was never acted on says so. `mem_toolchest` registers Kilnz with the live op count (`rpc::op_names()`), the live P13 built counts from the registry and the honest hardware line (cpu-only, no GPU on this host); `action: status` reports the registration without storing anything. `mem_catalog` catalogues a live mesh by node name (`target`; the catalogue `name` defaults to it), measuring triangles and a content hash over the mesh's name, positions and faces (kiln-local FNV-1a, the same hash Family C uses), with `origin` native or external — an external asset must name its `tool` and is automatically labelled external. `mem_braid` commits an asset (or the whole scene with `asset: "<scene>"`) into a hash chain (`id` is the content hash, `parent` the previous head); `verify` recomputes each commit's hash from the live mesh and fails the commit whose asset is gone or changed, instead of trusting the record. `mem_skill_capture` learns a skill from the journal's successful ops only (`count` caps how many of the tail are taken; a failed op is never learned) and `run` replays the steps atomically through `apply_op`, restoring the scene on failure. `mem_crew_fanout` partitions `briefs` round-robin across `members` and builds every brief for real through the Family A intent plan, prefixing the member's name onto the meshes it added; a brief that does not compile is reported failed with the reason and its meshes are not invented — members run sequentially in this engine, and the result says so. `mem_task_split` splits a brief's intent plan into tasks with dependencies (a step depends on the latest earlier task that created a node it references) assigned round-robin to `agents`. `mem_cross_tool` runs a chain of `{tool, op}` steps atomically: Kilnz steps execute live, steps naming another organ (`mem20yetiz`, `blender`, …) are recorded as `external` and never executed or reported as Kilnz output, and a failed Kilnz step restores the scene snapshot. `mem_fallback_label` labels external-tool output as external with the tool named; `check` on an unlabelled output reports `origin: native`. `mem_roadmap_report` reads the live P13 registry (built/total per family) and the live op count; phases beyond P13 are reported as not-in-engine, not guessed. `mem_confidence_handoff` sends a handoff record (`from`, `to`, `confidence` and `uncertainty` each 0–1, `payload`); out-of-range values are refused. `mem_capability_advertise` stores and returns the advertisement (live ops, opset version, families, hardware, formats). `mem_failure_log` logs a failure classified by the Family D error taxonomy (`code`, `class`, `retryable`, `fix_op`); the `failed_op` field names the op that failed (the dispatch key `op` is the log op itself, so it cannot carry it). Unclassifiable messages fall back to `E_IO` — that is the taxonomy's own fallback (`kErrorClasses[7]`), recorded in TODO.md, not a failure-log invention. `export` writes the log as JSON to `path`. `mem_recipe_share` shares a prompt-to-op recipe from explicit `ops` or from the journal (`from_journal: true`); `fetch` bumps the recipe's use count. `mem_dedup` groups catalogued assets by content hash, keeps the first catalogued entry of each group and `mark` records the rest as `duplicate_of` it. `mem_request_queue` is the asset queue: `submit` (`agent`, `brief`, `priority` low/normal/high/urgent), `list` (fair round-robin order across agents, so one agent's burst cannot starve the queue), `claim`, `fulfil` and `refuse` (reason required). Fulfil builds the brief for real — measured on a fresh Document first, so the quota decision is made before anything touches the live scene — then catalogues the built asset in draft lifecycle with origin native; an over-quota fulfil is refused with the quota and usage named. `mem_request_protocol` validates a request object against the schema (required `agent`, `brief`; optional `priority`, `asset_type`, `budget` with positive `max_tris`/`max_assets`) and names every bad field, including unknown fields, instead of ignoring them. `mem_quota` sets per-agent quotas (`max_assets`, `max_triangles`; 0 is unlimited), `check` reports `allowed` and remaining, `consume` refuses when it would exceed. `mem_lifecycle` moves an asset through draft → review → published (and archived, which can return to draft); any other transition is refused with the allowed list, and every transition is appended to the asset's history and mirrored into the catalogue entry. `mem_release_bundle` creates a bundle from catalogued assets with a manifest (assets with their hashes, provenance with the opset version) and a manifest hash; `verify` recomputes the manifest hash and re-checks each bundled asset's live hash, and `path` exports the manifest as JSON. `mem_trump` records Kilnz's final say on a task (`decision` native or delegated, with a `reason`); a second decide is refused unless `override: true` with a new reason, and the earlier decision is appended to the history, never rewritten. Read-only actions: `mem_toolchest` status, `mem_catalog` get/list, `mem_braid` list/verify, `mem_skill_capture` list/get, `mem_crew_fanout` list, `mem_task_split` list, `mem_fallback_label` get/check/list, `mem_roadmap_report`, `mem_confidence_handoff` get/list, `mem_failure_log` list/export, `mem_recipe_share` fetch/list, `mem_dedup` report, `mem_request_queue` list/get, `mem_request_protocol`, `mem_quota` get/check/list, `mem_lifecycle` get/list, `mem_release_bundle` list/verify, `mem_trump` get/list. Everything else stores state in `Scene::mem` (serialised in scene JSON, so save/load, undo and the journal round-trip it) or writes meshes, and pushes undo like any other mutating op.

Family K is the MSPaint floor as agent-facing plain-language guarantees, not a human UI: Kilnz is AI-first with no human frontend (Jesse, Dec 7, 2026; vision gate V2), so there is no human canvas in this engine, no pixels, no GUI code and no new human-UI dependency. `ux_single_canvas` reports the one command surface everything funnels into (`apply_op` over JSON-RPC 2.0, four entry points: literal JSON, kiln DSL verb, English intent brief, LLM tool call) and the one mode that exists (`edit_mode`, object/face/edge/vert), which only changes sub-selection granularity — no build op reads it, measured by reading every `edit_mode` mention in `ops.cpp`. `ux_plain_errors` rewrites a real dispatcher error into one plain sentence plus one fix through a documented pattern table (`catalog` lists it); an unmatched error keeps its raw text in the structured result while the plain sentence repeats no jargon and the fix names one next action, and a mistyped op name gets the nearest known op as its fix (`ux_plain_errors` with `action: try` runs the op given under `try_op` — not `op`, which is the dispatch key — on a scratch copy of the live scene and plain-languages the outcome, and refuses file-writing ops up front because the copy would write the file too). `ux_prompt_to_asset` takes one brief, compiles it through the Family A intent compiler, validates the plan on a scratch copy, then applies it atomically — a failure partway restores the scene instead of leaving half an asset — and returns the single visible result (first mesh node added, measured live: name, triangles, colour, shape, one sentence); a brief with no buildable object is refused with the compiler's own plain question, never guessed. `ux_nl_select` scores live measurements (mesh name, measured roundness from bounds and triangle count, material colour dominance against the same eighteen colour words the DSL uses, measured size and position) against the words in the phrase ("pick the round thing") and sets the scene selection like the `select` op; a tie at the top score is refused with both candidates named, and a phrase that matches nothing fails naming what the scene holds. `ux_progressive` is simple by default and full depth one step away: `summary` gives one plain sentence per asset plus scene totals, `detail` with a `target` gives the full measured breakdown (triangles, vertices, bounds, size, material, modifiers, LOD levels, skin joints, UVs). `ux_assumption_prompt` takes a brief (or the stored spec) and rewords the intent compiler's assumptions as plain questions with their defaults ("I'll assume … — is that right?"). `ux_explain_undo` diffs the live scene against the last undo snapshot with the same differ `ux_plain_diff` uses, performs the undo, and narrates it in words; it is listed read-only in the dispatcher so no undo entry is pushed first (like the `undo` op itself). `ux_canvas_markers` stores markers as data records in `Scene::ux` (id, target node name, 3D anchor at the node translation or mesh centroid, severity, message, code, tick) — nothing in this engine draws them; `add`/`list`/`clear` manage them and `from_gate` builds them from a `gate_validate` run (fail becomes error, warn becomes warning), skipping duplicates; markers serialize in scene JSON, so save/load, undo and the journal round-trip them. `ux_plain_diff` diffs the live scene against the last undo snapshot, or two given scene JSON snapshots (`before`/`after`), and reports what changed in plain sentences (added/removed nodes, moves with distance and direction words, resizes, turns, material colour changes, triangle counts, texture adds/removes) plus a structured change list. `ux_plain_confidence` renders `verify_confidence`'s measured numbers through fixed word bands (certain ≥0.9, confident ≥0.75, fairly sure ≥0.6, unsure ≥0.4, doubtful ≥0.2, guessing below) — the message carries no decimals; the numbers stay in the returned data for audit, with the weakest check named in words. Read-only: `ux_single_canvas`, `ux_plain_errors`, `ux_nl_select` (selection only), `ux_progressive`, `ux_assumption_prompt`, `ux_plain_diff`, `ux_plain_confidence`; `ux_explain_undo` performs the undo but pushes no entry; `ux_canvas_markers` mutates except on `list`; `ux_prompt_to_asset` always mutates.

Family L is the generative pipeline layer: routing, gating, verifying and proving neural generation steps — the parts missing from every tutorial and every ComfyUI workflow. Since v4.5 slice 6 (Jesse, Dec 11 2026) it also runs a real generation: `gen_neural_generate` executes LCM_Dreamshaper_v7 (SimianLuo, MIT licence, pinned revision `a85df6a8`) diffusion inference on CPU via ONNX Runtime 1.20.1 — CLIP BPE tokenization, LCM scheduler, classifier-free guidance, VAE decode — and writes a PNG texture/image with provenance (model revision, per-file weight SHA-256, seed, steps, guidance, timesteps, measured latency) recorded in genpipe state. Weights (4.1 GB) are fetched into the neural cache by `tools/fetch_neural.py` and hash-verified before every generation; the runtime is fetched into `engine/third_party/onnxruntime` and linked only when present. Without backend or weights the op refuses by name; there is no procedural fallback and no safety checker (stated in every result). Same seed/prompt/size/steps/guidance/threads reproduces byte-identical output. `gen_neural_status` reports backend, model, licence, cache and per-file weight state (hashes with `"verify": true`). A dispatched job whose stage needs some other neural backend still stays `waiting_for_worker` with the reason named, never reported as generated. What the engine does run, for real, is everything around the model. `gen_provider_registry` keeps the registry of backends (caller-supplied: name, licence, VRAM floor, formats, rate, models); it starts empty, so no model fact is asserted the caller did not provide. `gen_hardware_preflight` measures this host from /proc and the device tree (CPU count, RAM, GPU presence) against a model's requirements and fails with the named reason. `gen_licence_gate` allows, warns or refuses per a documented licence table (apache-2.0, mit, cc-by, cc-by-sa, cc-by-nc, cc-by-nc-sa, proprietary-eval, proprietary-commercial); an unknown licence id is refused, never assumed permissive. `gen_checkout_provenance` records checkpoint id, revision hash, licence and runtime per artifact; `gen_revision_pin` pins exact model revisions and `check` verifies the live registry matches the pin. `gen_worker_dispatch` registers workers and submits/dispatches jobs: a Kilnz-native stage (`build_brief`, `render_turntable`, `gp_buffer`, `keyframe_sheet`, `latent_roundtrip`) runs for real on the live scene, a neural stage is assigned to a worker and recorded, and a job with no suitable worker waits with the reason. `gen_capability_route` picks the cheapest registered backend meeting the modality, VRAM, rate and licence requirements; `gen_prompt_route` derives the modality and detail level from the prompt's own words (video / image / texture / mesh by output type — a plain "a red cube" prompt is modality `mesh`, so a mesh-generating provider advertises `mesh`) and routes through it. `gen_cost_estimate` estimates GPU-seconds and currency from the registry rate table and a documented formula (`gpu_seconds = triangles/1000*0.6 + frames*0.25`) — an estimate, not a price feed. `gen_weight_prefetch` checks the local weights cache for a file and verifies its SHA-256 (implemented in this module because the engine has no SHA-256 anywhere else); a missing file is reported missing with the path, because the engine has no download transport. `gen_weight_verify` is the same SHA-256 check over any file. `gen_pipeline_graph` declares a multi-stage generation as one graph (DAG-validated: every stage input must come from an earlier stage's outputs or `source`) and `run` executes Kilnz-native stages for real and records neural stages as external. `gen_stage_lineage` records artifact hops and `trace` walks the parent chain. `gen_cross_modal_verify` checks the mesh against the prompt (shape and colour words measured against live meshes and materials, independently) and against a source PNG (mean-colour distance plus silhouette IoU against a rendered view); a JPEG source is refused because the engine has no JPEG decoder. `gen_degradation_report` compares the stored Family A intent spec against the live scene and names the requested features that are missing. `gen_fallback_chain` resolves an ordered provider list to the first registered, licence-clear backend, recording every hop with its reason. `gen_plan_dryrun` builds a full plan with cost and time from the brief and the registry and never applies it. `gen_gpu_budget` sets a hard GPU-seconds ceiling per scope and refuses a consume that would exceed it. `gen_batch_shard` splits a batch round-robin across idle registered workers. `gen_quarantine_class` quarantines a failure with a Family D taxonomy class attached. `gen_cross_host_replay` re-runs recorded ops on a fresh Document on this host and compares the FNV-1a scene hash against the recorded one; the origin host is recorded, never claimed to be this host. `gen_latent_roundtrip` encodes a mesh into Kilnz's deterministic geometric latent (bounds, volume, area, centroid, 8-bit quantised over fixed ranges), decodes it to a fitted box and measures volume and centroid error — this is NOT a neural VAE, and the result says so. `gen_seed_derive` derives a seed from the prompt with FNV-1a, so the same brief is reproducible without storing the seed. `gen_negative_report` proves the negative prompt was honoured for measurable words (shape or colour) and says `not measurable` with the reason for the rest. `gen_multiview_consistency` renders orbit views with the module's own rasterizer and reports adjacent-view silhouette IoU and colour agreement. `gen_camera_path` stores keyframe paths (`create`), synthesises an orbit path from a mesh (`orbit`) and samples a pose at `t`. `gen_gp_buffer` rasterizes live geometry into colour, depth, normals and opacity buffers (optionally exported as a `GPB1` binary file). `gen_novelview_video` renders frames along a camera path with the real software renderer and packs them into a real MJPEG AVI (stb JPEG frames, no ffmpeg dependency). `gen_interp_validate` warps frame A toward the midpoint with motion vectors derived from projected vertex motion and compares against the directly rendered midpoint (mean absolute difference and PSNR). `gen_video_to_4d` carves a visual hull from rendered silhouettes (marching-face extraction over a voxel grid, closed by construction) plus one Gaussian-buffer summary per frame, and stores the hull mesh in the scene; volume and silhouette IoU against the source voxelization are measured by point-in-mesh ray casting. `gen_unified_raster` renders mesh triangles and Gaussian splats in one z-buffered pass (splats blend front-to-back with a depth test, so a splat behind a triangle is occluded). `gen_keyframe_sheet` tiles real turntable renders into a contact-sheet PNG. `gen_video_gate` enforces duration, fps, resolution and codec budgets over a supplied spec. `gen_av_sync_verify` measures offset (median, mean, jitter, max) between supplied audio-event and video-frame timestamps. `gen_temporal_score` scores consistency across rendered frames; `gen_flicker_detect` finds per-pixel temporal variance above a threshold and localises the worst region with a bounding box. `gen_geometry_video_roundtrip` renders a turntable, rebuilds through the L29 hull on scratch, and compares volume error and IoU against the source asset. `gen_auto_escalate` moves to the next provider in the chain when a gate fails and records the escalation. `gen_confidence_propagate` records per-modality confidences and carries them downstream through stages (multiplied per stage). `gen_prompt_cache` is a content-addressed prompt/result cache keyed by the FNV-1a prompt hash; `get` bumps the use count. `gen_review_report` assembles a human-reviewable report from stored records (prompt, provider, model, pinned revision, job costs, lineage, confidences, provenance) and can export it as JSON. `gen_stage_contract` declares input/output contracts per stage and `check` verifies them across a graph (an input must be produced by an earlier stage with a matching type). `gen_repro_bundle` ships a generation as a reproducible bundle (prompts, seeds, revisions, weight hashes, outputs) with an FNV-1a manifest hash; `verify` recomputes it. All state lives in `Scene::genpipe` and serializes in scene JSON, so save/load, undo and the journal round-trip it. Read-only: `gen_neural_status`, `gen_hardware_preflight`, `gen_licence_gate`, `gen_capability_route`, `gen_cost_estimate`, `gen_cross_modal_verify`, `gen_degradation_report`, `gen_fallback_chain`, `gen_plan_dryrun`, `gen_latent_roundtrip`, `gen_seed_derive`, `gen_negative_report`, `gen_multiview_consistency`, `gen_gp_buffer`, `gen_novelview_video`, `gen_interp_validate`, `gen_unified_raster`, `gen_keyframe_sheet`, `gen_video_gate`, `gen_av_sync_verify`, `gen_temporal_score`, `gen_flicker_detect`, `gen_geometry_video_roundtrip`, `gen_prompt_route`, `gen_weight_verify`, `gen_provider_registry` list/get, `gen_revision_pin` check/list, `gen_worker_dispatch` list/get, `gen_gpu_budget` get/check/list, `gen_pipeline_graph` list/get, `gen_stage_lineage` trace/list, `gen_checkout_provenance` list/get, `gen_quarantine_class` list, `gen_cross_host_replay` list/compare, `gen_prompt_cache` list, `gen_review_report` list/get/export, `gen_stage_contract` check/list, `gen_repro_bundle` list/get/verify, `gen_confidence_propagate` get/list, `gen_camera_path` get/list/sample. Everything else stores state or mutates and pushes undo like any other mutating op; `gen_video_to_4d` adds the hull mesh to the scene.
**P17 — the brief-to-catalogue factory loop**

Family L built the routing/gating/verifying/proving layer a neural generation step sits on; P17 is the pipeline itself built on that layer, plus Families A, B, E, F and J. There is no neural model, no VAE, no diffusion checkpoint and no GPU on this host, and the factory never generates with a model: a request naming a neural provider/model goes through the Family L machinery (provider registry, hardware preflight, licence gate, worker dispatch) and the neural stage is recorded as `assigned` or `waiting_for_worker`, never `done`. The Kilnz-native seeded generation (Family E) is what builds the geometry, on the same pipeline, gated the same way. `factory_submit` validates a brief (it must compile to at least one object clause) and enqueues an asset request with constraints, budget, target engine (`godot`, `unity`, `blender`, `unreal`, `generic`) and an optional neural provider/model, which must already be registered. `factory_queue` lists the inbox in submission order with the next queued request named. `factory_run` runs one request through the full pipeline — quota check (Family J, refused before any work, request stays queued), neural stage (gated, never done), `intent_compile`, `gen_seed_search` with apply, per-request placement (a row-major grid offset per request so a queue of single-object briefs lands on successive free cells instead of colliding at the plan's origin; node names that break the gate's PascalCase convention are sanitized first, with a `_2`/`_3`… suffix when the sanitized name is taken, so a second cube ships as `Cube001` instead of failing naming as `Cube.001`), `verify_render_critique` + `verify_conform` + `gen_degradation_report`, `gate_validate`, `mem_catalog` + `mem_braid` commit + `prov_stamp`, `mem_release_bundle` — and feeds the measured fidelity, divergence and gate result back into `kilnz_ground`. A failed gate quarantines the built asset (`gen_quarantine_class`, class `E_VALIDATION`) instead of shipping it. `factory_status` returns one request with every stage verdict. `factory_ground` returns the `kilnz_ground` record with means computed from measured builds; the adjustments it causes are documented deterministic rules (candidate count 8, or 12 when a shape word in the brief has at least 2 past builds with mean fidelity below 0.7, or 12 when a shape word has at least 2 recorded game tests with a pass rate below 0.5; the seed list starts from the best seed a matching shape word ever produced), and the adjustment actually applied is recorded on the request. `factory_video` films a shipped asset through Family L's novel-view video path (orbit camera path + real MJPEG AVI) and records the artifact with stage lineage. `factory_neural` runs the neural stage gate on its own for a queued request. `factory_cost` prices a request from the registry rate table (`gpu_seconds = triangles/1000*0.6 + frames*0.25`); with no provider named the cost is null with the reason, never an invented rate. `factory_cancel` cancels a queued request. `factory_report` counts requests by status, lists shipped bundles with caller-supplied prices and measured costs, and reports the ground aggregates. Slice 2 adds four ops. `factory_retry` re-runs a quarantined or failed request from scratch with the ground the failed attempt fed back; it records the retry count, refuses a shipped, queued or unknown request, and refuses a fourth retry, naming the cap of 3 retries. `factory_gametest` records a game-test result (`pass`/`fail`, required) against a shipped request whose asset is still in the scene: the triangle count is measured from the live mesh (a caller-reported count that disagrees is recorded as a mismatch, not trusted), a fresh `gate_validate` run is recorded (labelled scene-wide, because kiln can only gate the scene it is in), the engine load result and notes are stored verbatim, and the result is fed into `kilnz_ground` — game-test counts and pass rates are kept per shape word and drive the same candidate-count rule fidelity does. `factory_batch` runs a batch of queued requests in one call (an explicit `ids` array, or all queued in submission order) and returns per-request verdicts plus one summary; an unknown id or a request that is not queued is recorded as `skipped`, and a failure in one request never aborts the others. `factory_shot` packages a shipped, filmed asset as a shot for mem20's video engine: it writes a real GP-Buffer raster of the live scene (`gen_gp_buffer`, `GPB1`), writes a mem20videoz shot-plan JSON (title from the brief, width/height/fps and duration from the filmed video, one scene named for the asset, obsidian background, camera zoom [1.0, 1.15] slow push-in, gradient + bold text title card naming asset and bundle) that validates against `mem20videoz.domain.validate_plan`, and records stage lineage (`stage: factory_shot`, parent = bundle id). The shot's status is exactly `ready_for_video_engine`: mem20videoz has no callable render interface from kiln, so the engine has not run it — the filmed AVI and the GP-Buffer are carried in the shot record for the engine to pick up. The factory does NOT duplicate Family J's request queue: its `fulfil` builds the brief itself, which would double-build inside a pipeline that runs its own multi-stage build, so the factory keeps its own inbox (the queue cannot hold constraints, budget, target engine or price) and reuses Family J's quota, catalogue, braid, lifecycle and bundle machinery instead. Pricing is caller-supplied `price_usd` plus measured `cost_usd`. All state lives in `Scene::factory` and serializes in scene JSON, so save/load, undo and the journal round-trip it. One factory run is one undo step: inner undo entries are trimmed and the run is journal-suppressed, so the wrapper's own journal entry is the record of the batch. Read-only: `factory_queue`, `factory_status`, `factory_ground`, `factory_cost`, `factory_report`. Everything else stores state or mutates and pushes undo like any other mutating op.


**Cleanroom FBX 7.4 (H13/H14)**

The writer and reader are implemented from the public FBX binary/ASCII node format, with no assimp code path. Binary layout: 27-byte header (`Kaydara FBX Binary  ` + NUL + NUL + NUL + uint32 version 7400), then node records (endOffset u32 — absolute from the start of the file — numProperties u32, propertyListLen u32, nameLen u8, name, properties, nested nodes, 13-byte NUL record closing the child list), a terminating 13-byte NUL record, and a 140-byte footer (version + 120 zero bytes + 16 zero bytes). Properties carry a one-byte type code: `Y` int16, `I` int32, `F` float32, `D` double, `L` int64, `S` string, `R` raw, and arrays `f/d/l/i/b` (count, encoding, compressed length, data; kiln writes encoding 0, uncompressed). Bool P values are written as `I` (int32 0/1), not `C`: the FBX SDK does the same, and assimp parses a `"bool"` P value with `ParseTokenAsInt`, which rejects a `C` token. The object model is FBX 7.4: `FBXHeaderExtension`, `GlobalSettings` (Y-up, cm, right-handed), `Documents`, `References`, `Definitions`, `Objects` (one `Model` + one `Geometry` per mesh node, one `Material` per used material, a root `Model`), `Connections` (geometry→model, material→model, model→parent-model, and the root model→id 0 — without that last link assimp's converter, which walks the hierarchy from id 0, reads zero meshes). Binary object names are stored name + NUL + 0x01 + class (`Cube\x00\x01Model`), the opposite order from the ASCII `"Class::Name"` form. Geometry carries `Vertices` (double array), `PolygonVertexIndex` (last index of each triangle negated), `LayerElementNormal` (ByVertice/Direct), `LayerElementUV` (ByVertice/Direct, when the mesh has UVs) and `LayerElementMaterial` (AllSame/IndexToDirect), each a direct child of `Geometry` with a `Layer: 0` node alongside. Materials are Phong (`ShadingModel: phong`) with `DiffuseColor` (linear), `SpecularColor` 0.2, `Shininess` = 100 * (1 - roughness)^2, `EmissiveColor`/`EmissiveFactor`, and the PBR numbers as custom properties `Kilnz_Metallic`, `Kilnz_Roughness`, `Kilnz_SSS`. Object ids are assigned in scene order from a fixed base, and the CreationTimeStamp carries fixed hardcoded values (not the wall clock), so two exports of the same scene are byte-identical. The writer does not yet carry skinning, animation, lights, cameras or embedded textures; the assimp-based `export_fbx` remains the route that carries skinning. The reader parses binary records generically (zlib-compressed arrays are refused with the reason) in both 32-bit (7.4) and 64-bit (7.5, 25-byte records) forms, and the ASCII form (`Name: prop, prop { children }`, arrays as `*N { a: v, v, ... }`) into the same tree, then extracts materials (diffuse → linear albedo, shininess → roughness, `Kilnz_*` properties back to PBR numbers), geometries (triangles fanned from `PolygonVertexIndex`, so an assimp-written quad survives), and models (transforms, geometry/material/parent links from `Connections`); a file with no mesh geometry fails with the reason. Both forms round-trip through the writer and through assimp's importer (verified in `tests/test_p13h.py`).

**STEP / IGES faceted subset (H15)**

STEP AP214: each triangle is an `ADVANCED_FACE` with a `PLANE` surface (`AXIS2_PLACEMENT_3D` from the triangle's point, normal and first edge), an `EDGE_LOOP` of three `LINE` `EDGE_CURVE`s between `VERTEX_POINT`s, gathered into a `CLOSED_SHELL` / `MANIFOLD_SOLID_BREP` per mesh with the product structure (`PRODUCT`, `PRODUCT_DEFINITION_FORMATION`, `PRODUCT_DEFINITION`, `PRODUCT_DEFINITION_SHAPE`, `ADVANCED_BREP_SHAPE_REPRESENTATION`, `SHAPE_DEFINITION_REPRESENTATION`) and the context entities (`GEOMETRIC_REPRESENTATION_CONTEXT`, `GLOBAL_UNIT_ASSIGNED_CONTEXT` with SI millimetres, `GLOBAL_UNCERTAINTY_ASSIGNED_CONTEXT`). Positions are scaled x1000 (metres → millimetres) on write and /1000 on read. The reader parses `CARTESIAN_POINT`, `VERTEX_POINT`, `EDGE_CURVE`, `ORIENTED_EDGE`, `EDGE_LOOP`, `FACE_OUTER_BOUND`, `ADVANCED_FACE`, `CLOSED_SHELL` and `MANIFOLD_SOLID_BREP`; a face whose surface is not a `PLANE` is skipped with the reason named, never approximated as faceted. IGES: each triangle is a type 128 rational B-spline surface, degree 1x1, control net (A, B, C, C) — the standard degenerate-quad way to carry a planar triangle — in the fixed 80-column form (Start, Global with unit flag 2 = millimetres, Directory two lines per entity, Parameter, Terminate); the reader parses type 128 entities only and reports other entity types as skipped.

**USD / USDZ (H16)**

USDA text: one `Xform "Scene"` holding one `Mesh` per render mesh (`points`, `faceVertexCounts`, `faceVertexIndices`, `normals`, `primvars:st` + indices when the mesh has UVs, `subdivisionScheme = "none"`) and one `Material` per used material (`UsdPreviewSurface` with `diffuseColor` linear, `metallic`, `roughness`, bound by `rel material:binding`). USDZ is a zip archive with a single stored (uncompressed) entry `model.usda`, with matching CRC32s and offsets. The reader parses `def Mesh` blocks by brace depth (counts fanned when a count is not 3) and extracts the first `.usda` entry from a USDZ; a file is refused as a binary crate only when it actually starts with the PXR-USDC magic — USDA text at a `.usd` path reads, because that is what kiln's own writer emits. Skinning and animation are not carried in v1.

| op | arguments | example |
|---|---|---|
| `proto_schema` | `name` | `{"op":"proto_schema","name":"create"}` — the parameter table for one op, generated from the live op list; `parameter_coverage` is `full` for the 48 ops with tables (30 proto + 18 core), `generic` for the rest. Read-only. |
| `proto_capabilities` | `requested` (array of op names) | `{"op":"proto_capabilities","requested":["create","fly"]}` — which requested ops are supported, which are missing, nearest-name suggestions (Levenshtein ≤ 3), plus the opset hash. Read-only. |
| `proto_gap` | `ops` (array) and/or `message` (mines a quoted name) | `{"op":"proto_gap","ops":["fly","teleport"]}` — the nearest known op for each unknown name. Read-only. |
| `proto_transaction` | `ops` (array) | `{"op":"proto_transaction","ops":[{"op":"create","primitive":"cube","name":"Cube"},{"op":"translate","target":"Cube","delta":[1,0,0]}]}` — atomic batch: the whole sequence validates on a clone first, then applies live with rollback of scene, journal and undo; inner undo entries collapse into the caller's one. Reports `mutated: false` when nothing applied. |
| `proto_dry_run` | `ops` (array) | `{"op":"proto_dry_run","ops":[{"op":"create","primitive":"cube","name":"Cube"}]}` — runs the ops on a clone; file-writing ops never execute; `live_unchanged` is proved by comparing scene signatures before and after. Read-only. |
| `proto_idempotency` | `inner` (the op to run), `key` (optional) | `{"op":"proto_idempotency","key":"build-1","inner":{"op":"create","primitive":"cube","name":"Cube"}}` — runs the inner op once per key; a repeat returns the stored receipt and changes nothing (`mutated: false`). The inner op is `inner`, not `op`, because `op` already names this op — a nested op under `op` is a duplicate JSON key and cannot be addressed. The key defaults to the canonical op JSON and includes the actor, so the same op from two actors is two submissions. Keys live in `Scene::protocol` and survive journal truncation and save/load. |
| `proto_preconditions` | `inner` | `{"op":"proto_preconditions","inner":{"op":"decimate","ratio":0.5}}` — checks the op's declared preconditions without applying it; each check names its fix op. The inner op is `inner`, not `op`, because `op` already names this op. Read-only. |
| `proto_postconditions` | `inner` | `{"op":"proto_postconditions","inner":{"op":"create","primitive":"cube","name":"Cube"}}` — applies the op on a clone and verifies the declared postconditions; the live scene is untouched. The inner op is `inner`, not `op`, because `op` already names this op. Read-only. |
| `proto_invariants` | `action` (`lint`/`list`/`check`), `invariants` (optional array) | `{"op":"proto_invariants","action":"check"}` — the linter: watertight, no_degenerate, finite, non_empty, valid_materials. Read-only. |
| `proto_readonly` | `action` (`start`/`end`/`list`), `session` (optional id) | `{"op":"proto_readonly","action":"start","session":"review"}` — read-only sessions; the dispatcher refuses mutating ops carrying a live read-only session id. `proto_readonly` itself is exempt so a session can end itself. |
| `proto_fork` | `action` (`fork`/`checkout`/`merge`/`delete`/`list`), `branch` | `{"op":"proto_fork","action":"fork","branch":"alt"}` — branches: snapshots plus the ops applied while checked out; checkout saves the live scene under the branch being left; merge replays the source branch's ops atomically, and a same-name collision fails the merge naming the conflicting op. |
| `proto_lock` | `action` (`acquire`/`release`/`list`), `scope` (`scene` or a mesh name), `owner` | `{"op":"proto_lock","action":"acquire","scope":"scene","owner":"alice"}` — locks; the dispatcher blocks non-owner mutating ops, and anonymous (actor-less) ops are blocked while a write lock is held. Lock management ops are subject to the same actor/owner check. |
| `proto_lease` | `action` (`acquire`/`release`/`renew`/`list`), `scope`, `ttl` (ticks), `owner` | `{"op":"proto_lease","action":"acquire","scope":"Cube","ttl":10,"owner":"alice"}` — leases with a TTL in ticks (ops), not seconds; expired leases do not block; renew extends from the current tick. |
| `proto_cost_estimate` | `inner` or `ops` | `{"op":"proto_cost_estimate","inner":{"op":"decimate","ratio":0.5}}` — static cost estimate with documented constants: create exact via building the primitive in memory, decimate current triangles × ratio, subdivide ×4/cut, render pixels × samples × 0.002 ms, texture w×h×4 bytes, export total triangles × 0.001 ms. Unknown ops report `"known": false`. The single op is `inner`, not `op`, because `op` already names this op. Read-only. |
| `proto_budget_plan` | `mesh`, `max_tris`, `max_texture_bytes` (optional) | `{"op":"proto_budget_plan","mesh":"Ball","max_tris":300}` — solves a decimate plan for a triangle budget plus a texture-bytes budget; the plan is `[select, decimate]` (decimate is selection-based) and is verified on a clone before it is reported. Reports honestly when the budget is unachievable, naming the closest decimation measured. |
| `proto_constraint_solve` | `meshes` (array of `{name, max_tris?}`), `total_tris` | `{"op":"proto_constraint_solve","meshes":[{"name":"A"},{"name":"B","max_tris":100}],"total_tris":400}` — proportional budget allocation across meshes with per-mesh caps; each mesh is solved by measurement on a clone and the whole plan is verified on a clone. |
| `proto_parallel_partition` | `ops` (array) | `{"op":"proto_parallel_partition","ops":[{"op":"create","primitive":"cube","name":"A"},{"op":"create","primitive":"cube","name":"B"}]}` — greedy list-colouring on the read/write conflict graph: file ops read `__scene__` and write `__file__:<path>`; proto ops touch `__protocol__` and recurse into their inner ops. Read-only. |
| `proto_partial_failure` | `ops` (array) | `{"op":"proto_partial_failure","ops":[{"op":"create","primitive":"cube","name":"Cube"},{"op":"decimate","ratio":0.5}]}` — non-atomic batch; reports the applied indices and the classified failures. Reports `mutated: false` when nothing applied. |
| `proto_checkpoint` | `action` (`create`/`apply`/`resume`/`restart`/`status`/`delete`/`list`), `id`, `count` (optional) | `{"op":"proto_checkpoint","action":"create","id":"cp1","ops":[{"op":"create","primitive":"cube","name":"Cube"}]}` — a checkpoint is a snapshot plus its ops plus an applied count; failure pauses with progress kept; `count` limits one apply step (an incomplete step pauses, not done); restart restores the snapshot and resets progress. The id is the caller's when given (cp&lt;N&gt; when omitted); a duplicate id is refused. |
| `proto_job` | `action` (`create`/`step`/`cancel`/`status`/`list`), `id`, `count` (optional, default 1) | `{"op":"proto_job","action":"create","id":"j1","ops":[{"op":"create","primitive":"cube","name":"Cube"}]}` — a job applies up to `count` ops per step; cancel stops a non-done job. The id is the caller's when given (job&lt;N&gt; when omitted); a duplicate id is refused. |
| `proto_stream` | `what` (`journal`/`meshes`), `since`, `count` (default 10) | `{"op":"proto_stream","what":"journal","since":0,"count":10}` — chunked results with `next_since` (-1 when done) and `done`. Read-only. |
| `proto_dep_resolve` | `ops` (array, each with `depends_on` by index or by op `id`) | `{"op":"proto_dep_resolve","ops":[{"op":"create","primitive":"cube","name":"Cube"},{"op":"translate","target":"Cube","delta":[1,0,0],"depends_on":[0]}]}` — Kahn's algorithm, lowest ready index first (deterministic); a cycle or unknown dependency fails before anything runs; execution is atomic. |
| `proto_error_taxonomy` | `message` (optional) | `{"op":"proto_error_taxonomy"}` — the full error-class table (10 classes: E_NOT_FOUND, E_VALIDATION, E_PRECONDITION, E_LOCK, E_LEASE, E_READONLY, E_BUDGET, E_IO, E_TIMEOUT, E_INTERNAL); with a `message` it classifies it. Read-only. |
| `proto_self_describing_error` | `message` | `{"op":"proto_self_describing_error","message":"decimate: no mesh"}` — the error class, a plain-language suggestion, and a `fix` {op, params}. Read-only. |
| `proto_status` | `checks` (optional subset: `replay`, `invariants`), `claim` (optional object) | `{"op":"proto_status"}` — replays the journal into a fresh Document and compares scene signatures, then runs the invariant linter; `claim` fields (meshes, faces, mesh_names, tick) are verified against the live scene with evidence, never asserted. Never reports ok without a verified surface. Read-only. |
| `proto_namespace` | `action` (`create`/`assign`/`delete`/`list`), `namespace`, `mesh` (for assign) | `{"op":"proto_namespace","action":"create","namespace":"alice"}` — namespaces; assign renames a mesh and its nodes under the `ns/` prefix; delete fails while members remain; creating in a namespace prefixes node names at the create sites. |
| `proto_receipt` | `journal_index` (optional) | `{"op":"proto_receipt","journal_index":3}` — FNV-1a hash chain over (previous hash, op), genesis is the content hash of the empty object; the scene hash is measured by replaying the journal prefix. Receipts are UNSIGNED in-engine; signing is the Python layer's job. Read-only. |
| `proto_plan_apply` | `action` (`plan`/`review`/`apply`/`status`/`delete`/`list`), `id`, `approved`, `note` | `{"op":"proto_plan_apply","action":"plan","id":"p1","ops":[{"op":"create","primitive":"cube","name":"Cube"}]}` — a plan validates on a clone and carries a cost estimate; review approves or rejects with a note; apply runs only an approved plan, atomically. The id is the caller's when given (plan&lt;N&gt; when omitted); a duplicate id is refused. |
| `proto_cost_benefit` | `routes` (array of `{name, ops}`) | `{"op":"proto_cost_benefit","routes":[{"name":"a","ops":[{"op":"create","primitive":"cube","name":"Cube"}]},{"name":"b","ops":[{"op":"create","primitive":"sphere","name":"Ball"}]}]}` — scores routes by estimated ms; known routes rank above lower-bound routes (an estimate of 0.0 for an op with no cost model is a placeholder, not a price), and among equally-known routes the cheapest wins; routes with unknown ops are lower bounds. Read-only. |
| `proto_opset_version` | `seen` (optional version string) | `{"op":"proto_opset_version"}` — version `"1:<count>:<hash>"`; with `seen` it reports whether the opset changed — a hash cannot name what changed, and the op says so. Read-only. |
| `gen_seed_search` | `brief`, `count` (default 8) or `seeds` (array), `max_tris` (optional), `weights` (optional object), `novelty` (optional bool), `reference` (optional bool), `negatives` (optional array), `quarantine_below` (optional), `apply` (optional bool) | `{"op":"gen_seed_search","brief":"a red cube","count":8}` — builds one candidate per seed on a fresh scene, scores each by the named fitness, ranks them best first. With `apply` the winner's plan is written to the live scene atomically. Read-only without `apply` (or `quarantine_below`). |
| `gen_population` | `brief`, `count` (default 8) or `seeds` (array), `keep` (default all), `name` (default `pop1`), `max_tris` (optional), `weights` (optional), `novelty` (optional bool), `reference` (optional bool), `negatives` (optional array), `quarantine_below` (optional), `apply` (optional bool) | `{"op":"gen_population","brief":"a red cube","count":8,"keep":2,"name":"p1"}` — generates a population, scores it, keeps the top-k; the rest are recorded rejected, never deleted. The population is stored in `Scene::gen` under its name. With `apply` the kept candidates' plans are materialized live, one atomic apply each. |
| `gen_novelty` | `population` (optional), `count` (default 3) | `{"op":"gen_novelty","population":"p1"}` — novelty over a stored population (candidates without a feature vector are skipped) or, with no population, over the live scene's meshes; returns each candidate's novelty (minimum normalized feature distance to any other) and a greedy max-min diverse subset. Read-only. |
| `gen_quarantine` | `action` (`list`/`add`/`restore`/`clear`), `mesh` + `reason` (for add), `id` (for restore) | `{"op":"gen_quarantine","action":"list"}` — auto-quarantine failures instead of silently retrying: build failures and below-threshold candidates are recorded with their full plan, reason, seed and fitness, and `restore` rebuilds the stored plan atomically. `list` is read-only. |
| `gen_budget_first` | `brief`, `max_tris` (required), `count` (default 8) or `seeds` (array), `weights` (optional), `apply` (optional bool) | `{"op":"gen_budget_first","brief":"a red sphere","max_tris":1000}` — generate inside a hard budget from the start: candidates are scored with the budget component in force, and `over_budget` names how many exceeded it. With `apply` the best is materialized. Read-only without `apply` (or `quarantine_below`). |
| `gen_family` | `mesh`, `count` (default 3) | `{"op":"gen_family","mesh":"Cube","count":3}` — variants of one approved design: clones of the source mesh on fresh nodes, moved apart, with per-variant scale (0.8–1.2 per axis) and a fresh material for colour jitter (materials are shared by index, so a variant that recoloured the shared material would recolour the original). Each variant is scored by critique on a fresh scene containing only it, plus fidelity (1 minus the relative change of the longest bbox dimension). |
| `gen_style_transfer` | `source`, `target` | `{"op":"gen_style_transfer","source":"Cube","target":"Ball"}` — learns style from one asset and applies it to another. Style is material parameters only: albedo, roughness, metallic, emission, subsurface scattering. Geometry is untouched — this op does not reshape the target to look like the source. |
| `gen_set_coherence` | `meshes` (optional array; default all meshes), `reference` (optional mesh), `palette` (optional array of [r,g,b]) | `{"op":"gen_set_coherence"}` — enforces scale, palette and style across a set: each mesh is rescaled to the reference/median longest bbox dimension, its albedo remapped to the nearest palette colour, and roughness/metallic unified to the reference/median. |
| `gen_diversity` | `population` (optional), `threshold` (default 0.1), `cull` (optional bool) | `{"op":"gen_diversity","threshold":0.1}` — pairwise feature distances across a stored population or the live scene's meshes; pairs below the threshold are named as duplicates. With `cull` and a population, the lower-fitness duplicate is quarantined with its plan. Read-only without `cull`. |
| `gen_coverage` | `types` (required array), `have` (optional array), `name` (optional) | `{"op":"gen_coverage","types":["cube","sphere","torus"]}` — plans which asset types a set is missing: present types come from live mesh names lowercased up to the first `_`/digit, or an explicit `have` list. With `name` the plan is stored for `gen_gap_drive`. Read-only without `name`. |
| `gen_gap_drive` | `plan` (a coverage plan name), `max_tris` (optional) | `{"op":"gen_gap_drive","plan":"cov1"}` — generates from catalogue gaps rather than from a list: one brief `a {type}` per missing type (an E15 template is used when one exists for that type), 3 seeds each, best materialized; the coverage plan is refreshed from the live scene afterwards. |
| `gen_cluster_prompts` | `prompts` (required array), `threshold` (default 0.6) | `{"op":"gen_cluster_prompts","prompts":["a red cube","a red box"]}` — detects and merges redundant prompts: token Jaccard similarity with union-find at the threshold; the representative is the prompt with the most content tokens (ties go to the first). Read-only. |
| `gen_retry_strategy` | `brief`, `failure`, `tried` (optional array) | `{"op":"gen_retry_strategy","brief":"a red cube","failure":"too many triangles"}` — on failure change strategy, do not just repeat: a fixed documented table maps failure-cause words to a different strategy (triangles/budget → budget_first, colour → reference_lock, placement → re-layout, unbuildable → clarify, style → style_transfer, diversity → novelty_search). A strategy already in `tried` is never repeated; a cause with no untried strategy is recorded with no strategy. |
| `gen_learn_prompt` | `brief`, `failure` | `{"op":"gen_learn_prompt","brief":"a detailed red cube","failure":"too many triangles"}` — adjusts prompts from recorded failure causes via a fixed rewrite table (triangles/budget → remove "detailed", add "simple low-poly"; colour → add "exact colour match"; placement → remove "next to", add "centred"; style → add "in the reference style"; unbuildable → add "one simple object"). A cause with no row is recorded unhandled with no rewrite, never guessed. |
| `gen_category_templates` | `action` (`list`/`get`/`add`/`instantiate`), `category`, `brief` (for add), `params` (optional) | `{"op":"gen_category_templates","action":"instantiate","category":"chair"}` — per-category generation templates: 10 built-ins (chair, table, lamp, tree, house, car, cup, ball, pillar, donut) using only grammar shape words, plus user templates added by `add` and stored in `Scene::gen`. `instantiate` returns the brief and the parsed spec, read-only. |
| `gen_negative_prompt` | `action` (`add`/`list`/`clear`), `brief`, `negatives` (array, for add) | `{"op":"gen_negative_prompt","brief":"a red cube","negatives":["sphere"]}` — first-class negative prompting, stored per brief. Candidate builders reject violating candidates with the reason named (forbidden shape, or a colour within 0.15 of the forbidden colour); `add` reports which compiled-plan steps the negatives would affect. `list` is read-only. |
| `gen_weight_schedule` | `action` (`list`/`create`/`get`/`apply`), `name`, `preset` (for create), `steps` (optional array, for create), `generation` (for apply) | `{"op":"gen_weight_schedule","action":"create","name":"s1","preset":"balanced"}` — scheduled weighting across a generation run: a step function over generations. Presets are balanced (critique 0.5 / conformance 0.3 / budget 0.2), conformance_first, diversity_first and budget_first; each preset converges to balanced by generation 6. `apply` returns the weights in force at a generation (the latest step at or before it). `get`/`list`/`apply` are read-only. |
| `gen_curriculum` | `action` (`order`/`next`), `briefs` (array, for order), `name` (optional), `done` (for next) | `{"op":"gen_curriculum","briefs":["a red cube","a red cube next to a blue sphere"]}` — simple-to-complex generation order: complexity is 2 per object clause + 1 per non-default placement + 1 per distinct shape, measured by parsing the brief. `order` with a `name` stores the curriculum; `next` returns the following brief given how many are done, read-only. |
| `gen_reference_lock` | `action` (`lock`/`unlock`/`status`/`check`), `mesh` | `{"op":"gen_reference_lock","action":"lock","mesh":"Cube"}` — pins a reference asset as a style anchor: the lock extracts the palette (distinct material albedos), roughness, metallic, longest bbox dimension, triangles and volume. `check` scores a mesh as 1 minus the normalized style deviation (0.4 palette + 0.2 proportions + 0.2 roughness + 0.2 metallic). `status`/`check` are read-only. |
| `gen_batch_scoring` | `population` (optional) | `{"op":"gen_batch_scoring"}` — scores a whole batch aesthetically, not per item: overall is 0.5 × mean fitness + 0.3 × diversity + 0.2 × coherence. Over a stored population the items are the recorded candidates (diversity is the mean pairwise feature distance, coherence is 1 − diversity); over the live scene each mesh is scored by critique on a fresh single-mesh scene and coherence is 1 minus the mean palette distance to the set's mean albedo. Read-only. |
| `gate_validate` | `mesh` (optional node/mesh name or node index), `budgets` (optional object) or top-level budget keys, `require_collision` (optional bool) | `{"op":"gate_validate"}` — the full gate suite through one call: topology, budgets, material slots, UV overlap, texel density, normal strength, LOD chain, collision, scale, naming, interpenetration. Verdict `pass` with zero `fail` findings. An imported mesh is validated the same way as an authored one: the gate measures what is in the scene, not how it got there. Read-only. |
| `gate_budget` | `mesh` (optional), `budgets` (optional object) or top-level budget keys | `{"op":"gate_budget","max_total_tris":1000}` — enforces poly, texture and material budgets: per-mesh and total triangles, material count, texture count, longest texture edge, texture memory (bytes x 4/3 for mipmaps), draw calls. Each budget reports measured, limit and pass. Read-only. |
| `gate_report` | `mesh` (optional), `budgets` (optional object), `require_collision` (optional bool) | `{"op":"gate_report"}` — machine-readable conformance report, not prose: schema `kiln-gate-report/1`, verdict, summary counts, findings grouped by check, the full finding list, and per-check detail. Read-only. |
| `gate_preflight` | `target` (`unity`/`godot`/`unreal`, default `unity`) | `{"op":"gate_preflight","target":"unreal"}` — pre-flights an asset for the target engine from a fixed, documented rule table over measured scene values: vertex limit, texture size, scale range, quads, axis conversion, material mapping, scale, collision, lightmap UV, LOD. No engine install on this host; the table predicts the documented importer. Read-only. |
| `gate_import_sim` | `target` (`unity`/`godot`/`unreal`, default `unity`) | `{"op":"gate_import_sim","target":"unity"}` — predicts what the target engine will do to this asset: quads triangulated, axis conversion, scale factor (Unreal x100, metres to centimetres), material mapping, vertex splits over the 65k limit, texture Y-flip, lightmap UV generation, collision handling. Read-only. |
| `gate_perf_predict` | `budgets` (optional object) or top-level budget keys | `{"op":"gate_perf_predict"}` — predicts draw calls (1 per mesh node), triangles, vertices, texture memory (bytes x 4/3), vertex memory (32 bytes per vertex), total estimated MB. With budgets, each estimate is checked against its limit. Read-only. |
| `gate_texture_budget` | `budgets` (optional object) or top-level budget keys | `{"op":"gate_texture_budget"}` — texture memory and dimension budget checks: per texture the dimensions, stored bytes, mip bytes and longest-edge verdict; totals for count and memory. Read-only. |
| `gate_shader_variants` | `shader_warn_variants` (default 256), `shader_fail_variants` (default 1024) | `{"op":"gate_shader_variants"}` — estimates shader variant explosion as worst case 2^n over the n binary features used anywhere (base-colour texture, normal map, metallic-roughness map, occlusion map, emissive map, SSS, skinned), plus the distinct feature combinations actually used, per material. Read-only. |
| `gate_lod_chain` | `mesh` (optional) | `{"op":"gate_lod_chain"}` — verifies each LOD actually reduces and stays valid: triangle counts strictly decrease, each level's ratio stays under the 60/30/15% ceilings, each level has no degenerate faces and no non-finite vertices. A mesh with no LODs reports `no_lods` (info). Read-only. |
| `gate_collision_proxy` | `mesh` (optional), `require_collision` (optional bool) | `{"op":"gate_collision_proxy"}` — verifies collision proxies enclose the visual mesh: a proxy is a mesh named `COL_*` or `UCX_*`; each visual mesh needs a proxy whose world-space bounds contain it (1% tolerance). No proxies at all is a warning per visual mesh unless `require_collision` is set. Read-only. |
| `gate_material_count` | `budgets` (optional object) or top-level budget keys | `{"op":"gate_material_count"}` — material and slot budget checks: material count against `max_materials`, texture slots per material against `max_slots_per_material` (5). Read-only. |
| `gate_uv_overlap` | `mesh` (optional) | `{"op":"gate_uv_overlap"}` — UV overlap detection with a spatial heatmap: a 16x16 grid over UV space; a triangle overlaps when its UV bounding box shares a cell with another triangle. Returns per-mesh overlap fraction, hottest cell, out-of-range face count and the full heatmap. Read-only. |
| `gate_texel_density` | `mesh` (optional), `texel_cv_warn` (default 0.5), `texel_cv_fail` (default 1.0) | `{"op":"gate_texel_density"}` — texel-density variance report: texels per world unit per face from the mesh node's base-colour texture; mean / stddev / min / max and coefficient of variation, with faces over 2x the mean or under 0.5x listed as outliers. Read-only. |
| `gate_normal_strength` | `mesh` (optional), `normal_weak_deg` (default 2.0), `normal_strong_deg` (default 45.0) | `{"op":"gate_normal_strength"}` — normal-map strength validation: decodes the PNG normal map and measures the effective mean angular deviation of its texel normals from flat, with the material's `normal_scale` applied (raw map mean reported as `map_mean_deg`); under the weak threshold the map is nearly flat and wasted, over the strong threshold it is too strong. JPEG normal maps are refused (no JPEG decoder) and reported. Read-only. |
| `gate_nonmanifold` | `mesh` (optional) | `{"op":"gate_nonmanifold"}` — non-manifold report with locations: edges shared by more than two faces, with endpoint positions and face counts (first 20). Read-only. |
| `gate_degenerate` | `mesh` (optional) | `{"op":"gate_degenerate"}` — degenerate geometry report: zero-area faces, duplicate vertices and non-finite vertices, with indices (first 20 each). Read-only. |
| `gate_scale_consistency` | `mesh` (optional), `scale_outlier_factor` (default 10.0) | `{"op":"gate_scale_consistency"}` — scale coherence across an asset set: each mesh's world-space bounding diagonal against the scene median; over the factor either way warns. Read-only. |
| `gate_naming` | — | `{"op":"gate_naming"}` — naming-convention conformance: PascalCase letters, digits and underscores, starting with an uppercase letter, no spaces, for meshes, nodes, materials and textures alike. Read-only. |
| `gate_interpenetration` | `mesh` (optional) | `{"op":"gate_interpenetration"}` — detects mesh interpenetration in a scene: triangle-triangle intersection in world space with a bounding-box prefilter; coplanar overlaps are not counted, and a mesh pair over 200,000 triangle pairs is reported `not_checked` rather than silently passed. Each intersecting pair carries the least-penetration axis, overlap distance and push-out direction. Read-only. |
| `gate_fixable` | `mesh` (optional), `budgets` (optional object), `require_collision` (optional bool) | `{"op":"gate_fixable"}` — every finding carries the op that fixes it: the full gate suite, split into `fixable` (each finding with `fix_op` and `fix_params`) and `unfixable` (each finding with the measured reason — since v4.5 only a flat normal map, a sub-one material budget, textures no single `slot_clear` can drop, `non_finite`, and the informational codes). Read-only. |
| `geo_explain` | `mesh` (optional) | `{"op":"geo_explain"}` — describes a mesh in words: shape class from measured proportions (box-like, sphere-like, flat sheet, rounded or irregular solid), size, volume, bbox fill, dihedral range, and a list of what is odd about it. Read-only. |
| `geo_defect_survey` | `mesh` (optional) | `{"op":"geo_defect_survey"}` — full defect census by class, with locations: boundary edges, non-manifold edges, degenerate faces, duplicate vertices, non-finite vertices and flipped faces (first 20 locations each), plus a per-mesh watertight verdict. Read-only. |
| `geo_mesh_diff` | `a`, `b` (node/mesh names or node indices) | `{"op":"geo_mesh_diff","a":"Cube","b":"Ball"}` — semantic diff between two meshes: triangle/vertex/volume deltas, bounds, mean and max nearest-vertex distances both ways, Hausdorff distance, and a verdict (`identical`, `same shape, small differences`, or `different shapes`). Distance sampling caps above a 200,000 vertex product and reports the cap. Read-only. |
| `geo_canonicalize` | `a`, `b` or `mesh` (optional), `align_axes` (default true) | `{"op":"geo_canonicalize","a":"Cube","b":"Ball"}` — aligns meshes into a shared shape space: centred at the origin, longest edge scaled to 1.0, principal axes mapped to world X/Y/Z (Jacobi eigendecomposition, sign-fixed). LOD levels transform the same way; node transforms untouched. Mutating. |
| `geo_curvature_budget` | `mesh` (optional) | `{"op":"geo_curvature_budget"}` — reports where curvature is concentrated: per-vertex dihedral angle in flat/low/medium/sharp buckets, the top 10 vertices with positions, and the share of total curvature carried by the top 10% of vertices. Read-only. |
| `geo_poly_attribution` | `mesh` (optional), `crease_deg` (default 30) | `{"op":"geo_poly_attribution"}` — which feature of the model costs which triangles: faces split into regions joined by edges under the crease threshold, each region with triangle count, share, area, centroid and dominant-normal label. Read-only. |
| `geo_cost_per_pixel` | `mesh` (optional), `resolution` (default 64, 8-512) | `{"op":"geo_cost_per_pixel"}` — cost-per-visible-pixel analysis from a real software rasterizer (orthographic, six axis views, z-buffered): total/visible/invisible triangles, covered pixels, triangles per visible pixel and pixels per visible triangle. Read-only. |
| `geo_silhouette_decimate` | `mesh` (optional), `ratio` (default 0.5), `min_iou` (default 0.95), `min_ratio` (default 0.05), `resolution` (default 64) | `{"op":"geo_silhouette_decimate","ratio":0.5}` — decimates to preserve outline, not uniform area: decimates, measures silhouette IoU against the original over six views, and backs off to gentler ratios until the IoU meets the threshold. Reports the ratio used, the IoU, and whether the threshold was met. Refuses a non-closed mesh. Mutating. |
| `geo_lod_autorepair` | `mesh` (optional) | `{"op":"geo_lod_autorepair"}` — detects and fixes holes and flips in generated LODs: fills boundary loops and flips level faces wound against LOD0. A repaired level drops its corner attributes rather than writing placeholder UVs (`uvs_dropped`). Mutating. |
| `geo_symmetry_detect` | `mesh` (optional), `tolerance` (default 0.02) | `{"op":"geo_symmetry_detect"}` — detects an asset's real symmetry plane: six candidate planes (x/y/z through centroid and bbox centre) scored by mean mirrored-vertex distance; reports the best plane, its score, and whether it is within tolerance. Read-only. |
| `geo_symmetry_repair` | `mesh` (optional), `tolerance` (default 0.05) | `{"op":"geo_symmetry_repair"}` — enforces detected symmetry by averaging paired vertices across the best plane; vertices with no counterpart within tolerance are left alone and counted. Mutating. |
| `geo_anomaly` | `mesh` (optional), `spike_factor` (default 3.0) | `{"op":"geo_anomaly"}` — spikes (vertex far from its 1-ring centroid), pinches (unconnected 1-ring neighbours too close), self-intersections (segment-triangle tests, adjacent triangles skipped), flipped normals. Read-only. |
| `geo_health_score` | `mesh` (optional) | `{"op":"geo_health_score"}` — one asset health number 0..1 with itemised deductions (holes, non-manifold, degenerate, flipped, duplicates, non-finite, no UVs, no LODs, UV overlap) and a grade (`excellent`/`good`/`fair`/`poor`/`critical`). Read-only. |
| `geo_budget_allocate` | `total_tris` (integer), `apply` (default false), `floor_tris` (default 12), `resolution` (default 64) | `{"op":"geo_budget_allocate","total_tris":1000}` — spends a triangle budget where it is visible: floor per mesh, remainder by visibility share, one redistribution pass. Plan only unless `"apply": true`, which decimates over-budget closed meshes and skips the rest with the reason named. Mutating when applied. |
| `geo_detail_allocate` | `mesh` (optional), `texels` (default 1048576), `resolution` (default 64) | `{"op":"geo_detail_allocate"}` — spends texels where they are seen: each triangle weighted by area x (0.25 + 0.75 x visibility over six views), the texel budget distributed by that weight, top 20 allocations reported. Read-only. |
| `geo_engine_breakage` | `target` (default `unity`; only `unity` supported) | `{"op":"geo_engine_breakage"}` — predicts exactly what Unity will complain about from a fixed, documented rule table over measured values (65k vertex limit, no UVs, non-uniform/negative scale, texture over 8192, non-power-of-two texture, over 16 materials). Each prediction carries severity, the measured value, and a fixing op or `fixable: false`. No Unity install on this host. Read-only. |
| `geo_pack_feedback` | `mesh` (optional), `max_overlap` (default 0.05), `max_iterations` (default 5), `padding` (default 0.01) | `{"op":"geo_pack_feedback"}` — UV packing that iterates on measured overlap: repacks charts into a grid, re-measures with `uv_quality` each iteration, until overlap is under the threshold or iterations run out. Mutating. |
| `geo_rig_from_image` | `path` (PNG), `threshold` (default 48) | `{"op":"geo_rig_from_image","path":"ref.png"}` — proposes a rig and bone map from a single reference image: segments the silhouette by alpha or background colour, picks biped/quadruped from aspect, limb positions from row-width minima. Silhouette proportions only, not a pose estimate; JPEG refused (no JPEG decoder); an unsegmentable silhouette is refused. Read-only. |
| `geo_retopo_agent` | `mesh` (optional), `count` (default 1000), `max_volume_error_pct` (default 5.0), `max_aspect` (default 10.0), `max_attempts` (default 3) | `{"op":"geo_retopo_agent"}` — quad retopology driven by measured defect feedback: re-runs `retopo` at adjusted targets/planarity until volume error and aspect are within limits or attempts run out, keeping the best attempt by score. Like `retopo`, no UVs/skin/LODs survive. Mutating. |
| `geo_complexity_map` | `mesh` (optional), `grid` (default 8, 2-32) | `{"op":"geo_complexity_map"}` — emits an agent-readable complexity map: per-face complexity (half dihedral, half density) binned by centroid into a grid cubed voxel map over the mesh bounds, with non-empty cells, mean/max complexity, and the top 10 faces. Read-only. |
| `interop_intent_preserving` | `format` (required: glb, fbx, obj, step, iges, usd, usdz, abc, stl, ply), `path` (optional), `target` (optional) | `{"op":"interop_intent_preserving","format":"fbx"}` — convert and report what was lost, in intent terms: `preserved`, `lost` (each with reason and approximation where one exists), `approximated`. Writes the file with the real writer when `path` is given, dry run otherwise. Read-only. |
| `interop_lossy_predict` | `format` (required) | `{"op":"interop_lossy_predict","format":"glb"}` — predict loss before converting: the same capability table as `interop_intent_preserving`, without writing anything. Read-only. |
| `interop_auto_format` | `target` (required: unity, godot, unreal, blender) | `{"op":"interop_auto_format","target":"godot"}` — choose the right format for a target engine: base scores per target, minus 50 when the format cannot carry the scene's skinning or animation, minus 10 for textures/lights it cannot carry. Returns the ranked list and the recommendation. Read-only. |
| `interop_multi_target` | `targets` (optional array, default unity/godot/unreal) | `{"op":"interop_multi_target"}` — one asset, validated for Unity, Godot and Unreal in a single call: per-target errors/warnings/issues with fixing ops, plus totals and an overall pass. Read-only. |
| `interop_roundtrip_gate` | `formats` (optional array, default glb/fbx/obj/step/iges/usd/usdz/abc/stl/ply), `dir` (default `/tmp/kilnz-roundtrip`) | `{"op":"interop_roundtrip_gate"}` — round-trip verification as a standard gate: export each format, re-import into a scratch scene, compare mesh/triangle/vertex counts, volume and bounds. Passes on exact triangle counts and volume/bounds within 1%; formats that merge meshes (STL, PLY, IGES) are compared on triangles/volume/bounds only. Read-only. |
| `interop_extension_aware` | `path` (required .glb/.gltf) | `{"op":"interop_extension_aware","path":"model.glb"}` — Draco, meshopt, KTX2 detection and handling: every extension used, whether it is required, kiln's support verdict (`supported`/`partial`/`unsupported`/`unknown`), how many meshes it affects, and what to do about it. Draco, meshopt and KTX2 are honestly unsupported (no decoders in kiln); a required compression extension makes the file unreadable here and says so. Read-only. |
| `interop_unit_normalize` | `target` (optional node), `units` (default m: m, cm, mm, in), `up` (default y: y, z), `target_size` (default 0 = no rescale) | `{"op":"interop_unit_normalize","units":"cm","up":"z"}` — auto-normalize scale, units and axis: bakes `W^-1 * A * W` into local positions (W = node world matrix, A = unit scale + axis rotation + optional rescale to `target_size` longest edge), node transform untouched. A mesh shared by two nodes is refused with the reason. Mutating. |
| `interop_material_intent` | `format` (required) | `{"op":"interop_material_intent","format":"fbx"}` — preserve material intent across formats: per material, which slots map, which are approximated (roughness → Phong shininess, metallic → `Kilnz_Metallic` custom property on FBX), and which are dropped with the reason. Read-only. |
| `interop_rig_map_infer` | `source_root`, `target_root` (required bone nodes) | `{"op":"interop_rig_map_infer","source_root":"Hips","target_root":"Hips"}` — auto-infer a bone map between two rigs: normalised-name match (1.0), synonym group (0.9), same depth + bone length within 20% (0.7). Unmatched bones listed both ways, mean confidence reported. Read-only. |
| `interop_retarget_foot` | `clip`, `source_root`, `target_root` (required), `map` (optional object), `ground` (default 0.0) | `{"op":"interop_retarget_foot","clip":"Walk","source_root":"Hips","target_root":"Hips"}` — retarget animation preserving foot contacts: tracks remapped through the bone map, location keys scaled by bone-length ratio, vertical root correction at planted frames (foot within 0.02 of its lowest height). Creates `<clip>_retargeted`. Track-level, not a full IK solve. Mutating. |
| `interop_axis_convert` | `from_up` (default y), `to_up` (default y), `handedness` (default right) | `{"op":"interop_axis_convert","from_up":"y","to_up":"z"}` — Y-up / Z-up / handedness conversion, verified: volume preserved and an inverse round-trip restores positions within 1e-4, both reported. Mirroring flips face winding. Mutating. |
| `interop_bake_transforms` | `target` (optional node) | `{"op":"interop_bake_transforms"}` — bake transform hierarchies safely: world matrix into positions (normals by inverse-transpose), node reset to identity and detached. Skinned meshes, shared meshes and shearing transforms are refused with the reason named. Mutating. |
| `interop_fbx_write` | `path` (required), `format` (default binary: binary, ascii) | `{"op":"interop_fbx_write","path":"model.fbx"}` — cleanroom FBX 7.4 writer: geometry, normals, UVs, Phong materials with PBR custom properties, hierarchy and transforms. Deterministic (fixed ids, no timestamp). No skinning, animation, lights or embedded textures yet. Read-only. |
| `interop_fbx_read` | `path` (required) | `{"op":"interop_fbx_read","path":"model.fbx"}` — cleanroom FBX reader, binary or ASCII: materials, geometries (triangles fanned from PolygonVertexIndex), models with transforms and parent links. Appends to the scene. Mutating. |
| `interop_step` | `path` (required), `format` (default step: step, iges), `action` (default write: write, read) | `{"op":"interop_step","path":"model.step","format":"step","action":"write"}` — STEP AP214 and IGES read/write for CAD interop, faceted subset: triangles as planar faces, millimetres. A non-planar STEP face is skipped with the reason on read. Mutating when reading, read-only when writing. |
| `interop_usd` | `path` (required), `format` (default usd: usd, usdz), `action` (default write: write, read) | `{"op":"interop_usd","path":"model.usda","format":"usd","action":"write"}` — USD and USDZ read/write: USDA text (UsdGeom Mesh + UsdPreviewSurface) and USDZ as a stored-entry zip of that text. Binary .usd crates are refused. Mutating when reading, read-only when writing. |
| `interop_alembic` | `path` (required), `action` (default write: write, read) | `{"op":"interop_alembic","path":"model.abc","action":"write"}` — Alembic geometry-cache read/write: Ogawa .abc via the real Alembic 1.8.12 SDK (vendored); one OPolyMesh per mesh node under an OXform carrying the node's world matrix, per-vertex normals and facevarying (per-corner) UVs, static single sample. Skinning, animation, materials and lights are not carried. Mutating when reading, read-only when writing. |
| `interop_stl` | `path` (required), `format` (default stl: stl, stl_ascii), `action` (default write: write, read) | `{"op":"interop_stl","path":"model.stl","action":"write"}` — STL read/write: binary (default) or ASCII; one merged solid, world transforms baked, facet normals stored per triangle. The reader sniffs ASCII vs binary and rebuilds flat shading. No UVs, materials, rigs, animation, lights or hierarchy. Mutating when reading, read-only when writing. |
| `interop_ply` | `path` (required), `action` (default write: write, read) | `{"op":"interop_ply","path":"model.ply","action":"write"}` — PLY 1.0 read/write: ASCII write, ASCII + binary little-endian read; one merged vertex/face list, world transforms baked, quads preserved as 4-index faces, per-vertex normals and UVs where the scene has them, vertex colours from the mesh material albedo (read back as the mean colour). No skinning, animation, lights or hierarchy. Mutating when reading, read-only when writing. |
| `interop_compat_report` | `target` (required: unity, godot, unreal, blender) | `{"op":"interop_compat_report","target":"unity"}` — full compatibility report for a target engine, schema `kiln-compat-report/1`: verdict (pass/warn/fail), recommended format, issues with fixing ops, dropped material slots, mesh/triangle counts. Fixed rule tables over measured values; no target engine installed on this host. Read-only. |
| `rig_from_proportions` | `height` (default 1.7), `leg_length` (default 0.85), `arm_length` (default 0.65), `shoulder_width` (default 0.42), `hip_width` (default 0.30), `head_height` (default 0.24), `stance` (default plantigrade: plantigrade, digitigrade) | `{"op":"rig_from_proportions","height":1.8,"leg_length":0.9}` — build a biped from measured proportions: 19 bones plantigrade, 21 digitigrade; torso offsets sum to the torso so the head top lands on the requested height, reported as `measured_height`. A leg longer than the height is refused. Mutating. |
| `rig_family` | `family` (required: biped, quadruped, avian, insect, serpent, fish), `segments` (default 6, fish), `apose` (default false) | `{"op":"rig_family","family":"fish","segments":4}` — build a whole rig family: biped 19, quadruped 18, avian 24, insect 30, serpent 11 bones, plus the new fish rig (spine + vertebrae + tail fin + dorsal + pectoral fins, `span` reported). Unknown family refused. Mutating. |
| `rig_digitigrade` | `root` (default Hips), `stance` (required: digitigrade, plantigrade) | `{"op":"rig_digitigrade","stance":"digitigrade"}` — convert a rig between plantigrade and digitigrade: inserts/removes a metatarsal per leg, heel height measured before/after from live world positions (biped 0.13 → 0.225). Round-trips exactly. Mutating. |
| `rig_facial` | `root` (default Hips), `head_mesh` (optional mesh node) | `{"op":"rig_facial"}` — build an 11-bone face-and-ear rig: from measured head-mesh bounds when `head_mesh` is given, else from the Head bone's length. No Head bone is refused. Mutating. |
| `rig_control_rig` | `mode` (default auto: auto, fk, ik) | `{"op":"rig_control_rig","mode":"auto"}` — build a control rig over the deform rig: auto puts FK controls on the axial chain and IK controls on the limb tips (9 controls on the biped, 5 FK + 4 IK), `CTRL_` named, empty-type nodes. With no rig it builds 0 controls. Mutating. |
| `rig_map_infer` | `source_root`, `target_root` (required bone nodes) | `{"op":"rig_map_infer","source_root":"Hips","target_root":"Pelvis"}` — infer a bone map between two unrelated rigs: normalised name tokens + hierarchy depth + bone-length ratio (exact 1.0, threshold 0.45), each match with role and method, unmatched listed both ways, mean confidence reported. Read-only. |
| `rig_retarget` | `clip`, `source_root`, `target_root` (required), `out` (default `<clip>_retargeted`) | `{"op":"rig_retarget","clip":"Walk","source_root":"Hips","target_root":"Pelvis"}` — retarget a clip onto another rig: tracks remapped through the inferred map, location keys scaled by bone-length ratio, target root height corrected at planted frames. Creates `<clip>_retargeted`. Mutating. |
| `rig_foot_slide` | `clip` (required), `root` (default Hips), `threshold` (default 0.03), `slide_threshold` (default 0.005), `apply` (default false) | `{"op":"rig_foot_slide","clip":"Walk","apply":true}` — detect and remove foot sliding: slide measured from foot world positions between planted frames; without `apply` it reports only, with `apply` it shifts the root location keys (corrections accumulate, hold, and release when the foot lifts) and re-measures afterwards. Mutating only with `apply`. |
| `rig_ground_align` | `root` (default Hips), `ground_mesh` (optional mesh node), `ground_y` (default 0.0) | `{"op":"rig_ground_align","ground_y":0.2}` — plant a character on ground geometry: vertical offset plus tilt from the measured slope (both signs tried, smaller residual kept), residual before/after reported. Mutating. |
| `rig_pole_vector` | `tip` (required bone), `start`, `mid` (optional, inferred from the chain), `apply` (default false), `pole` (required with `apply`: [x, y, z]) | `{"op":"rig_pole_vector","tip":"Hand.L"}` — pole vector and twist for a limb chain: pole position, direction, distance and bend angle measured from live chain geometry; with `apply` it twists the mid joint about the start–tip axis toward the given pole and reports the residual angle. Mutating only with `apply`. |
| `rig_fk_ik_blend` | `tip` (required bone), `target` (required [x, y, z]), `blend` (default 0.5), `pole` (optional [x, y, z]) | `{"op":"rig_fk_ik_blend","tip":"Hand.L","target":[0.6,1.3,0.3],"blend":0.5}` — principled FK/IK blending: blends the FK and IK pose rotations (Euler lerp), reports FK/IK/blended tip positions and the IK residual; blend 0 is exactly the FK tip, blend 1 exactly the IK tip. An unreachable target returns a large residual, not a refusal. Mutating. |
| `rig_weight_norm` | `mesh` (optional; default the first skinned mesh), `threshold` (default 0.01), `iterations` (default 1) | `{"op":"rig_weight_norm"}` — normalise and clean skin weights automatically: diagnoses zero-weight vertices, sums off 1 and bad joints per class, then applies the minimal `weight_cleanup` mode (`all` / `normalise`); a clean mesh reports mode `none`, `changed` 0. No skinned mesh is refused. Mutating. |
| `rig_mocap_import` | `path` (required), `clip` (optional rename), `static_threshold` (default 0.5), `slide` (default true) | `{"op":"rig_mocap_import","path":"walk.bvh","clip":"mocap"}` — motion-capture import and cleanup: assimp import, static rotation tracks dropped, foot sliding removed; renames the imported clip with `clip`. A rename collision is refused before importing. Mutating. |
| `rig_motion_blend` | `a`, `b` (required clip names), `weight` (default 0.5), `preserve_contacts` (default true), `out` (default `<a>_x_<b>`) | `{"op":"rig_motion_blend","a":"walk","b":"walk2","weight":0.5}` — pose and motion blending with contact awareness: blends tracks present in both clips at their union keyframes, copies the rest, corrects the root height at planted frames when `preserve_contacts`. Mutating. |
| `rig_procedural_gait` | `root` (default Hips), `gait` (default walk: walk, run, idle), `frames` (default 24), `stride` (default 0.6), `name` (default the gait) | `{"op":"rig_procedural_gait","gait":"walk","frames":24}` — walk, run and idle cycles as real keyframes: swing from stride and leg length, hips bob, arms counter-swing; foot lift and loop closure measured (walk on the biped: 12 tracks, 60 keys, lift 0.060, closure 0.0). Unknown gait refused. Mutating. |
| `rig_motion_plan` | `goal` (required object: `type` reach/move_to/crouch/look_at, `bone`, `target`, `height`), `frames` (default 24), `name` (default plan) | `{"op":"rig_motion_plan","goal":{"type":"reach","bone":"Hand.L","target":[0.5,1.2,0.3]},"frames":12}` — plan a motion satisfying a stated goal via live IK/aim, keyed into a clip; the reached error is measured afterwards, not claimed. Unknown goal type refused. Mutating. |
| `rig_validate` | `root` (optional bone node; default the first rig root) | `{"op":"rig_validate"}` — validate a rig and report every problem: duplicates, orphans/cycles, zero-length bones, L/R asymmetry (warning), missing expected bones, weights/unbound (only with a skinned mesh), dangling controls; each problem carries bone, code, detail and severity. Read-only. |
| `rig_solve_report` | `target` (optional node) | `{"op":"rig_solve_report"}` — explain which solver produced a pose and why: re-runs constraints plus IK toward the controls on a pose snapshot, then restores the pose; reports per-constraint outcomes, IK residuals and per-bone provenance (`clip`/`constraint`/`manual`/`rest`). Read-only. |

| `beauty_critique` | `brief` (object: `reference` {view: PNG path}, `observations` {ratio: target}, `palette` [[r,g,b]...], `symmetry` x/z), `iteration`, `grid` (default 192), `sheet` (optional PNG), `store` (default true) | `{"op":"beauty_critique","brief":{"observations":{"y/x":0.5},"palette":[[0.8,0.2,0.1]]}}` — v4.5 slice 8 beauty loop, step 1: measure vs reference/brief. Silhouette IoU per reference view (orthographic coverage mask framed on scene bounds vs segmented reference PNG; alpha or corner-background segmentation, method reported), colour histogram distance (4x4x4 bins, unshaded surface colours vs reference pixels — some distance is lighting, stated), proportion ratios vs measured observations, palette distance, surface richness, sharp-edge fraction. Returns named defects with suggested ops and a `beauty_score` that is a documented weighted mean of the components actually measured (silhouette 0.35, colour 0.20, proportion 0.20, surface 0.15, form 0.10), renormalised over measured components. The record lands in provenance (`beauty_records`, ships in GLB extras) with score delta vs the previous critique. No vision model is involved. Mutating when storing. |
| `beauty_form` | `observations`, `axis` (x/y/z, default longest horizontal), `stations` (default 9) | `{"op":"beauty_form","observations":{"y/x":0.25,"z/x":0.14}}` — form language analysis: cross-section profile along the axis (triangle/plane crossings: extents, width/depth over axis length, section aspect per station — the axolotl tall-oval check), silhouette width profiles (coverage, taper), axis ratios + ratio report vs observations, mirror IoU x/z (deliberate asymmetry is measurable, unintended asymmetry is a defect), detail density (triangles/area, mean edge over diagonal), sharp-edge census (dihedral > 60 degrees = bevel readiness). Read-only. |
| `beauty_wear` | `target`, `size` (default 256), `seed`, `edge_wear`/`grime`/`scratches` (0..1), `wear_colour`, `grime_colour`, `wear_metallic`, `normal_strength`, `assign` (default true) | `{"op":"beauty_wear","target":"Crate","seed":7}` — procedural wear driven by geometry, baked through the mesh UVs (refused by name without UVs): convex-edge curvature lightens toward the wear colour and polishes, concave/cavity + low areas darken toward grime, roughen and occlude, seeded anisotropic scratches streak and groove. Writes base-colour, metallic-roughness, normal and occlusion maps into the scene store and assigns them; reports map statistics before/after and edge-vs-face luminance/roughness contrast. Seeded, deterministic. Mutating. |
| `beauty_finish_texture` | `texture` (scene name) or `path` (PNG) or `neural_prompt`+`neural_out`, `size`, `snap_pow2`, `seamless` (default true), `palette`+`palette_strength`, `denoise` (0..1), `target`+`slot` (assign), `out` | `{"op":"beauty_finish_texture","texture":"T_Raw","palette":[[0.8,0.2,0.1]]}` — neural-as-clay finishing: resize, wrap-aware edge-aware denoise, per-pixel palette harmonisation, half-offset cross-blend seamless tiling, with seam-error/noise/palette-distance measured before and after. With `neural_prompt` the input is generated first by `gen_neural_generate` and its named refusal (backend/weights absent) propagates — no procedural fallback dressed as neural. Works on any input texture, so it is testable without weights. Mutating. |
| `beauty_present` | `path` (required .png), `mode` (contact_sheet/turntable), `rig` (studio/three_point/flat), `frames`, `cell`, `samples` | `{"op":"beauty_present","path":"sheet.png","mode":"turntable"}` — presentation: turntable or 4-view contact sheet under a fixed lighting rig (key/fill/rim suns, studio adds procedural sky), camera framed on scene bounds. Rig and camera are temporary scene state, restored exactly; deterministic — same scene reproduces the same PNG. Writes a file + provenance record. |
| `beauty_compare` | `a_path`+`b_path` (PNGs), `reference` (optional PNG), `a_record`+`b_record` (critique indices), `sheet` (optional PNG) | `{"op":"beauty_compare","a_record":0,"b_record":1}` — side-by-side verdict: silhouette IoU and colour histogram distance between two images, each vs the reference when given (winner = higher reference IoU, tie-break lower colour distance), or two critique records by beauty_score. Without a reference/brief there is no honest winner and the op says so. Optional side-by-side sheet PNG. |
| `ref_subject_add` | `name`, `kind`, `note` | `{"op":"ref_subject_add","name":"axolotl","kind":"creature"}` — v5 slice 2 reference library: create a reference subject. Duplicate names refused. Mutating. |
| `ref_view_add` | `subject`, `view` (front/back/left/right/top/bottom/three_quarter/texture/detail/other), `stage`, `path`, `source`, `licence`, `measurer`, `date` | `{"op":"ref_view_add","subject":"axolotl","view":"front","stage":1,"path":"refs/front.png","licence":"CC0"}` — store a reference view: path + SHA-256 + measured PNG/JPEG dimensions + provenance. Image bytes are not embedded in scene JSON (undo/save stay bounded); the hash detects changed files. One entry per (view, stage); re-adding replaces, named in result. Mutating. |
| `ref_measure_add` | `subject`, `name`, `kind` (ratio/angle/length/colour/count/note), `value`, `unit`, `stage`, `source`, `licence`, `measurer`, `date`, `note` | `{"op":"ref_measure_add","subject":"axolotl","name":"y/x","kind":"ratio","value":0.62}` — structured measurement, the manual path that works with or without OCR. Same name replaces. Mutating. |
| `ref_palette_set` | `subject`, `colours` [[r,g,b]...] channels in [0,1], provenance fields | `{"op":"ref_palette_set","subject":"axolotl","colours":[[0.9,0.7,0.7]]}` — store the subject palette. Mutating. |
| `ref_query` | `subject`, `what` (view/measurement/palette/subject), `view`, `stage`, `name` | `{"op":"ref_query","subject":"axolotl","what":"view","view":"front"}` — one bounded answer on demand, evidence out of active context. View answers carry live `file_status` (ok/missing/changed). Read-only. |
| `ref_list` | — | `{"op":"ref_list"}` — library index: subjects with view/measurement names and counts, no payloads. Read-only. |
| `ref_brief` | `subject` | `{"op":"ref_brief","subject":"axolotl"}` — assemble the shared brief shape from stored evidence: `observations` (ratio measurements), `lengths`, `palette`, `references` {view: path}. Consumed by `beauty_critique` and the lens cross-section/reference-ghost. Read-only. |
| `ref_verify` | `subject` (optional) | `{"op":"ref_verify"}` — re-hash every stored view file; counts and per-view status ok/missing/changed. Read-only. |
| `ref_remove` | `subject`, `view` or `name` (optional) | `{"op":"ref_remove","subject":"axolotl"}` — remove a subject, or one view/measurement. Mutating. |
| `ref_ocr_status` | — | `{"op":"ref_ocr_status"}` — OCR backend truth: tesseract path/version when installed, `backend:"none"` plus the manual path when not. Read-only. |
| `ref_ocr_ingest` | `subject`, `path`, `stage`, `store` (default true), `licence`, `date` | `{"op":"ref_ocr_ingest","subject":"crate","path":"blueprint.png"}` — extract dimension labels (labelled `NAME = 450 mm`, bare dimensions, angles, ratios) via tesseract (CPU subprocess, --psm 6) into structured measurements with `source:"ocr:<version>"`; raw recognised text returned for audit. No backend = named refusal, nothing faked. Mutating when storing. |
| `view_orbit` | `d_azimuth`, `d_elevation` (degrees) | `{"op":"view_orbit","d_azimuth":30,"d_elevation":10}` — v5 slice 1 live viewport camera: orbit the agent's persistent camera (target/azimuth/elevation/distance/fov/active lens/saved views in provenance, serialized with the scene, survives sculpt ops and save/load). Mutating. |
| `view_pan` | `dx`, `dy` | `{"op":"view_pan","dx":10,"dy":0}` — pan the camera target in view space. Mutating. |
| `view_zoom` | `factor` or `distance`, `fov_deg` | `{"op":"view_zoom","factor":0.5}` — dolly in/out or set distance/fov. Mutating. |
| `view_spin` | `degrees` | `{"op":"view_spin","degrees":45}` — spin around the target. Mutating. |
| `view_preset` | `preset` (front/side/back/top/three_quarter) | `{"op":"view_preset","preset":"front"}` — jump to a named view; unknown preset refused by name. Mutating. |
| `view_save` | `name` (required) | `{"op":"view_save","name":"hero"}` — save current camera+lens state under a name. Mutating. |
| `view_recall` | `name` (required) | `{"op":"view_recall","name":"hero"}` — restore a saved view exactly; unknown name refused. Mutating. |
| `view_focus` | `target` (mesh node) | `{"op":"view_focus","target":"Body"}` — frame a part: target = part centre, distance from part diagonal. Mutating. |
| `view_turntable` | `t` (0..1) or `frames` | `{"op":"view_turntable","t":0.25,"frames":36}` — scrub turntable position; returns frame index. Mutating. |
| `view_state` | — | `{"op":"view_state"}` — current viewport state + lens record count. Read-only. |
| `lens_contour` | `path` (optional PNG), `bands`, `flow_break_deg`, camera overrides, `store` | `{"op":"lens_contour","path":"contour.png"}` — silhouette + iso-depth contour bands; flow-break pixels (adjacent normal jump above threshold, red) measured. Image + measurements from render buffers, deterministic, image_hash in result. |
| `lens_depth` | `path`, camera overrides, `store` | `{"op":"lens_depth"}` — per-pixel depth heightmap with min/max/mean + 8-bin histogram. |
| `lens_linework` | `path`, `sharp_deg`, `store` | `{"op":"lens_linework"}` — face/node edge pixels, sharp-edge pixels (red), part-boundary pixels (blue) from id buffers. |
| `lens_normal` | `path`, `discontinuity_deg`, `store` | `{"op":"lens_normal"}` — world-normal image + discontinuity pixel count. |
| `lens_uv` | `path`, `store` | `{"op":"lens_uv"}` — UV checker + stretch heat (|dUV|/|dWorld|); meshes without UVs named in missing_data (magenta), never silently blank. |
| `lens_material` | `channel` (albedo/roughness/occlusion/emissive/metallic), `path`, `store` | `{"op":"lens_material","channel":"roughness"}` — flat unshaded channel per pixel from material-id buffer; missing channel texture named per material. |
| `lens_section` | `axis` (x/y/z), `at`, `observations`, `path`, `store` | `{"op":"lens_section","axis":"y","at":0}` — exact triangle-plane cross-section: segments, perimeter, section extents, optional width/height ratio vs observations. Empty section named in missing_data. |
| `lens_ghost` | `reference` (PNG, required), `segment_threshold`, `path`, `store` | `{"op":"lens_ghost","reference":"front.png"}` — silhouette diff vs reference (green both, orange model only, blue reference only) + IoU. No reference = named refusal. |
| `lens_curvature` | `path`, `hot_deg`, `store` | `{"op":"lens_curvature"}` — screen-space curvature heat from normal buffer; mean/max deg-per-pixel + hot pixel count. Resolution-bound, stated. |
| `lens_thickness` | `path`, `thin_below`, `store` | `{"op":"lens_thickness"}` — view-axis solidity (back-depth minus front-depth); thin pixels red. Oblique walls read thicker, named limit. |
| `pixel_measure` | `width`, `height`, `x`+`y` (optional sample), camera overrides | `{"op":"pixel_measure"}` — pixel-code measurement: exact covered/depth/visible-face/uv counts and per-node pixel ownership over the buffers. Read-only. |
| `pixel_pick` | `x`, `y`, `width`, `height`, camera overrides | `{"op":"pixel_pick","x":128,"y":128}` — trace one pixel to the node/mesh/face/material/world/normal/uv that placed it; background pixel reported as no-hit. Read-only. |
| `refine_seam_report` | `radius`, `flow_break_deg` | `{"op":"refine_seam_report"}` — part-boundary seam census: nearest cross-part vertex pairs, seam visibility = mean normal angle across pairs (0 = invisible). Read-only. |
| `refine_seam_blend` | `iterations`, `strength`, `radius`, `protect` | `{"op":"refine_seam_blend","iterations":15}` — fair across part boundaries so multi-piece sculpts read as one form; seam visibility before/after. Refuses when parts do not touch. |
| `refine_contour_smooth` | `target`, `iterations`, `strength`, `flow_break_deg` | `{"op":"refine_contour_smooth"}` — tangent-plane Laplacian smoothing: contour flow-break edges measured before/after, silhouette extents and volume near-preserved. |
| `refine_proportions` | `target`, `observations` (axis ratios), `step` | `{"op":"refine_proportions","target":"Body","observations":{"y/x":0.8}}` — bounded scale correction toward observation ratios; mean ratio error before/after. |
| `refine_symmetry` | `axis`, `plane`, `mode` (measure/correct), `strength`, `protect`, `tolerance` | `{"op":"refine_symmetry","axis":"z"}` — mirror-deviation measurement + bounded correction; protected parts excluded. |
| `refine_fair` | `target`, `iterations`, `lambda`, `mu`, `preserve_volume` | `{"op":"refine_fair","iterations":8}` — Taubin fairing; curvature mean/variance and volume before/after, volume preserved by rescale unless disabled. |
| `refine_silhouette` | `reference` (PNG), `view_axis`, `resolution`, `step` | `{"op":"refine_silhouette","reference":"ref.png"}` — push/pull vertices toward reference silhouette; IoU before/after under a fixed mapping. Named refusal without reference. |
| `refine_pass` | `rounds`, `symmetry_axis`, `target`, `observations`, `reference`, `protect` | `{"op":"refine_pass","rounds":2,"symmetry_axis":"z"}` — orchestrated bounded loop: seam blend, contour smooth, fair, symmetry, proportions, silhouette; composite metrics before/after, step refusals recorded. |


**UV flow + texture-space intelligence (v5 slice 5, agent-native)**

28 own-design ops (612 → 640). Motivation is the Dec 12, 2026 zebra
rerun: box-UV stripes broke at part boundaries and leg stripes ran
vertical instead of wrapping. An agent cannot see a stripe break,
so these ops return it as numbers — per seam, worst-first, with
bounded repairs that report before/after. Seam pairing is
nearest-vertex within `radius` (default 5% of scene diagonal,
buried vertices excluded, same convention as `refine_seam_report`);
UVs are base-mesh corner attributes; texture sampling decodes PNG
only and refuses JPEG by name; a mesh shared by two nodes refuses
mutation. `protect` names parts an op must not write.

| op | arguments | example |
|---|---|---|
| `uv_flow_report` | `radius`, `repeats`, `axis`, `phase_tolerance`, `include_buried` | `{"op":"uv_flow_report","repeats":8}` — cross-part seam census: repeat-wrapped UV offset, grad(u) direction break and stripe phase delta per part pair, worst first, fix ops named. Read-only. |
| `uv_flow_seams` | `radius`, `repeats`, `limit` | `{"op":"uv_flow_seams","limit":5}` — worst seam pairs ranked by UV offset, with world positions and both UVs. Read-only. |
| `uv_density_report` | `target`, `texture_size`, `outlier_ratio` | `{"op":"uv_density_report","texture_size":1024}` — texel density px/world-unit per part (area-weighted), median, spread ratio, outliers named. Read-only. |
| `uv_direction_report` | `target` | `{"op":"uv_direction_report"}` — grad(u)/grad(v) axis alignment and coherence per part; stripe phase varies along grad of the phase axis. Read-only. |
| `uv_seam_visibility` | `texture` or `pattern` {repeats,axis,colors}, `slot`, `threshold`, `radius` | `{"op":"uv_seam_visibility"}` — seam contrast sampled from the actual base-colour texture (renderer bilinear repeat-wrap), worst part pairs first. No texture and no pattern = named refusal. Read-only. |
| `pattern_flow_check` | `repeats`, `axis` (u/v), `tolerance`, `radius` | `{"op":"pattern_flow_check","repeats":8}` — stripe phase continuity across seams: circular phase delta in cycles, breaks counted, verdict continuous/broken. Read-only. |
| `texture_probe` | `texture` or `pattern`, `uvs` [[u,v]...] or `points` [[x,y,z]...] + `target` | `{"op":"texture_probe","uvs":[[0.01,0.5]]}` — sample the texture at UVs or at surface points (closest triangle, barycentric UV): the colour the render will show, without rendering. Read-only. |
| `texture_surface_report` | `texture` or `pattern`, `target`, `dark_below` | `{"op":"texture_surface_report"}` — per-part sampled mean colour, luminance mean/std and dark area fraction, area-weighted over triangle centroids. Read-only. |
| `uv_atlas_report` | `grid` | `{"op":"uv_atlas_report"}` — cross-part UV bounds, atlas coverage and overlap fractions (UV triangles rasterised over [0,1]^2). Read-only. |
| `uv_worst_triangles` | `target`, `limit` | `{"op":"uv_worst_triangles","limit":5}` — worst UV-distortion triangles named by part/face/centroid: anisotropy, log area stretch, flipped, degenerate. Read-only. |
| `uv_mirror_check` | `axis`, `plane`, `tolerance` | `{"op":"uv_mirror_check","axis":"z"}` — UV-field symmetry: mirrored-vertex UV delta and the u'=1-u convention delta. Read-only. |
| `uv_island_report` | `target` | `{"op":"uv_island_report"}` — UV island census per part (triangles joined where shared-edge UVs agree), seam edges counted. Read-only. |
| `uv_texel_footprint` | `target`, `texture_size` | `{"op":"uv_texel_footprint"}` — directional texel world size along grad(u)/grad(v) per part; u/v mismatch is directional blur as a number. Read-only. |
| `uv_seam_gate` | `repeats`, `axis`, `max_mean_offset`, `max_mean_phase`, `max_density_spread`, `texture_size`, `radius` | `{"op":"uv_seam_gate","repeats":8}` — pass/fail vs named thresholds; each finding names its repair op. Read-only. |
| `uv_unify_field` | `axis` (plane normal), `scale` or `repeats`, `target`, `protect` | `{"op":"uv_unify_field","axis":"z","repeats":1}` (repeats = UV span across the field extent) — one world-space planar UV field over all parts (authors UVs where none exist): seam continuity by construction, layout replaced. Mutating. |
| `uv_stitch_field` | `anchor`, `radius`, `repeats` | `{"op":"uv_stitch_field"}` — per-part UV offsets least-squares over seam pairs, anchor fixed, disconnected parts named; layout inside parts untouched. Mutating. |
| `uv_continuity_solve` | `anchor`, `radius`, `rounds`, `regularization` | `{"op":"uv_continuity_solve"}` — per-part affine UV correction regularised toward identity, determinant-guarded, iterated over seams. Mutating. |
| `uv_phase_align` | `repeats`, `axis`, `anchor`, `radius` | `{"op":"uv_phase_align","repeats":8}` — per-part phase shifts aligning stripe phase across seams; only the phase axis moves. Mutating. |
| `uv_direction_align` | `target`, `axis`, `phase_axis`, `strength`, `protect` | `{"op":"uv_direction_align","target":"Leg0","axis":"y"}` — rotate part UVs so mean grad(phase_axis) aligns with the world axis (stripes wrap instead of running along); alignment before/after. Mutating. |
| `uv_wrap_axis` | `target`, `axis` or `direction`, `origin`, `repeats_u`, `repeats_v` or `scale_v`, `seam_angle_deg`, `protect` | `{"op":"uv_wrap_axis","target":"Leg0","axis":"y","repeats_v":4}` — cylindrical wrap: u azimuth, v along axis; constant-v bands wrap the part; wrap-seam triangles counted. Mutating. |
| `uv_sphere_field` | `axis`, `centre`, `repeats_u`, `target`, `protect` | `{"op":"uv_sphere_field","axis":"y"}` — spherical UV field over all parts; pole and azimuth-seam triangles counted, not hidden. Mutating. |
| `uv_density_equalize` | `texture_size`, `target_density`, `max_factor`, `protect` | `{"op":"uv_density_equalize"}` — scale part UVs about their centroids to a common texel density (median by default), clamped parts named; spread before/after. Mutating. |
| `uv_density_set` | `target`, `target_density` (required), `texture_size`, `max_factor` | `{"op":"uv_density_set","target":"Body","target_density":512}` — scale UVs to an absolute px/unit density. Mutating. |
| `uv_relax_field` | `iterations`, `strength`, `seam_weight`, `radius`, `protect` | `{"op":"uv_relax_field","iterations":30}` — Laplacian UV relaxation within parts and across seam pairs, wrap-aware; internal seam vertices merged and counted; protected parts are anchors. Mutating. |
| `uv_seam_hide` | `target` (required), `texture` or `pattern`, `steps`, `radius` | `{"op":"uv_seam_hide","target":"Head","steps":16}` — grid-search target UV offsets minimising mean seam contrast under the actual texture. Mutating. |
| `uv_atlas_pack` | `padding` | `{"op":"uv_atlas_pack","padding":0.01}` — shelf-pack per-part UV bounds into [0,1]^2 at one uniform scale (relative density preserved); bounds overlap before/after. Mutating. |
| `pattern_texture_create` | `name`, `kind` (stripes/dots/grid), `size`, `repeats`, `duty`, `softness`, `axis`, `colors`, `target` or `material`, `slot` | `{"op":"pattern_texture_create","name":"T_Stripes","kind":"stripes","repeats":8,"target":"Body"}` — procedural pattern PNG in the scene store, optionally assigned; measured dark fraction; no-UV warnings named. Mutating. |
| `uv_repair_pass` | `repeats`, `axis`, `radius`, `texture_size`, `equalize_density`, `iterations`, `strength`, `protect` | `{"op":"uv_repair_pass","repeats":8}` — stitch, phase align, density equalize, relax; composite before/after on the same seam sample, step refusals recorded. Mutating. |

**Material transmission (v5 slice 6, agent-native)**

28 own-design ops (640 → 668). Jesse's order Dec 13, 2026, after the
glasswing river dragon rendered with opaque aqua wings: real
transmission instead of opacity faking it. Material fields follow
glTF `KHR_materials_transmission` / `_volume` / `_ior` / `_specular`
field-for-field and export/import round-trip (texture forms named
in dropped_attributes, factors carried). The path tracer refracts
(Snell + exact Fresnel + Beer-Lambert volume attenuation + TIR;
single-medium model, transmissive occluders still cast full
shadows — no caustics, named limits). The software preview blends a
screen-space transmission pass over the opaque snapshot (single
layer; the path tracer is the physical reference). Measurement ops
use exact Fresnel/Snell/Beer-Lambert over raycast geometry;
`target` names a node, `material` names a material.

| op | arguments | example |
|---|---|---|
| `transmission_report` | — | `{"op":"transmission_report"}` — per-material census: fields, users, normal-incidence transmitted fraction. Read-only. |
| `transmission_probe` | `target`, `direction`, `origin` | `{"op":"transmission_probe","target":"Wing","direction":[0,0,-1]}` — one ray through the part: entry/exit, geometric thickness, Fresnel losses, transmitted fraction/colour, background part reached. Read-only. |
| `translucency_score` | `target`, `samples` | `{"op":"translucency_score","target":"Wing"}` — mean transmitted fraction over Fibonacci-sphere directions (opaque = 0), mean path/colour, verdict. Read-only. |
| `see_through_check` | `target`, `direction`, `grid` | `{"op":"see_through_check","target":"Wing"}` — ray grid through the part: background visibility measured, background parts named. Read-only. |
| `attenuation_report` | `target` or `material`, `path` | `{"op":"attenuation_report","target":"Wing"}` — per-channel transmittance at measured/declared thickness, half-distances. Read-only. |
| `attenuation_curve` | `target` or `material`, `max_distance`, `steps` | `{"op":"attenuation_curve","target":"Wing"}` — transmittance vs distance table. Read-only. |
| `thickness_measure` | `target`, `samples` | `{"op":"thickness_measure","target":"Wing"}` — raycast thickness mean/min/max/p95; sheets reported as sheets. Read-only. |
| `fresnel_report` | `target` or `material` | `{"op":"fresnel_report","target":"Wing"}` — reflectance vs angle, F0, critical angle. Read-only. |
| `refraction_report` | `target` or `material`, `thickness` | `{"op":"refraction_report","target":"Wing"}` — bend angle + slab lateral shift vs incidence. Read-only. |
| `ior_sweep` | `ior_min`, `ior_max`, `steps` | `{"op":"ior_sweep"}` — F0/critical angle/bend across an IOR range. Read-only. |
| `membrane_report` | `target`, `thin_threshold` | `{"op":"membrane_report"}` — thin parts: sheet status, translucency, double-sided, issues named. Read-only. |
| `light_through_report` | `target`, `sun_direction`, `ground_y` | `{"op":"light_through_report","target":"Wing"}` — sun through the part onto the ground: transmitted fraction, focus ratio. Read-only. |
| `transmission_render_check` | `width`, `height` | `{"op":"transmission_render_check"}` — preview pixels with transmission vs forced opaque: changed fraction, mean/max delta. Read-only. |
| `transmission_compare` | `a`, `b` | `{"op":"transmission_compare","a":"Glass","b":"Wing"}` — field diff + normal-incidence fraction delta. Read-only. |
| `transmission_audit` | — | `{"op":"transmission_audit"}` — setup mistakes (metallic+transmission, opacity double-count, attenuation without thickness, sheet not double-sided) with repair op each. Read-only. |
| `transmission_gate` | `target`, `min_score`, `require_clean_audit` | `{"op":"transmission_gate","target":"Wing","min_score":0.4}` — pass/fail vs thresholds. Read-only. |
| `transmission_set` | `target` or `material`, `transmission`, `thickness`, `attenuation_color`, `attenuation_distance`, `ior`, `specular_factor`, `specular_color` | `{"op":"transmission_set","target":"Wing","transmission":0.9,"ior":1.38}` — validated fields, before/after. Mutating. |
| `transmission_preset` | `target` or `material`, `kind`, `tint` | `{"op":"transmission_preset","target":"Wing","kind":"wing_membrane"}` — glass/water/ice/diamond/resin/amber/wing_membrane/frosted_glass real values. Mutating. |
| `transmission_clear` | `target` or `material` | `{"op":"transmission_clear","target":"Wing"}` — back to opaque defaults, before shown. Mutating. |
| `transmission_copy` | `from`, `target` or `material` | `{"op":"transmission_copy","from":"Glass","target":"Wing"}` — copy setup material to material. Mutating. |
| `transmission_blend` | `a`, `b`, `t`, `target` or `material` | `{"op":"transmission_blend","a":"Glass","b":"Amber","t":0.5,"target":"Wing"}` — interpolate two setups. Mutating. |
| `transmission_tune` | `target`, `goal_score` | `{"op":"transmission_tune","target":"Wing","goal_score":0.5}` — solve factor for a measured goal score; unreachable goals named with max score. Mutating. |
| `thickness_bake` | `target`, `samples` | `{"op":"thickness_bake","target":"Wing"}` — material thickness := measured mean (sheets keep declared membrane depth). Mutating. |
| `attenuation_fit` | `target` or `material`, `desired_color`, `at_depth` | `{"op":"attenuation_fit","target":"Wing","desired_color":[0.8,0.95,0.9],"at_depth":0.1}` — solve attenuation for a desired colour at depth, residual reported. Mutating. |
| `transmission_repair` | — | `{"op":"transmission_repair"}` — fix audit findings, each fix named, remaining findings listed. Mutating. |
| `membrane_make` | `target`, `tint` | `{"op":"membrane_make","target":"Wing"}` — wing-membrane setup + double-sided + measured thickness; score before/after. Mutating. |
| `glass_make` | `target`, `tint`, `attenuation_distance` | `{"op":"glass_make","target":"Pane","tint":[0.8,0.95,0.9]}` — glass setup + tint + measured thickness; score before/after. Mutating. |
| `transmission_pass` | `target`, `goal_score` | `{"op":"transmission_pass","target":"Wing","goal_score":0.5}` — audit + repair + seed preset by geometry if opaque + tune; score before/after. Mutating. |
| `optics_trace_report` | `target?`, `origin?`, `direction?`, `max_bounces?` | `{"op":"optics_trace_report","origin":[0,0,5],"direction":[0,0,-1]}` — v8 slice 3: one declared ray through ALL scene transmissive interfaces (medium stack for nested/overlapping bodies, Snell + exact unpolarized Fresnel + Beer-Lambert per measured segment, TIR reflects and continues, opaque stop/escape named); segments, interfaces, deviation, lateral shift, transmitted fraction/colour. max_bounces integer 1..64 (default 16) refused outside; zero direction refused. Read-only. |
| `optics_deviation_report` | `target`, `angles?`, `axis?`, `distance?`, `max_bounces?` | `{"op":"optics_deviation_report","target":"Slab","angles":[0,30,45,60]}` — v8 slice 3: incidence sweep aimed at target centre; per-angle measured deviation/lateral shift/transmitted fraction/TIR plus analytic parallel-slab comparison where it applies and max measured-vs-analytic error. Angles in [0,90), 1..32 of them, refused outside. Read-only. |
| `optics_focus_report` | `target`, `direction?`, `count?`, `aperture_fraction?`, `max_bounces?` | `{"op":"optics_focus_report","target":"Ball","count":9}` — v8 slice 3: deterministic parallel grid bundle across target bounds; least-squares focal point of escaped exit rays (parallel exit named, none invented), focal-plane spread vs entry spread, concentration ratio, entered/missed/TIR/opaque/trapped counts. Count integer 2..33 per side, aperture_fraction (0,1], refused outside. Read-only. |

**Surface detail fields (v5 slice 7, agent-native)**

28 own-design ops (668 → 696). Lessons: the elephant (wrinkle lives
in texture but must follow contour) and the giraffe (spot world-scale
must hold across a long neck). A detail field is a procedural pattern
(wrinkle/scales/feather/spots/fur/stripes) bound to named parts with a
declared feature size in world units. `binding: "uv"` makes pattern
frequency per UV unit, so effective world size is
`scale_world / uv_density` and varies per part until equalized — the
giraffe failure as a number. `binding: "contour"` projects world
coordinates along the field axis frame, so features are world-sized
and direction follows the surface. Alignment is the area-weighted
mean |dot(field_dir, contour_dir)|. Fields serialize in scene JSON;
bakes write real PNG textures into material slots.

| op | arguments | example |
|---|---|---|
| `detail_field_list` | — | `{"op":"detail_field_list"}` — per-field census with parameters and targets. Read-only. |
| `detail_field_inspect` | `field` | `{"op":"detail_field_inspect"}` — field + per-target measurements + scale/alignment/coverage stats. Read-only. |
| `detail_density_report` | `field` | `{"op":"detail_density_report"}` — per-part uv_density, effective world feature size, features per world unit, estimated feature count. Read-only. |
| `detail_flow_report` | `field` | `{"op":"detail_flow_report"}` — area-weighted alignment of detail direction vs contour direction per part, misalignment degrees. Read-only. |
| `pattern_scale_check` | `field`, `max_cv` | `{"op":"pattern_scale_check"}` — pattern world-scale mean/min/max/coefficient of variation across parts with pass verdict (giraffe test). Read-only. |
| `detail_coverage_report` | `field` | `{"op":"detail_coverage_report"}` — sampled vs analytic pattern coverage per part, wear-adjusted effective coverage. Read-only. |
| `detail_probe` | `field`, `target`, `u`, `v`, `uv_space` | `{"op":"detail_probe"}` — pattern value/height/relief at one sample, effective scale and wear. Read-only. |
| `surface_relief_measure` | `field` | `{"op":"surface_relief_measure"}` — height range, relief range in world units, mean slope and normal tilt. Read-only. |
| `detail_wear_report` | `field` | `{"op":"detail_wear_report"}` — per-part wear, sharp-edge fraction, effective amplitude. Read-only. |
| `detail_seam_report` | `field` | `{"op":"detail_seam_report"}` — cross-part closest-sample pattern jump at joins. Read-only. |
| `detail_kind_report` | `kind` | `{"op":"detail_kind_report"}` — pattern kinds with analytic vs measured coverage. Read-only. |
| `detail_compare` | `a`, `b` | `{"op":"detail_compare"}` — two fields diffed with measured stats. Read-only. |
| `detail_audit` | `field` | `{"op":"detail_audit"}` — setup mistakes (no targets, invisible amplitude, uv binding without UVs, scale variance, contour misalignment, wear invisibility) with repair op each. Read-only. |
| `detail_gate` | `field`, `max_cv`, `min_alignment`, `min_coverage` | `{"op":"detail_gate"}` — pass/fail vs named thresholds. Read-only. |
| `detail_field_create` | `name`, `kind`, `binding`, `direction`, `scale_world`, `amplitude`, `contrast`, `relief_depth`, `wear_blend`, `phase`, `seed`, `axis`, `targets` | `{"op":"detail_field_create"}` — create a detail field bound to parts; measured stats returned. Mutating. |
| `detail_field_remove` | `field` | `{"op":"detail_field_remove"}` — remove a field. Mutating. |
| `detail_field_set` | `field`, field parameters | `{"op":"detail_field_set"}` — validated parameter update, before/after. Mutating. |
| `detail_target_set` | `field`, `targets`, `replace` | `{"op":"detail_target_set"}` — bind parts to a field (validated before writing). Mutating. |
| `detail_scale_set` | `field`, `scale_world` or `target_scale_world` | `{"op":"detail_scale_set"}` — set declared feature size, or solve it for a measured mean. Mutating. |
| `detail_scale_equalize` | `field`, `target_scale_world` | `{"op":"detail_scale_equalize"}` — solve per-part scale factors so world feature size is uniform across parts (giraffe fix); before/after stats. Mutating. |
| `detail_flow_align` | `field`, `contour_binding`, `axis` | `{"op":"detail_flow_align"}` — direction follows contour, optionally contour binding (elephant fix); alignment before/after. Mutating. |
| `detail_wear_blend` | `field`, `wear_blend`, `strength` | `{"op":"detail_wear_blend"}` — measure per-part wear from sharp-edge fraction and set fade blend. Mutating. |
| `surface_relief_bake` | `field`, `target`, `size`, `relief_depth` | `{"op":"surface_relief_bake"}` — bake relief normal map PNG into target material normal slot. Mutating. |
| `detail_texture_bake` | `field`, `target`, `size` | `{"op":"detail_texture_bake"}` — bake pattern PNG into target material base-colour slot, wear-faded. Mutating. |
| `detail_preset_apply` | `name`, `preset`, `targets` | `{"op":"detail_preset_apply"}` — elephant_wrinkle/giraffe_spots/fish_scales/feather_coat/fur_coat/zebra_stripes real parameters. Mutating. |
| `detail_copy` | `from`, `to` | `{"op":"detail_copy"}` — copy a field. Mutating. |
| `detail_blend` | `a`, `b`, `t`, `to` | `{"op":"detail_blend"}` — interpolate two same-kind fields. Mutating. |
| `detail_repair_pass` | `field`, `target_scale_world`, `contour_binding`, `wear` | `{"op":"detail_repair_pass"}` — flow align + scale equalize + measured wear + visibility fixes; actions named, before/after stats, findings after. Mutating. |

**Intent & planning (v5 slice 8, agent-native)**

28 own-design ops (696 → 724). The agent declares what the model
should be — parts, proportions, materials, style, quality — as
versioned data in scene JSON; Kilnz plans the build with an expected
measurement per step and named gaps, then grades the result against
the declaration constraint by constraint. Distinct from Family A
intent_compile (brief text → plan): this is the structured
declaration an agent that already knows its target writes directly.
Style fingerprint is a named measured vector for cast consistency.

| op | arguments | example |
|---|---|---|
| `intent_declare` | `name, subject, parts, proportions, materials, style, quality, replace` | `{"op":"intent_declare"}` — declare structured intent (parts with shape/size/material, proportion ratios, material targets, style palette/finish, quality targets), versioned, stored in scene JSON; unknown keys and invalid values refused by name; gaps returned. Mutating. |
| `intent_inspect` | `intent` | `{"op":"intent_inspect"}` — full declaration with section detail. Read-only. |
| `intent_list` | `—` | `{"op":"intent_list"}` — census of declared intents with versions. Read-only. |
| `intent_remove` | `intent` | `{"op":"intent_remove"}` — remove a declaration. Mutating. |
| `intent_history` | `intent` | `{"op":"intent_history"}` — version history: what changed per version. Read-only. |
| `intent_validate` | `intent` | `{"op":"intent_validate"}` — buildable verdict, completeness score, named gaps (part without shape/size/material, undeclared references, empty targets, missing style/quality). Read-only. |
| `intent_amend` | `intent, parts, proportions, materials, style, quality, subject` | `{"op":"intent_amend"}` — replace named sections, version bumps, plan invalidated. Mutating. |
| `plan_build` | `intent` | `{"op":"plan_build"}` — ordered op plan from the declaration: create/verify parts, set materials, correct proportions, match style, gate; each step carries executable op dict, expected measurement, dependencies, covered constraints; gaps named. Mutating (stores plan). |
| `plan_inspect` | `intent` | `{"op":"plan_inspect"}` — stored plan. Read-only. |
| `plan_next` | `intent, completed` | `{"op":"plan_next"}` — steps whose dependencies are completed, blocked count, done verdict. Read-only. |
| `plan_coverage` | `intent` | `{"op":"plan_coverage"}` — fraction of declared constraints covered by plan steps, uncovered named. Read-only. |
| `intent_check` | `intent` | `{"op":"intent_check"}` — grade model vs declaration per constraint (part presence/size, proportion ratio, material name/albedo/finish, style palette/finish, quality) with measured/target/deviation and score. Read-only. |
| `intent_diff` | `intent` | `{"op":"intent_diff"}` — failing constraints only, worst deviation first. Read-only. |
| `intent_gate` | `intent, min_score` | `{"op":"intent_gate"}` — pass when check score >= min_score (default 1). Read-only. |
| `intent_score` | `intent` | `{"op":"intent_score"}` — score with per-kind breakdown and mean deviation. Read-only. |
| `proportion_target_set` | `intent, name, part, axis, reference, reference_axis, ratio, tolerance` | `{"op":"proportion_target_set"}` — upsert a declared proportion ratio, version bumps. Mutating. |
| `proportion_report` | `intent, proportion` | `{"op":"proportion_report"}` — measured ratios vs targets with deviations. Read-only. |
| `proportion_correct` | `intent, proportion` | `{"op":"proportion_correct"}` — scale part axis to hit declared ratio; before/after measured ratios (rotated parts: AABB response approximate, after_ratio is measured truth). Mutating. |
| `style_fingerprint` | `parts` | `{"op":"style_fingerprint"}` — named style vector from live scene: palette centroid/spread, roughness/metallic/transmission/opacity means, aspect ratios, part count, tri density, detail fields. Read-only. |
| `style_compare` | `a, b, intent, max_distance` | `{"op":"style_compare"}` — Euclidean distance + similarity + per-component diffs between fingerprints (scene vs b, or scene vs captured intent fingerprint); match verdict. Read-only. |
| `style_match` | `intent, strength` | `{"op":"style_match"}` — move every part material toward declared palette/finish, shared materials cloned first; fingerprint before/after, distance to captured fingerprint when present. Mutating. |
| `style_capture` | `intent, parts` | `{"op":"style_capture"}` — measure scene fingerprint into the intent style (palette/finish mirrored into constraints), version bumps. Mutating. |
| `intent_material_report` | `intent` | `{"op":"intent_material_report"}` — per material target: measured material fields and albedo distance. Read-only. |
| `intent_part_report` | `intent` | `{"op":"intent_part_report"}` — per declared part: presence, dims, center, triangles, area; undeclared parts named. Read-only. |
| `intent_quality_report` | `intent` | `{"op":"intent_quality_report"}` — measured triangles/parts/materials/detail fields/area vs quality targets with checks. Read-only. |
| `intent_repair_pass` | `intent` | `{"op":"intent_repair_pass"}` — create missing shaped parts, apply material targets (own-material clone), correct proportions; score before/after, actions and refusals named. Mutating. |
| `intent_preset_apply` | `preset, name, replace` | `{"op":"intent_preset_apply"}` — creature/vehicle/prop declaration templates with parts, proportions, materials, style, quality. Mutating. |
| `intent_audit` | `intent` | `{"op":"intent_audit"}` — validation + check + plan coverage + style distance in one report. Read-only. |

**Provenance depth + collaboration merge (v5 slice 9, agent-native)**

28 own-design ops (724 → 752). The query and collaboration layer
over the Family C provenance record: bounded journal queries
(who/when/why, capped and paged for agent context), named
snapshots/branches in provenance state (scene JSON with
provenance/protocol stripped), semantic scene/history diff with
measured per-field deltas, three-way merge per part per field
(geometry/uv/transform/material/node) with named measured
conflicts — unresolved merges are held pending, never applied
silently — replay proof, and the one-call audit. Distinct from
proto_fork (Family D), which merges by replaying ops by name:
this merge compares resulting state semantically.

| op | arguments | example |
|---|---|---|
| `provenance_query` | `actor, op_kind, target, mutated_only, ok_only, limit, offset` | `{"op":"provenance_query"}` — bounded journal query by actor/op/target; capped at 100, paged, total counted. Read-only. |
| `provenance_timeline` | `bucket` | `{"op":"provenance_timeline"}` — journal in buckets: entries, mutating, failed, actors, top op per bucket. Read-only. |
| `part_history` | `part, limit` | `{"op":"part_history"}` — every journal entry mentioning a part, first/last mutating, actors, annotations. Read-only. |
| `actor_report` | `actor` | `{"op":"actor_report"}` — per-actor entries/mutating/failed, parts touched, top ops. Read-only. |
| `provenance_why` | `part, journal_index` | `{"op":"provenance_why"}` — who created/last changed a part (or one entry) plus recorded annotations. Read-only. |
| `provenance_chain` | `expected` | `{"op":"provenance_chain"}` — hash chain head over journal entries; verify against a recorded head. Read-only. |
| `provenance_annotate` | `part, journal_index, actor, reason` | `{"op":"provenance_annotate"}` — record actor+reason against a part or journal entry. Mutating. |
| `history_diff` | `from, to, from_index, to_index, limit` | `{"op":"history_diff"}` — journal range between two snapshots (or indices): actors, ops by kind, parts touched, semantic scene diff. Read-only. |
| `scene_diff` | `from, to` | `{"op":"scene_diff"}` — semantic diff between snapshots/live: parts added/removed, per-field changes with measured deltas. Read-only. |
| `snapshot_create` | `name, actor, reason, parent, overwrite` | `{"op":"snapshot_create"}` — store named scene snapshot in provenance state with hash. Mutating. |
| `snapshot_list` | `branches_only` | `{"op":"snapshot_list"}` — snapshot/branch census with actor, reason, hash, journal length. Read-only. |
| `snapshot_inspect` | `name` | `{"op":"snapshot_inspect"}` — snapshot detail: part list, hash verified. Read-only. |
| `snapshot_restore` | `name` | `{"op":"snapshot_restore"}` — load a snapshot into the live scene, provenance/protocol preserved; diff reported. Mutating. |
| `snapshot_remove` | `name` | `{"op":"snapshot_remove"}` — delete a snapshot. Mutating. |
| `snapshot_rename` | `name, to` | `{"op":"snapshot_rename"}` — rename a snapshot/branch. Mutating. |
| `snapshot_compare` | `a, b` | `{"op":"snapshot_compare"}` — semantic diff between two snapshots (scene_diff alias form). Read-only. |
| `branch_scene` | `name, actor, reason, parent, overwrite` | `{"op":"branch_scene"}` — create a named branch from the live scene. Mutating. |
| `branch_list` | `—` | `{"op":"branch_list"}` — branches with current checkout. Read-only. |
| `branch_checkout` | `name` | `{"op":"branch_checkout"}` — load a branch and mark it current. Mutating. |
| `branch_delete` | `name` | `{"op":"branch_delete"}` — delete a branch (refused while checked out). Mutating. |
| `merge_preview` | `base, left, right, resolutions` | `{"op":"merge_preview"}` — three-way merge report without applying: auto-merged fields, named measured conflicts. Read-only. |
| `merge_scenes` | `base, left, right, resolutions, actor, reason` | `{"op":"merge_scenes"}` — apply a clean/resolved three-way merge; unresolved conflicts hold the merge pending, scene unchanged. Mutating. |
| `merge_resolve` | `resolutions, actor, reason` | `{"op":"merge_resolve"}` — finish a pending merge with per-conflict left/right/blend resolutions. Mutating. |
| `merge_abort` | `—` | `{"op":"merge_abort"}` — drop a pending merge. Mutating. |
| `merge_history` | `limit` | `{"op":"merge_history"}` — completed merges + pending merge state. Read-only. |
| `replay_verify` | `—` | `{"op":"replay_verify"}` — replay the journal into a fresh document; exact hash proof or named drift. Read-only. |
| `audit_model` | `replay` | `{"op":"audit_model"}` — one-call audit: provenance, intent conformance, quality counts, branch/merge state, replay verdict, scored checks. Read-only. |
| `audit_record` | `actor, reason, replay` | `{"op":"audit_record"}` — audit_model stored into provenance state. Mutating. |


**Verification round 2 + deformation quality (v5 slice 10, agent-native)**

28 own-design ops (752 → 780). Deep verification past the
slice-3 triads (per-bone influence, curve continuity, material
energy, mesh mass/inertia) and deformation quality as measured
instruments: posed-vs-rest volume/area/stretch, candy-wrapper
twist collapse per cross-section, pose stress test, skin weight
audit/repair/smooth/prune/transfer/mirror, and correctives whose
gain is searched against measured volume. Linear-blend skinning
collapses the w=0.5 blend zone under a 180-degree twist and no
pre-skin shape delta can fix those vertices, so deform_correct
sharpens the weight curve (snap limit included) and adds
radial/axial shape delta, reporting the trade in numbers.

| op | arguments | example |
|---|---|---|
| `verify_rig_deep` | `—` | `{"op":"verify_rig_deep"}` — per-bone influence census: influenced/dominant verts, total/mean/max weight, entropy, bone length vs child distance, orphan bones named. Read-only. |
| `verify_anim_deep` | `clip` | `{"op":"verify_anim_deep"}` — curve continuity per track: max velocity jump at keys, Hermite overshoot past key values, loop seam delta. Read-only. |
| `verify_material_deep` | `—` | `{"op":"verify_material_deep"}` — energy conservation per material: diffuse+specular+transmitted budget worst channel, opacity+transmission and metallic+SSS findings. Read-only. |
| `verify_physics_deep` | `target, density, mass` | `{"op":"verify_physics_deep"}` — mass/inertia from tetrahedral mesh integration: volume, centre of mass, inertia diagonal, radius of gyration, implied-density plausibility. Read-only. |
| `skin_weight_audit` | `target` | `{"op":"skin_weight_audit"}` — bad sums, orphan/zero-weight verts, negative/over-one weights, duplicate slots, bad joint refs, weight-gradient worst edges. Read-only. |
| `weight_gradient_report` | `target, limit` | `{"op":"weight_gradient_report"}` — per-edge weight gradient mean/max, sharp edges over 0.5, worst edges named. Read-only. |
| `deform_quality_report` | `target` | `{"op":"deform_quality_report"}` — posed-vs-rest volume/area ratios and edge-stretch stats. Read-only. |
| `deform_volume_report` | `—` | `{"op":"deform_volume_report"}` — rest/posed volume and loss per mesh node plus totals. Read-only. |
| `deform_stretch_map` | `target, limit` | `{"op":"deform_stretch_map"}` — worst stretched/compressed edges and face area-ratio extremes. Read-only. |
| `deform_twist_report` | `target, bone, axis, angle` | `{"op":"deform_twist_report"}` — simulate a bone twist: volume loss plus cross-section area ratio per bin along the bone axis; candy_wrapper flag under 0.5. Read-only. |
| `deform_joint_report` | `target` | `{"op":"deform_joint_report"}` — per-joint influenced verts, total weight, weighted displacement under current pose. Read-only. |
| `pose_stress_test` | `target, bone, angles` | `{"op":"pose_stress_test"}` — every joint through extreme rotations (default ±90/±180 on xyz): worst volume loss and edge stretch per joint, worst joint named. Read-only. |
| `deform_compare` | `target, bone, axis, angle` | `{"op":"deform_compare"}` — current deformation vs simulated bone rotation, volume ratio delta. Read-only. |
| `corrective_list` | `target` | `{"op":"corrective_list"}` — shape keys with corrective flag, value, max/mean delta. Read-only. |
| `deform_gate` | `target, max_volume_loss, max_edge_stretch` | `{"op":"deform_gate"}` — pass/fail gate over volume loss, edge stretch, skin weight sanity; failures named with measured vs limit. Read-only. |
| `deform_audit` | `target` | `{"op":"deform_audit"}` — scored deformation checks: volume, stretch, area, weight normalisation, gradient smoothness. Read-only. |
| `skin_weight_repair` | `target` | `{"op":"skin_weight_repair"}` — fix bad sums/negatives/duplicates/bad joints; orphans bound to nearest joint; before/after audit. Mutating. |
| `skin_weight_smooth` | `target, iterations, strength` | `{"op":"skin_weight_smooth"}` — Laplacian weight smoothing over mesh edges; gradient mean/max and sharp edges before/after. Mutating. |
| `skin_weight_prune` | `target, threshold, max_influences` | `{"op":"skin_weight_prune"}` — drop small/excess influences, renormalise, never orphan. Mutating. |
| `skin_weight_transfer` | `target, source` | `{"op":"skin_weight_transfer"}` — nearest-vertex weight transfer from a skinned source, joints mapped by bone identity; nearest-distance stats. Mutating. |
| `weight_mirror` | `target` | `{"op":"weight_mirror"}` — mirror weights across x by .L/.R joint-name suffix, nearest mirrored vertex. Mutating. |
| `deform_correct` | `target, bone, axis, angle, name` | `{"op":"deform_correct"}` — corrective for a bone twist/bend: weight-curve sharpening (snap limit included) plus radial/axial shape delta, gain searched against measured posed volume; pose+shape applied, loss before/after. Mutating. |
| `deform_volume_restore` | `target, name` | `{"op":"deform_volume_restore"}` — uniform-expansion corrective shape, gain searched so posed volume returns to rest. Mutating. |
| `deform_relax` | `target, iterations, strength` | `{"op":"deform_relax"}` — Taubin relax of base positions; volume/area before/after. Mutating. |
| `corrective_apply` | `target, name, value, bone, axis, angle` | `{"op":"corrective_apply"}` — set corrective shape value, optionally set bone pose component with it (idempotent). Mutating. |
| `corrective_remove` | `target, name` | `{"op":"corrective_remove"}` — delete a corrective shape key by name. Mutating. |
| `pose_stress_repair` | `target, angles` | `{"op":"pose_stress_repair"}` — stress test, sharpen worst joint's weight curve (exponent searched against the stress test), re-test; loss before/after. Mutating. |
| `deform_repair_pass` | `target, iterations, strength` | `{"op":"deform_repair_pass"}` — weight repair + smooth + prune + corrective for the worst stress joint (stored at rest, corrective_apply reactivates); audit score before/after. Mutating. |

**Manufacture / CAM (v5 slice 11, agent-native)**

28 own-design ops (780 → 808). The printer-facing layer over the
v4.0 manufacture check: named printer profiles (fdm_0.4, fdm_0.6,
fdm_0.25, resin; `unit_mm` converts scene units, default 100)
drive per-part printability evidence, orientation search over the
24 axis rotations with a stated score, support planning and real
generated support geometry, layer slicing measured as data,
tolerance fit between mating parts with interpenetration depth,
material/time estimates with the model stated in the result, and
repairs (wall thicken, tolerance repair, split, scale-to-fit,
nest, drain hole through the exact boolean, composite pass) that
report before/after numbers and name every refusal.

| op | arguments | example |
|---|---|---|
| `printability_report` | `target, targets, profile, unit_mm, min_wall_mm, max_overhang_fraction, allow_voids` | `{"op":"printability_report"}` — per-part printability evidence: manifold, wall min/median, overhang, voids, self-intersections, bed fit, named defects. Read-only. |
| `printability_gate` | `target, targets, profile, max_overhang_fraction, allow_voids` | `{"op":"printability_gate"}` — pass/fail gate over printability with profile thresholds (default max overhang 0.3). Read-only. |
| `overhang_report` | `target, profile, overhang_angle_deg` | `{"op":"overhang_report"}` — overhang area/fraction, base area, worst overhang faces with angle and height. Read-only. |
| `wall_thickness_report` | `target, profile, min_wall_mm` | `{"op":"wall_thickness_report"}` — wall distribution percentiles, thin fraction, thinnest locations; sampled inward rays. Read-only. |
| `void_report` | `target, profile` | `{"op":"void_report"}` — enclosed void shells/volume and drain-hole recommendation. Read-only. |
| `min_feature_report` | `target, profile, nozzle_mm` | `{"op":"min_feature_report"}` — min edge/face/wall/dimension vs nozzle, edges below nozzle, findings named. Read-only. |
| `bed_fit_report` | `target, profile, bed_mm` | `{"op":"bed_fit_report"}` — size vs bed with margins, scale-to-fit factor, footprint, height. Read-only. |
| `print_orient_search` | `target, profile, top` | `{"op":"print_orient_search"}` — 24 axis rotations scored by stated formula (support volume, overhang, height, base); ranked options. Read-only. |
| `support_plan` | `target, profile, spacing_mm, bed_y` | `{"op":"support_plan"}` — support grid columns under overhang cells: volume, contact area, max height, removal risk. Read-only. |
| `slice_layer_report` | `target, profile, layer_mm` | `{"op":"slice_layer_report"}` — layer count, first/max/mean cross-section area, total perimeter, max islands, empty layers. Read-only. |
| `slice_preview` | `target, profile, max_layers` | `{"op":"slice_preview"}` — bounded per-layer area/perimeter/islands as data. Read-only. |
| `bridge_report` | `target, profile, max_bridge_mm` | `{"op":"bridge_report"}` — down-facing horizontal levels above base with span vs max bridge. Read-only. |
| `tolerance_fit` | `a, b, target_clearance_mm, profile` | `{"op":"tolerance_fit"}` — mating-part sampled clearance with interpenetration depth; interference/too_tight/good/loose. Read-only. |
| `material_estimate` | `target, profile, infill, include_supports` | `{"op":"material_estimate"}` — shell+infill+support volumes, grams, cost, filament length; model stated. Read-only. |
| `print_time_estimate` | `target, profile, infill` | `{"op":"print_time_estimate"}` — extrusion path / resin exposure time estimate with stated model. Read-only. |
| `print_compare` | `profiles, target` | `{"op":"print_compare"}` — compare printer profiles on grams/cost/time/wall/bed with stated score and recommendation. Read-only. |
| `cam_audit` | `target, profile` | `{"op":"cam_audit"}` — scored checks: watertight, wall, overhang, voids, self-intersection, bed fit, base adhesion. Read-only. |
| `print_orient_apply` | `target, rank, bed_y, profile` | `{"op":"print_orient_apply"}` — apply ranked orientation from print_orient_search, sit on bed; overhang/height/base before/after. Mutating. |
| `print_lay_flat` | `target, bed_y, profile` | `{"op":"print_lay_flat"}` — rotate largest planar face down onto the bed; before/after numbers. Mutating. |
| `support_generate` | `target, spacing_mm, gap_mm, name` | `{"op":"support_generate"}` — build real box-column support geometry in a named Support_<part> node. Mutating. |
| `support_remove` | `target` | `{"op":"support_remove"}` — remove generated support nodes (all, or one part's). Mutating. |
| `wall_thicken` | `target, to_mm, profile` | `{"op":"wall_thicken"}` — normal-offset thickening iterated against measured min wall; before/after. Mutating. |
| `tolerance_repair` | `a, b, adjust, target_clearance_mm` | `{"op":"tolerance_repair"}` — scale adjustable part and re-measure clearance until it lands on target. Mutating. |
| `print_split` | `target, axis, fraction, at, name_a, name_b` | `{"op":"print_split"}` — clip part into two capped halves along a plane; volume preservation reported. Mutating. |
| `print_scale_to_fit` | `target, margin_mm, force, profile` | `{"op":"print_scale_to_fit"}` — uniform scale to fit bed with margin, sit on bed. Mutating. |
| `part_nest` | `targets, gap_mm, bed_y, profile` | `{"op":"part_nest"}` — shelf-pack parts on the bed, all-or-nothing; bed utilization reported. Mutating. |
| `void_drain_hole` | `target, radius_mm, axis, point` | `{"op":"void_drain_hole"}` — drill a drain hole through the exact solid boolean; void shells before/after. Mutating. |
| `cam_repair_pass` | `target, a, b, drill_drains, profile` | `{"op":"cam_repair_pass"}` — scale-to-fit, thicken, orient, supports, optional drains and tolerance repair; defects before/after, refusals named. Mutating. |

**Interop verification + scene/lighting intelligence (v5 slice 12, agent-native)**

28 own-design ops (808 → 836). Prove it survives the other engine
before you ship it: interop_roundtrip exports the live scene,
re-imports through the real importer and diffs semantically
(geometry, materials incl. transmission, rig, animation, lights,
cameras, detail fields) with every loss named per field — a field
the format cannot carry is a named loss with a reason, anything
else changed beyond tolerance is an unnamed loss and the bar is
zero. Engine profiles (godot/blender/unreal) grade constraints
before export. Composition, focal hierarchy, sight lines, scale
consistency, lighting coverage/contrast/shadow and camera framing
are measured with stated models; rigs, framing repair, arrange and
the composite repair pass report before/after numbers.

| op | arguments | example |
|---|---|---|
| `interop_roundtrip` | `format, tolerance` | `{"op":"interop_roundtrip"}` — export live scene (glb/fbx/obj), re-import via real importer, semantic diff; every loss named per field, unnamed loss is the failure bar. Read-only. |
| `interop_loss_report` | `tolerance` | `{"op":"interop_loss_report"}` — roundtrip all three formats, compare named/unnamed losses, recommend a format. Read-only. |
| `engine_profile_list` | `` | `{"op":"engine_profile_list"}` — godot/blender/unreal constraint profiles with stated limits. Read-only. |
| `engine_profile_check` | `profile` | `{"op":"engine_profile_check"}` — grade scene against an engine profile before export: bones, textures, tris, influences, transmission/detail warnings, name rules. Read-only. |
| `scene_composition_report` | `camera, aspect` | `{"op":"scene_composition_report"}` — visual-weight balance, focal part, thirds score, frame coverage from camera projection. Read-only. |
| `focal_hierarchy_report` | `camera, aspect` | `{"op":"focal_hierarchy_report"}` — parts ranked by projected weight with shares; hierarchy_clear at focal share >= 0.35. Read-only. |
| `sight_line_report` | `camera` | `{"op":"sight_line_report"}` — camera-to-part-center occlusion rays; blocked parts named. Read-only. |
| `scale_consistency_report` | `` | `{"op":"scale_consistency_report"}` — part diagonal vs median, coefficient of variation, scale outliers named. Read-only. |
| `lighting_coverage_report` | `samples, lit_threshold` | `{"op":"lighting_coverage_report"}` — area-weighted lit coverage and irradiance percentiles; model stated. Read-only. |
| `lighting_contrast_report` | `samples` | `{"op":"lighting_contrast_report"}` — irradiance contrast (p90-p10)/(p90+p10) with flat/healthy/harsh verdict. Read-only. |
| `lighting_shadow_report` | `samples` | `{"op":"lighting_shadow_report"}` — lit samples occluded from their strongest light, sampled shadow fraction. Read-only. |
| `lighting_score` | `samples` | `{"op":"lighting_score"}` — composite lighting score 0..1 with stated formula. Read-only. |
| `camera_framing_check` | `camera, target, aspect, min_subject_fraction, max_subject_fraction, min_headroom, max_headroom, require_thirds` | `{"op":"camera_framing_check"}` — thirds/headroom/subject-size/clipping violations named. Read-only. |
| `shot_list_check` | `shots, aspect` | `{"op":"shot_list_check"}` — framing check across a shot list of {camera, subject}; per-shot verdicts. Read-only. |
| `framing_suggest` | `camera, target, target_subject_fraction, aspect` | `{"op":"framing_suggest"}` — solved camera eye/rotation so subject fills target frame fraction. Read-only. |
| `scene_audit` | `profile, tolerance, min_lighting_score, min_balance` | `{"op":"scene_audit"}` — profile + roundtrip + lighting + composition checks with score. Read-only. |
| `scene_gate` | `profile, min_score` | `{"op":"scene_gate"}` — scene_audit gated on min_score with pass/fail verdict. Read-only. |
| `lighting_three_point` | `target, prefix, distance, key_intensity` | `{"op":"lighting_three_point"}` — create key/fill/rim point rig around subject; lighting score before/after. Mutating. |
| `lighting_design_pass` | `target, target_score` | `{"op":"lighting_design_pass"}` — create rig if unlit/undercovered, scale intensities toward mean irradiance; before/after. Mutating. |
| `lighting_balance` | `target, key_irradiance` | `{"op":"lighting_balance"}` — rank lights by contribution at subject, scale to 1:0.35:0.8 ratios. Mutating. |
| `lighting_rig_remove` | `prefix` | `{"op":"lighting_rig_remove"}` — remove rig lights by name prefix. Mutating. |
| `camera_frame_subject` | `camera, target, target_subject_fraction` | `{"op":"camera_frame_subject"}` — move camera to framing_suggest solution; framing before/after. Mutating. |
| `shot_list_apply` | `shots, aspect` | `{"op":"shot_list_apply"}` — create framed cameras from shot list (azimuth/elevation/subject). Mutating. |
| `composition_arrange` | `camera, aspect` | `{"op":"composition_arrange"}` — translate non-focal unparented parts in camera plane to center visual weight; before/after. Mutating. |
| `focal_emphasize` | `target, scale_factor` | `{"op":"focal_emphasize"}` — scale focal part up; composition before/after. Mutating. |
| `interop_prepare` | `profile` | `{"op":"interop_prepare"}` — fix duplicate/empty node names and out-of-range material values; profile score before/after. Mutating. |
| `interop_bake_detail` | `size` | `{"op":"interop_bake_detail"}` — bake every detail field to base_color textures so formats without a field carrier keep the pattern. Mutating. |
| `scene_repair_pass` | `profile, bake_detail` | `{"op":"scene_repair_pass"}` — prepare + bake detail + lighting design + camera framing; audit after, refusals named. Mutating. |

**Neural depth (v5 slice 13, agent-native)**

28 own-design ops (836 → 864). Generation under agent control:
structured briefs (palette, pattern, detail scale, contrast,
saturation, tileability) compile deterministically to prompts and
are measured against produced images — conformance is a weighted
score with named component failures. neural_texture_direct and
neural_variation_set generate through the real v4.5 CPU backend
(LCM_Dreamshaper_v7, hash-verified weights) and propagate its named
refusals unchanged; no fake generation, ever. The backend is
text-to-image only: style transfer is statistical colour transfer
labelled as such (or neural regeneration, named), inpainting is
classical harmonic diffusion labelled as such, and neural-mode
inpaint refuses by name. Provenance records carry model/revision/
seed/prompt/brief/conformance/output SHA-256; neural_gate refuses
failing assets by name and quarantines them. Measurement, ranking
and gate logic run on any PNG, so the judgement layer is testable
without weights.

| op | arguments | example |
|---|---|---|
| `neural_brief_inspect` | `brief | brief_def` | `{"op":"neural_brief_inspect"}` — inspect a stored/inline brief + compiled prompt. Read-only. |
| `neural_brief_list` | `` | `{"op":"neural_brief_list"}` — list stored brief names. Read-only. |
| `neural_prompt_compile` | `brief | brief_def` | `{"op":"neural_prompt_compile"}` — deterministic brief -> prompt/negative/seed/size. Read-only. |
| `neural_seed_plan` | `seed, count` | `{"op":"neural_seed_plan"}` — derive N reproducible seeds (splitmix64). Read-only. |
| `neural_conformance_report` | `brief, image` | `{"op":"neural_conformance_report"}` — score PNG vs brief: palette/pattern/detail/tile/contrast/saturation, failures named. Read-only. |
| `neural_palette_report` | `image, k` | `{"op":"neural_palette_report"}` — deterministic k-means palette with coverage. Read-only. |
| `neural_pattern_report` | `image` | `{"op":"neural_pattern_report"}` — dominant period by autocorrelation + seam error/tileable. Read-only. |
| `neural_detail_scale_report` | `image` | `{"op":"neural_detail_scale_report"}` — gradient-octave detail scale px + contrast/saturation. Read-only. |
| `neural_defect_report` | `image` | `{"op":"neural_defect_report"}` — seam/blur/clip/noise/anisotropy defects named + score. Read-only. |
| `neural_style_score` | `image, style, reference` | `{"op":"neural_style_score"}` — style distance score; content preservation vs reference. Read-only. |
| `neural_variation_rank` | `brief, candidates` | `{"op":"neural_variation_rank"}` — score+rank candidate images vs brief. Read-only. |
| `neural_variation_compare` | `candidates` | `{"op":"neural_variation_compare"}` — pairwise diversity distances, near-duplicate flag. Read-only. |
| `generation_provenance` | `artifact` | `{"op":"generation_provenance"}` — provenance record lookup + live file SHA-256 match. Read-only. |
| `neural_repro_check` | `artifact` | `{"op":"neural_repro_check"}` — record completeness + hash match reproducibility verdict. Read-only. |
| `neural_gate` | `image, brief, min_conformance, max_defect, require_provenance` | `{"op":"neural_gate"}` — gate verdict with named checks; failing asset refused by name. Read-only. |
| `neural_audit` | `` | `{"op":"neural_audit"}` — provenance/briefs/sets/gates/quarantine audit summary. Read-only. |
| `neural_brief_create` | `name, subject, style, pattern, palette, detail_scale_px, contrast, saturation, tileable, seed, size` | `{"op":"neural_brief_create"}` — store structured generation brief. Mutating. |
| `neural_brief_remove` | `brief` | `{"op":"neural_brief_remove"}` — remove stored brief. Mutating. |
| `neural_texture_direct` | `brief, out, seed, min_conformance, require_pass, quarantine_on_fail` | `{"op":"neural_texture_direct"}` — generate via real CPU backend from brief, measure conformance, annotate provenance; backend refusals propagate. Mutating. |
| `neural_style_transfer_measured` | `image, style, out, mode, strength, brief` | `{"op":"neural_style_transfer_measured"}` — statistical colour transfer labelled, or neural regeneration; content preservation scored. Mutating. |
| `neural_variation_set` | `brief, out_dir, count, name` | `{"op":"neural_variation_set"}` — generate N seeds via backend, score, rank, store set. Mutating. |
| `neural_variation_select` | `set | brief+candidates, path` | `{"op":"neural_variation_select"}` — select winner, record selection in provenance. Mutating. |
| `neural_inpaint_repair` | `image, mask|rect, out, mode, iterations` | `{"op":"neural_inpaint_repair"}` — classical harmonic inpaint labelled; neural mode refuses (no inpaint model). Mutating. |
| `neural_texture_grade` | `brief, image, out, strength` | `{"op":"neural_texture_grade"}` — grade image toward brief palette/contrast; conformance before/after. Mutating. |
| `neural_seam_repair` | `image, out, blend_px` | `{"op":"neural_seam_repair"}` — wrap crossfade seam repair; seam error before/after. Mutating. |
| `neural_provenance_record` | `artifact, checkpoint, revision, prompt, seed, ...` | `{"op":"neural_provenance_record"}` — record provenance with hash computed from file. Mutating. |
| `neural_gate_record` | `image, brief, thresholds, quarantine_on_fail` | `{"op":"neural_gate_record"}` — run gate, store verdict, quarantine on fail. Mutating. |
| `neural_repair_pass` | `brief, image, out` | `{"op":"neural_repair_pass"}` — seam repair + grade + gate; conformance/defect before/after. Mutating. |

**Hair, fur & grooming intelligence (v5 slice 14, agent-native)**

28 own-design ops (864 → 892). A groom field binds hair direction,
length and density to named parts (slice 7 detail-field machinery
grown up): presets short_coat/long_coat/mane/crest/feather_fringe/
undercoat, declared inspectable parameters, blendable. Coverage is
area-weighted expected strand presence at face centroids (density x
per-target factor x state multiplier, clump-modulated deterministic
noise, zeroed inside a bald mask); flow alignment is area-weighted
|dot(hair_dir, contour_dir)| with per-target offset, clump jitter
and wind bend applied before scoring. Matted/wet/wind are measured
parameter sets (density/length/clump/darken multipliers), not
adjectives. fur_shell_bake/fur_fin_bake create real shell/fin
geometry with alpha falloff materials; silhouette softness is
coverage*(1-exp(-6*length/diagonal)) predicted and shell bbox
expansion measured, smooth control = 0. Bald spots, direction
breaks, low coverage and density/length variance are named defects
with thresholds; repairs report before/after numbers.

| op | arguments | example |
|---|---|---|
| `groom_field_list` | `` | `{"op":"groom_field_list"}` — list groom fields with full parameters. Read-only. |
| `groom_field_inspect` | `field` | `{"op":"groom_field_inspect"}` — inspect field + per-target measures + stats. Read-only. |
| `groom_coverage_report` | `field` | `{"op":"groom_coverage_report"}` — coverage per target (expected strand presence, bald-masked). Read-only. |
| `groom_flow_report` | `field` | `{"op":"groom_flow_report"}` — hair flow alignment vs body contour per target. Read-only. |
| `groom_density_report` | `field` | `{"op":"groom_density_report"}` — effective density + density CV across targets. Read-only. |
| `groom_bald_report` | `field, max_bald_fraction` | `{"op":"groom_bald_report"}` — bald spots named with measured area fraction. Read-only. |
| `groom_direction_break_report` | `field, min_alignment` | `{"op":"groom_direction_break_report"}` — direction breaks named with break angle. Read-only. |
| `groom_state_report` | `field` | `{"op":"groom_state_report"}` — state multipliers: density/length/clump/darken + measures. Read-only. |
| `groom_silhouette_report` | `field` | `{"op":"groom_silhouette_report"}` — silhouette softness predicted + shell expansion measured vs smooth control 0. Read-only. |
| `groom_shell_report` | `field` | `{"op":"groom_shell_report"}` — baked shell/fin nodes, faces/verts, bbox expansion. Read-only. |
| `groom_compare` | `a, b` | `{"op":"groom_compare"}` — stats delta between two groom fields. Read-only. |
| `groom_audit` | `field, thresholds` | `{"op":"groom_audit"}` — score + named findings + measures. Read-only. |
| `groom_gate` | `field, min_coverage, max_bald_fraction, min_alignment, max_density_cv, max_length_cv` | `{"op":"groom_gate"}` — pass/fail gate with named findings. Read-only. |
| `groom_field_create` | `name, kind, direction, length_world, density, clump, curl, taper, targets` | `{"op":"groom_field_create"}` — create groom field bound to parts. Mutating. |
| `groom_field_remove` | `field` | `{"op":"groom_field_remove"}` — remove groom field. Mutating. |
| `groom_field_set` | `field, params, targets` | `{"op":"groom_field_set"}` — set field parameters; before/after stats. Mutating. |
| `groom_target_set` | `field, target, density_factor, length_factor, direction_offset_deg, bald_radius_deg, bald_center` | `{"op":"groom_target_set"}` — per-target corrections / planted bald spot. Mutating. |
| `groom_preset_apply` | `preset, name, targets` | `{"op":"groom_preset_apply"}` — short_coat|long_coat|mane|crest|feather_fringe|undercoat. Mutating. |
| `groom_state_apply` | `field, state, amount, wind_dir` | `{"op":"groom_state_apply"}` — dry|matted|wet|wind as measured parameters; before/after. Mutating. |
| `groom_flow_align` | `field` | `{"op":"groom_flow_align"}` — direction -> contour, offsets -> 0; alignment before/after. Mutating. |
| `groom_density_equalize` | `field` | `{"op":"groom_density_equalize"}` — density factors raised to fullest target; density CV before/after. Mutating. |
| `groom_bald_repair` | `field, target` | `{"op":"groom_bald_repair"}` — clear bald spots; coverage before/after. Mutating. |
| `groom_length_set` | `field, length_world, normalize_factors` | `{"op":"groom_length_set"}` — set strand length; length CV before/after. Mutating. |
| `groom_blend` | `a, b, t, to` | `{"op":"groom_blend"}` — blend two grooms (presets blendable) into a new field. Mutating. |
| `groom_copy` | `from, to` | `{"op":"groom_copy"}` — copy groom field. Mutating. |
| `fur_shell_bake` | `field, layers` | `{"op":"fur_shell_bake"}` — bake shell geometry per target with alpha falloff; expansion measured. Mutating. |
| `fur_fin_bake` | `field, max_fins` | `{"op":"fur_fin_bake"}` — bake fin quads along edges; expansion measured. Mutating. |
| `groom_repair_pass` | `field, dry, thresholds` | `{"op":"groom_repair_pass"}` — flow align + bald repair + density/length equalize; findings before/after. Mutating. |
| `strand_census_report` | `prefix` | `{"op":"strand_census_report","prefix":"Hair"}` — strand nodes/meshes/materials/triangles, length stats, draw-call proxy. Read-only. |
| `strand_material_audit` | `prefix` | `{"op":"strand_material_audit","prefix":"Hair"}` — identical-parameter duplicate materials, reclaimable count, alpha readiness, issues named. Read-only. |
| `hair_card_readiness_report` | `prefix` | `{"op":"hair_card_readiness_report","prefix":"Hair"}` — alpha-card ready count under stated criteria, blockers counted. Read-only. |
| `strand_density_report` | `prefix` | `{"op":"strand_density_report","prefix":"Hair"}` — root nearest-neighbour spacing, footprint density, isolated strands named. Read-only. |
| `strand_material_share_solve` | `prefix, material` | `{"op":"strand_material_share_solve","prefix":"Hair"}` — assign all strands one material, distinct before/after. Mutating. |
| `hair_card_material_solve` | `prefix, material, alpha_cutoff` | `{"op":"hair_card_material_solve","prefix":"Hair"}` — shared alpha-mask double-sided card material on all strands; no texture invented. Mutating. |
| `strand_detach_solve` | `prefix, tolerance` | `{"op":"strand_detach_solve","prefix":"Hair"}` — batch-detach strands from parents world-preserved; shear refused all-or-nothing. Mutating. |
| `hair_card_generate_solve` | `name`, `guides`, `width`, `taper`, `facing`, `material`, `alpha_cutoff` | `{"op":"hair_card_generate_solve","name":"HairCards","guides":[[[0,1,0],[0,0,0]]],"width":0.2,"taper":0.5}` — v9 slice 1: one flat tapered strip per declared guide strand in a single mesh node, UV u across / v root(0)->tip(1), shared alpha-mask material, card count/area measured, no texture invented. Mutating. |
| `hair_card_uv_report` | `prefix` | `{"op":"hair_card_uv_report","prefix":"HairCards"}` — v-flow alignment vs strand direction, UV bounds/area, degenerate/flipped triangles, seam positions and max UV jump. Read-only. |
| `hair_card_render_verify` | `prefix`, `width`, `height`, `declared_coverage`, `tolerance` | `{"op":"hair_card_render_verify","prefix":"HairCards"}` — alpha coverage counted in isolated software renders (authored vs forced-opaque footprint vs backdrop), transparent gaps measured, deviation vs declared. Read-only. |
| `strand_batch_solve` | `prefix`, `name`, `material`, `remove_sources`, `material_budget` | `{"op":"strand_batch_solve","prefix":"Hair","name":"HairBatch","remove_sources":true}` — v9 slice 2: merge strand nodes into ONE mesh node (world transforms baked), geometry equivalence measured before/after (vertices/triangles/area/signed volume/bbox), per-strand colour as the `strand_color` vertex attribute layer (stored data; shared material shades), `strand_index` names source ordinal, materials vs budget; non-albedo material divergence refuses by name unless a shared `material` overrides. Mutating. |
| `strand_cost_report` | `prefix`, `material_budget`, `repeats` | `{"op":"strand_cost_report","prefix":"Hair"}` — measured node-traversal vs geometry-traversal cost per strand (timed over repeats), labelled linear curve to 350/1000 strands batched vs unbatched, draw-call proxy, materials vs budget. Read-only. |
| `strand_lod_solve` | `prefix`, `name`, `distance`, `reference_distance`, `min_keep_fraction`, `keep_fraction`, `material` | `{"op":"strand_lod_solve","prefix":"Hair","name":"HairLOD","distance":2}` — keep a declared-distance fraction (clamp((reference/distance)^2, min_keep, 1) unless `keep_fraction` declared) as one batch node; silhouette deviation named (bbox/footprint change + dropped-root gap, geometric proxy). Mutating. |

**Cloth & soft-body quality (v5 slice 15, agent-native)**

28 own-design ops (892 → 920). A declared cloth/soft/membrane body
binds to a real mesh with its rest shape snapshotted at creation;
vertex-count changes after that refuse by name (rest mismatch).
Stretch is per-edge |len-rest|/rest, shear is per-triangle
corner-angle change in degrees, wrinkle wavelength is twice the
mean spacing of discrete-curvature sign-change edges. Volume is
divergence-theorem signed volume, valid only for closed manifolds
— open cloth refuses instead of reporting a fake number. The
collider is the named part's world-bbox sphere (centre, mean
half-extent radius); clearance is signed distance minus declared
thickness, negative = interpenetration with depth and worst
vertices named. cloth_drape_run is position-based dynamics over
the actual mesh edges (gravity, pins, collider + ground projection,
soft volume projection) reporting steps/iterations/residual; on
non-convergence it refuses by name and leaves the mesh unchanged —
no fake settle. Membrane flutter risk is a stated formula of wind,
span, tension and stiffness. Repairs report before/after numbers.

| op | arguments | example |
|---|---|---|
| `cloth_body_list` | `` | `{"op":"cloth_body_list"}` — list cloth bodies with full parameters. Read-only. |
| `cloth_body_inspect` | `body` | `{"op":"cloth_body_inspect"}` — inspect body + full measure. Read-only. |
| `cloth_quality_report` | `body` | `{"op":"cloth_quality_report"}` — stretch/shear/wrinkle/area/volume/clearance + quality_score. Read-only. |
| `cloth_stretch_report` | `body, max_stretch` | `{"op":"cloth_stretch_report"}` — per-edge strain mean/max/p95 vs limit. Read-only. |
| `cloth_shear_report` | `body, max_shear_deg` | `{"op":"cloth_shear_report"}` — corner-angle change mean/max deg vs limit. Read-only. |
| `cloth_wrinkle_report` | `body` | `{"op":"cloth_wrinkle_report"}` — wrinkle wavelength/amplitude from curvature sign changes. Read-only. |
| `cloth_drape_report` | `body` | `{"op":"cloth_drape_report"}` — last drape record: converged/steps/iterations/residual. Read-only; refuses if none. |
| `soft_body_volume` | `body` | `{"op":"soft_body_volume"}` — volume/rest/ratio/preservation; refuses open meshes. Read-only. |
| `soft_body_report` | `body` | `{"op":"soft_body_report"}` — soft measure + pressure target + ratio error. Read-only. |
| `collision_clearance` | `body` | `{"op":"collision_clearance"}` — signed clearance, interpenetrating count, max penetration, worst vertices. Read-only. |
| `membrane_tension` | `body` | `{"op":"membrane_tension"}` — declared/effective tension, slack/over-taut. Read-only. |
| `membrane_flutter_report` | `body, wind_speed` | `{"op":"membrane_flutter_report"}` — flutter risk + verdict from stated model. Read-only. |
| `cloth_compare` | `body_a, body_b` | `{"op":"cloth_compare"}` — measure deltas between two bodies. Read-only. |
| `cloth_audit` | `thresholds` | `{"op":"cloth_audit"}` — all bodies scored, defects named. Read-only. |
| `cloth_gate` | `body, max_stretch, max_shear_deg, min_volume_preservation` | `{"op":"cloth_gate"}` — pass/fail with named findings. Read-only. |
| `cloth_body_create` | `name, target, kind, collider, stiffness, damping, thickness, pin_mode` | `{"op":"cloth_body_create"}` — bind body to mesh, snapshot rest shape. Mutating. |
| `cloth_body_remove` | `body` | `{"op":"cloth_body_remove"}` — remove body. Mutating. |
| `cloth_body_set` | `body, params` | `{"op":"cloth_body_set"}` — set parameters (validated, refuse-don't-clamp). Mutating. |
| `cloth_preset_apply` | `preset, name, target, collider` | `{"op":"cloth_preset_apply"}` — cotton_garment|silk_drape|denim|soft_tissue|inflated_balloon|wing_membrane|ear_membrane. Mutating. |
| `cloth_pin_set` | `body, pin_mode` | `{"op":"cloth_pin_set"}` — none|top|bottom|corners; reports pinned count. Mutating. |
| `cloth_drape_run` | `body, steps, iterations, dt, tolerance, self_collision, separation` | `{"op":"cloth_drape_run"}` — PBD drape on real mesh; residual reported; refuses by name on non-convergence, mesh unchanged. Mutating. |
| `cloth_relax` | `body, factor, passes` | `{"op":"cloth_relax"}` — Laplacian relax; stretch/shear before/after. Mutating. |
| `soft_squash` | `body, axis, factor, volume_compensate` | `{"op":"soft_squash"}` — squash with optional volume compensation; ratios before/after. Mutating. |
| `soft_inflate` | `body, target_ratio` | `{"op":"soft_inflate"}` — uniform scale to target volume ratio. Mutating. |
| `collision_repair` | `body, margin` | `{"op":"collision_repair"}` — push interpenetrating vertices clear; counts before/after. Mutating. |
| `membrane_tension_set` | `body, tension, wind_speed` | `{"op":"membrane_tension_set"}` — set tension; effective tension + flutter risk. Mutating. |
| `cloth_copy` | `body, new_name, target` | `{"op":"cloth_copy"}` — copy body (re-snapshots rest if target changes). Mutating. |
| `cloth_repair_pass` | `body, thresholds` | `{"op":"cloth_repair_pass"}` — collision repair + self-collision resolve + relax + soft inflate; defects before/after. Mutating. |
| `cloth_self_collision_report` | `body, separation, tolerance` | `{"op":"cloth_self_collision_report"}` — v8 slice 1: nonadjacent (graph distance > 2) vertex-vertex + vertex-triangle proximity vs separation = 2*thickness (declared thickness model); violating pairs, max penetration, worst pair named. Read-only. |
| `cloth_self_collision_resolve` | `body, separation, iterations, tolerance` | `{"op":"cloth_self_collision_resolve"}` — v8 slice 1: Gauss-Seidel position-based separation with pins/edge/ground/collider constraints; before/after penetration, converged reported. Mutating. |

**Environment & world building (v6 slice 2, agent-native)**

34 own-design ops (954 → 988). Nothing built or judged a world
before: no terrain, no scatter with declared rules, no biome
consistency, no path under a grade limit. Terrain is a real
heightfield mesh (deterministic value-noise fbm, feature shaping,
edge falloff); height/slope are sampled by barycentric interpolation
over the terrain triangles, so hand-edited terrain is measured too.
Scatter instances are real nodes (`Scatter_<set>_<species>_<n>`,
shared species mesh/material) placed by rejection sampling under
declared rules — max slope, height band, moisture band, min spacing,
clustering — and placement never forces a violation to reach count:
shortfall is named. Moisture is a stated proxy (value noise blended
with low-elevation preference), not hydrology. Conformance grades the
live geometry, so a hand-moved tree is caught. Biomes declare allowed
species, palette and density bounds; violations are named per node.
Paths are A* over a sampled grid with grade past the limit penalized
40x, built as real ribbons; grade is measured on the built geometry
and grade repair reports its cut/fill deviation. Erosion report is
thermal susceptibility; `terrain_erode` runs actual thermal
iterations. Water report is D8 flow accumulation. No new scene
state — everything round-trips through mesh/node/material
serialization; incremental rebuild on deploy.

| op | arguments | example |
|---|---|---|
| `terrain_measure` | `terrain` | `{"op":"terrain_measure"}` — relief/area/slope/roughness census. Read-only. |
| `terrain_slope_report` | `terrain` | `{"op":"terrain_slope_report"}` — slope percentiles, walkable fraction, histogram. Read-only. |
| `terrain_elevation_report` | `terrain, water_level` | `{"op":"terrain_elevation_report"}` — height percentiles, below-water fraction. Read-only. |
| `terrain_erosion_report` | `terrain, talus_deg` | `{"op":"terrain_erosion_report"}` — thermal-erosion susceptibility: edges past talus named by fraction/excess. Read-only. |
| `terrain_water_report` | `terrain, grid` | `{"op":"terrain_water_report"}` — D8 flow accumulation, sinks, channel cells. Read-only. |
| `scatter_conformance_report` | `set, rules` | `{"op":"scatter_conformance_report"}` — instances graded against slope/height/moisture/spacing rules; violators named. Read-only. |
| `scatter_density_report` | `set` | `{"op":"scatter_density_report"}` — density per 100m2 by species + quadrant balance. Read-only. |
| `scatter_spacing_report` | `set` | `{"op":"scatter_spacing_report"}` — nearest-neighbour mean/CV, closest pair, clustering read. Read-only. |
| `biome_consistency_report` | `set, biome` | `{"op":"biome_consistency_report"}` — species/palette/density graded vs declared biome; violations named. Read-only. |
| `biome_palette_report` | `biome` | `{"op":"biome_palette_report"}` — declared species/palette/density + species-material palette distances. Read-only. |
| `path_grade_report` | `path, max_grade` | `{"op":"path_grade_report"}` — length/detour/max grade/segments over limit on built ribbon. Read-only. |
| `path_connectivity_report` | `tolerance` | `{"op":"path_connectivity_report"}` — path endpoints + landmarks unioned into components. Read-only. |
| `world_composition_report` | `set` | `{"op":"world_composition_report"}` — focal hierarchy, scatter centroid balance, findings. Read-only. |
| `world_sightline_report` | `from, eye_height` | `{"op":"world_sightline_report"}` — terrain occlusion clearance to each landmark top. Read-only. |
| `world_scale_report` | `set` | `{"op":"world_scale_report"}` — per-species scale CV, landmark vs relief. Read-only. |
| `world_compare` | `terrain, other` | `{"op":"world_compare"}` — relief/slope/roughness deltas between terrains. Read-only. |
| `world_audit` | `set, biome, rules` | `{"op":"world_audit"}` — terrain + scatter conformance + biome + path composed score. Read-only. |
| `world_gate` | `set, biome, min_score` | `{"op":"world_gate"}` — pass/fail vs min_score with full audit. Read-only. |
| `terrain_generate` | `name, seed, size, resolution, amplitude, feature, roughness` | `{"op":"terrain_generate"}` — real heightfield mesh (hills/ridge/valley/crater/plateau/dunes). Mutating. |
| `terrain_erode` | `terrain, iterations, talus_deg, rate` | `{"op":"terrain_erode"}` — thermal erosion iterations; material moved, before/after. Mutating. |
| `terrain_smooth` | `terrain, iterations, strength` | `{"op":"terrain_smooth"}` — Laplacian height smoothing; before/after. Mutating. |
| `terrain_flatten_area` | `terrain, center, radius, height` | `{"op":"terrain_flatten_area"}` — cosine-falloff flatten; vertices touched. Mutating. |
| `terrain_raise_area` | `terrain, center, radius, amount` | `{"op":"terrain_raise_area"}` — cosine-falloff raise/lower. Mutating. |
| `scatter_apply` | `set, species, count, seed, rules, cluster` | `{"op":"scatter_apply"}` — place species instances under rules; never forces a violation to reach count, shortfall named. Mutating. |
| `scatter_remove` | `set, species` | `{"op":"scatter_remove"}` — remove set instances. Mutating. |
| `scatter_repair` | `set, rules, seed` | `{"op":"scatter_repair"}` — move violators to conforming spots or remove unplaceable; before/after. Mutating. |
| `scatter_thin` | `set, fraction` | `{"op":"scatter_thin"}` — remove most crowded first. Mutating. |
| `biome_repair` | `set, biome` | `{"op":"biome_repair"}` — remove wrong species, recolour off-palette materials; before/after. Mutating. |
| `path_lay` | `name, from, to, width, max_grade, grid` | `{"op":"path_lay"}` — A* over terrain, grade past limit penalized; real ribbon built, grade measured. Mutating. |
| `path_grade_repair` | `path, max_grade` | `{"op":"path_grade_repair"}` — grade-limit centreline; cut/fill deviation reported. Mutating. |
| `landmark_place` | `name, kind, at, height` | `{"op":"landmark_place"}` — tower/arch/obelisk/shrine on terrain. Mutating. |
| `landmark_remove` | `name` | `{"op":"landmark_remove"}` — remove landmark. Mutating. |
| `world_preset_apply` | `preset, seed, per_species` | `{"op":"world_preset_apply"}` — terrain+scatter+landmark+path from biome preset, audited. Mutating. |
| `world_repair_pass` | `set, biome, rules` | `{"op":"world_repair_pass"}` — scatter + biome + path repairs; audit before/after. Mutating. |

**Audio-reactive & performance (v6 slice 3, agent-native)**

34 own-design ops (988 → 1022). Nothing judged a performance
against the sound before: no phoneme/viseme model, no lip-sync
offset in frames, no off-beat accent named, no expression
readability score. Declared tracks (phoneme/beat/envelope/
dialogue) are scene state (`audio_tracks`, serialized; Scene
layout changed — clean rebuild on deploy). The engine never
transcribes speech: phoneme timing is agent-declared data, and
`audio_wav_analyze` measures a real WAV file's RMS envelope and
onsets from its samples (PCM 8/16/24/32 + float32; anything else
refuses by name). Lip-sync samples morph-weights aperture against
the phoneme track's declared viseme apertures; expression
readability is distance to declared emotion prototypes — a stated
model, not a perception claim.

| op | arguments | example |
|---|---|---|
| `audio_track_list` | `` | `{"op":"audio_track_list"}` — declared audio tracks census. Read-only. |
| `audio_track_inspect` | `track` | `{"op":"audio_track_inspect"}` — track summary + events (capped). Read-only. |
| `audio_envelope_report` | `track, onset_threshold` | `{"op":"audio_envelope_report"}` — peak/RMS/crest/onsets of declared or WAV-measured envelope. Read-only. |
| `audio_beat_report` | `track` | `{"op":"audio_beat_report"}` — BPM, interval CV from beat times. Read-only. |
| `lip_sync_report` | `track, clip, target, fps` | `{"op":"lip_sync_report"}` — aperture MAE/correlation/score + frame offset vs phoneme track. Read-only. |
| `lip_sync_offset_report` | `track, clip, target` | `{"op":"lip_sync_offset_report"}` — offset frames/ms + mouth_late/early direction. Read-only. |
| `viseme_coverage_report` | `track, target` | `{"op":"viseme_coverage_report"}` — visemes needed vs shape keys present, missing named. Read-only. |
| `beat_alignment_report` | `track, clip, target, tolerance_frames` | `{"op":"beat_alignment_report"}` — accent-key error to nearest beat, off-beat named. Read-only. |
| `expression_report` | `target, clip, frame` | `{"op":"expression_report"}` — values + asymmetry/readability/conflict composed. Read-only. |
| `expression_asymmetry_report` | `target` | `{"op":"expression_asymmetry_report"}` — _L/_R pair asymmetry, worst named. Read-only. |
| `expression_readability_report` | `target, emotion` | `{"op":"expression_readability_report"}` — nearest declared emotion prototype, distance/margin/readability. Read-only. |
| `expression_combination_report` | `target, max_activation` | `{"op":"expression_combination_report"}` — conflicting blend pairs + total activation. Read-only. |
| `performance_timing_report` | `track, hold_threshold_s` | `{"op":"performance_timing_report"}` — cue gaps/overlaps/holds/rate. Read-only. |
| `dialogue_overlap_report` | `track` | `{"op":"dialogue_overlap_report"}` — overlapping cue pairs with seconds. Read-only. |
| `reaction_timing_report` | `track, clip, target, max_latency_frames` | `{"op":"reaction_timing_report"}` — accent latency after cue end, too-slow named. Read-only. |
| `envelope_correlation_report` | `track, clip, target, channel, axis` | `{"op":"envelope_correlation_report"}` — Pearson r envelope vs sampled channel. Read-only. |
| `performance_audit` | `track, clip, target, thresholds` | `{"op":"performance_audit"}` — lip-sync/beat/asymmetry/readability/combination sections. Read-only. |
| `performance_gate` | `track, clip, target, thresholds` | `{"op":"performance_gate"}` — pass/fail with failed sections named. Read-only. |
| `audio_track_declare` | `name, kind, fps, events|samples, replace` | `{"op":"audio_track_declare"}` — declare phoneme/beat/envelope/dialogue track as scene data; unknown phonemes refuse by name. Mutating. |
| `audio_track_remove` | `name` | `{"op":"audio_track_remove"}` — remove declared track. Mutating. |
| `audio_track_copy` | `track, to, shift_s` | `{"op":"audio_track_copy"}` — copy track, optional time shift. Mutating. |
| `audio_wav_analyze` | `path, name, beat_name, window_s` | `{"op":"audio_wav_analyze"}` — parse real WAV (PCM/float) to measured RMS envelope + onset beat track; other formats refuse by name. Mutating. |
| `viseme_preset_apply` | `target, amount` | `{"op":"viseme_preset_apply"}` — create 14 viseme shape keys (bbox-relative analytic deltas). Mutating. |
| `lip_sync_bake` | `track, clip, target, coarticulation` | `{"op":"lip_sync_bake"}` — key morph weights from phoneme timing; missing visemes named. Mutating. |
| `lip_sync_repair` | `track, clip, target, shift_frames` | `{"op":"lip_sync_repair"}` — shift mouth keys by measured offset; before/after. Mutating. |
| `beat_accent_add` | `track, clip, target, amount, axis` | `{"op":"beat_accent_add"}` — accent keys on every beat. Mutating. |
| `beat_snap_repair` | `track, clip, target, max_snap_frames` | `{"op":"beat_snap_repair"}` — snap accent keys to nearest beat; before/after. Mutating. |
| `expression_preset_apply` | `target, emotion, strength, paired` | `{"op":"expression_preset_apply"}` — emotion prototype values on paired _L/_R shapes (created if absent). Mutating. |
| `expression_symmetry_repair` | `target, amount` | `{"op":"expression_symmetry_repair"}` — average _L/_R values; before/after asymmetry. Mutating. |
| `expression_blend_repair` | `target, max_conflict` | `{"op":"expression_blend_repair"}` — scale weaker conflicting blend down; clamp [0,1]. Mutating. |
| `envelope_drive_bake` | `track, clip, target, scale, base, axis` | `{"op":"envelope_drive_bake"}` — envelope amplitude to channel keys; correlation reported. Mutating. |
| `performance_retime` | `clip, shift_frames, scale` | `{"op":"performance_retime"}` — shift/stretch all clip keys. Mutating. |
| `reaction_add` | `track, clip, target, latency_frames, amount` | `{"op":"reaction_add"}` — reaction accent + settle keys after each cue. Mutating. |
| `performance_repair_pass` | `track, clip, target` | `{"op":"performance_repair_pass"}` — lip-sync + beat-snap + symmetry + blend repairs; audit before/after, refusals named. Mutating. |

**Quality capstone (v6 slice 9, agent-native)**

34 own-design ops (1192 → 1226). Per-family audits judged their
own declared state; nothing pinned a whole model as a golden
baseline or proved it did not silently get worse between
releases. Metrics are measured from live scene state (counts,
degenerate/non-manifold/boundary topology from face lists,
UV/smooth/material fractions, duplicate names, orphan meshes,
bbox under node translation+scale — rotation not applied).
The quality score is a stated weighted formula
(0.35 topology + 0.30 completeness + 0.20 hygiene + 0.15
presence), not a perceptual judgement. Baselines, tolerances,
budgets, waivers, runs and release candidates are declared
scene state (`capstone`, serialized; Scene layout changed —
clean rebuild on deploy) judged by stated rules; waivers
suppress a named metric until tick expiry and never delete
evidence. Unknown goldens/metrics/directions refuse by name.

| op | arguments | example |
|---|---|---|
| `golden_list` | `` | `{"op":"golden_list"}` — golden census with logical tick. Read-only. |
| `golden_inspect` | `golden` | `{"op":"golden_inspect"}` — pinned metrics, tolerances, budgets, version, age. Read-only. |
| `golden_compare_report` | `golden` | `{"op":"golden_compare_report"}` — every metric vs baseline: delta, allowed band, drifted/waived. Read-only. |
| `golden_drift_report` | `golden` | `{"op":"golden_drift_report"}` — drifted metrics named with worst severity. Read-only. |
| `quality_score_report` | `` | `{"op":"quality_score_report"}` — stated weighted score + measured metrics. Read-only. |
| `quality_family_rollup_report` | `` | `{"op":"quality_family_rollup_report"}` — per-family counts/presence, coverage, score. Read-only. |
| `quality_trend_report` | `golden` | `{"op":"quality_trend_report"}` — recorded runs, slope per run, direction. Read-only. |
| `quality_regression_report` | `golden` | `{"op":"quality_regression_report"}` — current vs previous run/pin score, drift. Read-only. |
| `quality_budget_report` | `golden` | `{"op":"quality_budget_report"}` — metric limits, headroom, violations named. Read-only. |
| `release_readiness_report` | `golden, threshold` | `{"op":"release_readiness_report"}` — ready/blocked verdict with named blockers. Read-only. |
| `quality_coverage_report` | `` | `{"op":"quality_coverage_report"}` — families present/absent and coverage fraction. Read-only. |
| `golden_staleness_report` | `golden, max_age_ticks` | `{"op":"golden_staleness_report"}` — baseline age and drift staleness. Read-only. |
| `quality_waiver_report` | `` | `{"op":"quality_waiver_report"}` — waivers active/expired with reasons. Read-only. |
| `quality_outlier_report` | `ratio` | `{"op":"quality_outlier_report"}` — meshes far from median face count, scale ratio. Read-only. |
| `quality_consistency_report` | `` | `{"op":"quality_consistency_report"}` — duplicate names, unmaterialed/empty nodes, orphans. Read-only. |
| `quality_evidence_report` | `` | `{"op":"quality_evidence_report"}` — goldens/runs/waivers/releases completeness. Read-only. |
| `capstone_audit` | `golden, threshold` | `{"op":"capstone_audit"}` — every capstone issue named. Read-only. |
| `capstone_gate` | `golden, threshold` | `{"op":"capstone_gate"}` — audit composed to pass + gate score. Read-only. |
| `golden_declare` | `name, tolerance, created_by, note` | `{"op":"golden_declare"}` — pin measured metrics as baseline. Mutating. |
| `golden_declare_from_metrics` | `name, metrics, tolerance` | `{"op":"golden_declare_from_metrics"}` — pin declared baseline; unknown metrics refuse. Mutating. |
| `golden_remove` | `golden` | `{"op":"golden_remove"}` — remove a baseline. Mutating. |
| `golden_copy` | `golden, to` | `{"op":"golden_copy"}` — copy a baseline under a new name. Mutating. |
| `golden_repin` | `golden` | `{"op":"golden_repin"}` — repin all metrics, version++. Mutating. |
| `golden_accept_drift` | `golden` | `{"op":"golden_accept_drift"}` — accept drifted metrics only, version++. Mutating. |
| `golden_tolerance_set` | `golden, metric, tolerance` | `{"op":"golden_tolerance_set"}` — set one or all tolerances (0..1). Mutating. |
| `quality_budget_set` | `golden, metric, limit, direction` | `{"op":"quality_budget_set"}` — hold a metric limit (max/min). Mutating. |
| `quality_run_record` | `golden, threshold` | `{"op":"quality_run_record"}` — append scored run with pass/fail verdict. Mutating. |
| `quality_waiver_grant` | `golden, metric, reason, ttl_ticks` | `{"op":"quality_waiver_grant"}` — suppress named drift until expiry; reason required. Mutating. |
| `quality_waiver_revoke` | `golden, metric` | `{"op":"quality_waiver_revoke"}` — revoke waivers; none matching refuses. Mutating. |
| `release_candidate_declare` | `release, golden, threshold` | `{"op":"release_candidate_declare"}` — snapshot ready/blocked verdict with blockers. Mutating. |
| `quality_name_repair` | `` | `{"op":"quality_name_repair"}` — dedupe node names; before/after counts. Mutating. |
| `quality_orphan_prune` | `` | `{"op":"quality_orphan_prune"}` — remove unreferenced meshes, remap nodes. Mutating. |
| `quality_material_repair` | `` | `{"op":"quality_material_repair"}` — assign first material to unmaterialed mesh nodes. Mutating. |
| `capstone_repair_pass` | `golden, threshold` | `{"op":"capstone_repair_pass"}` — name+orphan+material repairs; score before/after. Mutating. |

**Delivery & accessibility (v6 slice 10, agent-native)**

44 own-design ops (1226 → 1270; AI-only 956 → 1000, the mark).
The gap audit: every prior family judges making the model,
none judges shipping it. Platform budgets over a stated byte
model (32 B/vertex + 12 B/triangle + 256 B/node + 512
B/material + texture bytes), manifest checksum currency,
licence/attribution obligations from a stated SPDX subset,
filesystem-safe names, real-world scale plausibility, and
accessibility — alt-text coverage (generated text assembled
from measured node facts only), colour-vision confusability
under a stated deuteranopia matrix, WCAG contrast vs the
declared background, motion flash proxy (direction
reversals/sec, not a certification). Declared state
(`delivery`, serialized; Scene layout changed — clean rebuild
on deploy). Unknown platforms/licences/units/nodes/profiles
refuse by name.

| op | arguments | example |
|---|---|---|
| `delivery_profile_list` | `` | `{"op":"delivery_profile_list"}` — declared delivery profiles + known platforms. Read-only. |
| `delivery_profile_inspect` | `profile` | `{"op":"delivery_profile_inspect"}` — one profile's budgets/background/unit. Read-only. |
| `delivery_size_report` | `` | `{"op":"delivery_size_report"}` — measured counts + stated byte model total. Read-only. |
| `delivery_budget_report` | `profile` | `{"op":"delivery_budget_report"}` — each budget line value/limit/headroom, over named. Read-only. |
| `delivery_platform_fit_report` | `` | `{"op":"delivery_platform_fit_report"}` — fit vs every platform preset, tightest fitting named. Read-only. |
| `delivery_manifest_report` | `` | `{"op":"delivery_manifest_report"}` — current checksum vs pinned manifests, drift named. Read-only. |
| `delivery_dependency_report` | `` | `{"op":"delivery_dependency_report"}` — orphan meshes, unmaterialed nodes, broken texture refs. Read-only. |
| `delivery_license_report` | `` | `{"op":"delivery_license_report"}` — declared licence, attribution obligation + satisfaction. Read-only. |
| `delivery_attribution_report` | `` | `{"op":"delivery_attribution_report"}` — recorded attributions. Read-only. |
| `delivery_checksum_report` | `` | `{"op":"delivery_checksum_report"}` — FNV-1a over names, material colours, measured counts. Read-only. |
| `delivery_readiness_report` | `profile` | `{"op":"delivery_readiness_report"}` — ready/blocked with named blockers. Read-only. |
| `delivery_audit` | `profile` | `{"op":"delivery_audit"}` — every delivery issue named + measured size. Read-only. |
| `delivery_gate` | `profile` | `{"op":"delivery_gate"}` — audit composed to pass + gate score. Read-only. |
| `accessibility_report` | `profile` | `{"op":"accessibility_report"}` — alt coverage, confusable pairs, motion issues. Read-only. |
| `alt_text_coverage_report` | `` | `{"op":"alt_text_coverage_report"}` — mesh nodes covered/missing alt text. Read-only. |
| `alt_text_inspect` | `node` | `{"op":"alt_text_inspect"}` — one node's alt text + source. Read-only. |
| `color_vision_report` | `threshold` | `{"op":"color_vision_report"}` — material pairs confusable under deuteranopia simulation. Read-only. |
| `material_contrast_report` | `profile, min_ratio` | `{"op":"material_contrast_report"}` — WCAG contrast ratio per material vs background. Read-only. |
| `motion_safety_report` | `max_reversals_per_sec` | `{"op":"motion_safety_report"}` — clip tracks over the flash-proxy reversal limit. Read-only. |
| `naming_convention_report` | `` | `{"op":"naming_convention_report"}` — duplicate names, spaces, unsafe names. Read-only. |
| `name_charset_report` | `` | `{"op":"name_charset_report"}` — names outside A-Za-z0-9_.-. Read-only. |
| `scale_plausibility_report` | `profile, reference_height` | `{"op":"scale_plausibility_report"}` — measured height vs declared real-world reference. Read-only. |
| `unit_consistency_report` | `` | `{"op":"unit_consistency_report"}` — units across profiles, consistency verdict. Read-only. |
| `accessibility_gate` | `profile, min_ratio` | `{"op":"accessibility_gate"}` — alt/colour/motion/contrast composed to pass. Read-only. |
| `delivery_profile_declare` | `name, platform, unit, reference_height, background` | `{"op":"delivery_profile_declare"}` — declare a delivery profile from a platform preset. Mutating. |
| `delivery_profile_remove` | `name` | `{"op":"delivery_profile_remove"}` — remove a profile. Mutating. |
| `delivery_profile_copy` | `profile, to` | `{"op":"delivery_profile_copy"}` — copy a profile under a new name. Mutating. |
| `delivery_budget_set` | `profile, metric, value` | `{"op":"delivery_budget_set"}` — set one budget limit. Mutating. |
| `delivery_platform_set` | `profile, platform` | `{"op":"delivery_platform_set"}` — re-base budgets on another platform preset. Mutating. |
| `license_declare` | `license, holder` | `{"op":"license_declare"}` — declare SPDX licence from the stated subset. Mutating. |
| `attribution_add` | `holder, work, license` | `{"op":"attribution_add"}` — record an attribution. Mutating. |
| `attribution_remove` | `holder` | `{"op":"attribution_remove"}` — remove an attribution. Mutating. |
| `alt_text_set` | `node, text` | `{"op":"alt_text_set"}` — declare alt text for a node. Mutating. |
| `alt_text_clear` | `node` | `{"op":"alt_text_clear"}` — clear a node's alt text. Mutating. |
| `alt_text_generate` | `node` | `{"op":"alt_text_generate"}` — generate alt text from measured node facts. Mutating. |
| `alt_text_generate_all` | `overwrite` | `{"op":"alt_text_generate_all"}` — generate alt text for every mesh node missing it. Mutating. |
| `naming_repair` | `` | `{"op":"naming_repair"}` — sanitize unsafe names, alt text follows rename. Mutating. |
| `scale_normalize` | `profile, reference_height` | `{"op":"scale_normalize"}` — scale roots so height matches the reference. Mutating. |
| `color_vision_repair` | `threshold` | `{"op":"color_vision_repair"}` — shift blue channel until pairs separate under simulation. Mutating. |
| `material_contrast_repair` | `profile, min_ratio` | `{"op":"material_contrast_repair"}` — move albedo away from background luminance. Mutating. |
| `motion_safety_repair` | `max_reversals_per_sec` | `{"op":"motion_safety_repair"}` — remove reversal keys until within limit. Mutating. |
| `delivery_manifest_pin` | `name` | `{"op":"delivery_manifest_pin"}` — pin current checksum + measured size as manifest. Mutating. |
| `accessibility_repair_pass` | `profile` | `{"op":"accessibility_repair_pass"}` — alt generate + colour/contrast/motion repairs, gate after. Mutating. |
| `delivery_repair_pass` | `profile` | `{"op":"delivery_repair_pass"}` — naming + accessibility repairs; budget/license/dependency reported, never silently repaired. Mutating. |

**Agent collaboration round 2 (v6 slice 8, agent-native)**

34 own-design ops (1158 → 1192). Round 1 gave agents a shared
journal with conflict refusal; nothing decomposed work, claimed
it under a lease, reviewed it between agents, handed it over,
or measured agreement. Crew state is declared scene state
(`teamwork`, serialized; Scene layout changed — clean rebuild
on deploy) judged by stated rules: dependency graph analysis,
name-based scope overlap, lease expiry on a logical tick
advanced by mutating crew ops, weighted vote shares. No
process scheduling, messaging, or verification that claimed
work was actually done is claimed; completion requires declared
evidence and quality is judged by review verdicts.

| op | arguments | example |
|---|---|---|
| `crew_task_list` | `` | `{"op":"crew_task_list"}` — crew task census with logical tick. Read-only. |
| `crew_task_inspect` | `task` | `{"op":"crew_task_inspect"}` — task state, scope, dependencies, lease. Read-only. |
| `crew_plan_report` | `` | `{"op":"crew_plan_report"}` — counts by status, effort-weighted completion, agents. Read-only. |
| `crew_dependency_report` | `` | `{"op":"crew_dependency_report"}` — cycles named, unknown deps, critical path by effort. Read-only. |
| `crew_claim_conflict_report` | `` | `{"op":"crew_claim_conflict_report"}` — active tasks sharing scope under different owners. Read-only. |
| `crew_lease_report` | `` | `{"op":"crew_lease_report"}` — live leases, age vs lease_ticks, expired named. Read-only. |
| `crew_workload_report` | `` | `{"op":"crew_workload_report"}` — per-agent tasks/effort open vs done, spread. Read-only. |
| `crew_review_report` | `task` | `{"op":"crew_review_report"}` — verdicts by task, mean score. Read-only. |
| `crew_consensus_report` | `topic` | `{"op":"crew_consensus_report"}` — weighted vote shares per topic, winner, two-thirds consensus. Read-only. |
| `crew_handoff_report` | `` | `{"op":"crew_handoff_report"}` — handoff packages by status and age. Read-only. |
| `crew_ownership_report` | `` | `{"op":"crew_ownership_report"}` — scoped object to owners, multi-owner and unowned named. Read-only. |
| `crew_blocked_report` | `` | `{"op":"crew_blocked_report"}` — blocked tasks with pending deps and reasons. Read-only. |
| `crew_schedule_report` | `` | `{"op":"crew_schedule_report"}` — topological order (priority ties), ready set. Read-only. |
| `crew_coverage_report` | `` | `{"op":"crew_coverage_report"}` — mesh nodes covered by task scope vs uncovered. Read-only. |
| `crew_stale_report` | `threshold` | `{"op":"crew_stale_report"}` — active tasks idle past threshold ticks. Read-only. |
| `crew_quality_report` | `` | `{"op":"crew_quality_report"}` — done tasks: approval/evidence rates, mean review score. Read-only. |
| `crew_audit` | `` | `{"op":"crew_audit"}` — every crew issue named (cycle, conflict, expired lease, done without evidence/approval...). Read-only. |
| `crew_gate` | `threshold` | `{"op":"crew_gate"}` — audit composed to a score vs threshold. Read-only. |
| `crew_task_declare` | `task, scope, depends_on, priority, effort, created_by` | `{"op":"crew_task_declare"}` — declare a task: scope, depends_on, priority, effort. Mutating. |
| `crew_task_remove` | `task` | `{"op":"crew_task_remove"}` — remove a task. Mutating. |
| `crew_task_copy` | `task, new_name` | `{"op":"crew_task_copy"}` — copy a task reopened and unclaimed. Mutating. |
| `crew_task_decompose` | `task, parts` | `{"op":"crew_task_decompose"}` — split into part tasks; parent depends on parts. Mutating. |
| `crew_task_claim` | `task, agent, lease_ticks, force` | `{"op":"crew_task_claim"}` — claim under lease; conflicts/unmet deps refuse by name. Mutating. |
| `crew_task_release` | `task, agent` | `{"op":"crew_task_release"}` — owner releases claim back to open. Mutating. |
| `crew_task_progress` | `task, progress, evidence` | `{"op":"crew_task_progress"}` — set progress/evidence, status in_progress. Mutating. |
| `crew_task_complete` | `task, evidence` | `{"op":"crew_task_complete"}` — complete; evidence text required, dependents unblock. Mutating. |
| `crew_task_block` | `task, blocked, reason` | `{"op":"crew_task_block"}` — block/unblock with stated reason. Mutating. |
| `crew_review_submit` | `task, reviewer, verdict, score, notes` | `{"op":"crew_review_submit"}` — approve/request_changes/reject; self-review refuses. Mutating. |
| `crew_handoff_offer` | `task, to, summary, artifacts` | `{"op":"crew_handoff_offer"}` — offer work package to another agent. Mutating. |
| `crew_handoff_accept` | `handoff, agent, accept` | `{"op":"crew_handoff_accept"}` — accept/decline; ownership transfers on accept. Mutating. |
| `crew_consensus_vote` | `topic, voter, choice, weight` | `{"op":"crew_consensus_vote"}` — weighted vote; latest per voter counts. Mutating. |
| `crew_lease_extend` | `task, ticks` | `{"op":"crew_lease_extend"}` — extend a live lease by ticks. Mutating. |
| `crew_reassign` | `task, to, reason` | `{"op":"crew_reassign"}` — reassign owner with reason, lease restarts. Mutating. |
| `crew_repair_pass` | `` | `{"op":"crew_repair_pass"}` — release expired leases, unblock, resolve scope conflicts; before/after. Mutating. |

**Water & fluids surface (v6 slice 7, agent-native)**

34 own-design ops (1124 → 1158). World moisture/erosion judged
the landscape and cloth judged soft bodies; nothing judged the
water itself. Declared water bodies are scene state
(`water_bodies`, serialized; Scene layout changed — clean
rebuild on deploy) with a stated kind model
(pond/lake/river/ocean/pool/waterfall/marsh: typical wave
amplitude/wavelength, flow, foam base, clarity, tide range).
Generation builds a real surface plane node at the mean level
plus foam patch nodes; there is no fluid simulation — waves are
a steepness model, flow an analytic field, splash droplets
ballistic points, buoyancy Archimedes on declared density,
clarity Beer-Lambert attenuation.

| op | arguments | example |
|---|---|---|
| `water_body_list` | `` | `{"op":"water_body_list"}` — declared water bodies census with kind names. Read-only. |
| `water_body_inspect` | `water` | `{"op":"water_body_inspect"}` — summary, wave/flow/tide parameters, model note. Read-only. |
| `waterline_report` | `water` | `{"op":"waterline_report"}` — level vs target waterline, crest/trough, freeboard to bank. Read-only. |
| `water_surface_report` | `water` | `{"op":"water_surface_report"}` — area, generated surface nodes, rms height, roughness=steepness. Read-only. |
| `wave_spectrum_report` | `water` | `{"op":"wave_spectrum_report"}` — amplitude/wavelength/steepness vs breaking threshold, deep-water celerity/period. Read-only. |
| `foam_coverage_report` | `water` | `{"op":"foam_coverage_report"}` — patch coverage vs kind+steepness expectation, error named. Read-only. |
| `flow_field_report` | `water` | `{"op":"flow_field_report"}` — analytic field sampled 9x9, divergence by central differences. Read-only. |
| `current_report` | `water` | `{"op":"current_report"}` — flow speed vs kind typical, transit time, discharge proxy. Read-only. |
| `splash_report` | `water` | `{"op":"splash_report"}` — ballistic droplet apex/range/flight time, plausibility per event. Read-only. |
| `buoyancy_report` | `water, density?, height?` | `{"op":"buoyancy_report"}` — Archimedes draft/freeboard for a declared-density box floater. Read-only. |
| `waterline_contact_report` | `water, object_y?, object_height?` | `{"op":"waterline_contact_report"}` — submerged fraction and wet band for an object at the waterline. Read-only. |
| `shoreline_report` | `water` | `{"op":"shoreline_report"}` — perimeter, perimeter/area, foam edge length, freeboard. Read-only. |
| `water_clarity_report` | `water` | `{"op":"water_clarity_report"}` — Beer-Lambert attenuation, visibility depth, bottom visible. Read-only. |
| `tide_report` | `water` | `{"op":"tide_report"}` — level now/high/low vs bank height, overtop named. Read-only. |
| `water_volume_report` | `water` | `{"op":"water_volume_report"}` — extent area x declared mean depth, mass proxy. Read-only. |
| `ripple_report` | `water` | `{"op":"ripple_report"}` — ripple rings with exp-decayed amplitude, visibility. Read-only. |
| `water_sim_report` | `water` | `{"op":"water_sim_report"}` — shallow-water heightfield state: grid, celerity, CFL dt, max/rms height, max steepness, steep fraction, energy, volume drift. Read-only. |
| `water_audit` | `water` | `{"op":"water_audit"}` — issue list: not generated, waterline off, unfoamed breaking, foam off, divergent flow, missing current, tide overtop, implausible splash. Read-only. |
| `water_gate` | `water` | `{"op":"water_gate"}` — pass/fail on audit issues with score. Read-only. |
| `water_body_declare` | `name, kind?, position?, width?, depth?, level?, target_level?, bank_height?, water_depth?, wave_amp?, wave_length?, flow_speed?, flow_divergence?, foam_target?, clarity?, tide_amp?, seed?` | `{"op":"water_body_declare"}` — declare water body; unknown kind refuses by name. Mutating. |
| `water_body_remove` | `water` | `{"op":"water_body_remove"}` — remove body and all its nodes. Mutating. |
| `water_body_copy` | `water, new_name?, position?` | `{"op":"water_body_copy"}` — copy declared state (geometry regenerated on demand). Mutating. |
| `water_surface_generate` | `water` | `{"op":"water_surface_generate"}` — build surface grid mesh displaced from simulated heights + foam patches (measured steep cells first). Mutating. |
| `water_level_set` | `water, level, target_level?` | `{"op":"water_level_set"}` — set mean level; surface/foam nodes follow; offset reported. Mutating. |
| `wave_preset_apply` | `water, preset, wave_dir_deg?` | `{"op":"wave_preset_apply"}` — calm/chop/swell/storm amplitude from kind model; steepness before/after. Mutating. |
| `flow_field_set` | `water, flow_speed?, flow_dir_deg?, flow_divergence?` | `{"op":"flow_field_set"}` — set current; measured divergence before/after. Mutating. |
| `foam_apply` | `water, foam_target?` | `{"op":"foam_apply"}` — rebuild foam patches to expected/target coverage. Mutating. |
| `splash_emit` | `water, splash?, x?, z?, speed?, angle_deg?, droplets?` | `{"op":"splash_emit"}` — ballistic splash event + apex marker; injects zero-net-volume crater/rim disturbance into the heightfield. Mutating. |
| `ripple_emit` | `water, ripple?, x?, z?, amplitude?, radius?` | `{"op":"ripple_emit"}` — ripple ring node; ring injected into the heightfield. Mutating. |
| `tide_set` | `water, tide_amp?, tide_phase?` | `{"op":"tide_set"}` — set tide; level now/high and overtop reported. Mutating. |
| `waterline_repair` | `water` | `{"op":"waterline_repair"}` — level back to target; offset before/after. Mutating. |
| `foam_repair` | `water` | `{"op":"foam_repair"}` — foam patches rebuilt to expectation; coverage before/after. Mutating. |
| `flow_repair` | `water` | `{"op":"flow_repair"}` — remove divergence source, restore missing kind current; divergence before/after. Mutating. |
| `water_calm` | `water, target_steepness?` | `{"op":"water_calm"}` — reduce amplitude under breaking steepness, damp sim heights/velocities, foam rebuilt. Mutating. |
| `water_sim_step` | `water, steps?, dt?, damping?, sim_nx?, sim_nz?` | `{"op":"water_sim_step"}` — integrate heightfield (CFL dt, oversize dt substepped, reflecting banks); energy/drift/foam before-after. Mutating. |
| `water_repair_pass` | `water` | `{"op":"water_repair_pass"}` — generate + waterline + flow + calm + tide clamp + foam; audit before/after. Mutating. |

**Architecture & hard-surface (v6 slice 6, agent-native)**

34 own-design ops (1090 → 1124). World scatter judged the
landscape and CAM judged printability; nothing judged whether a
building matched its intent. Declared buildings are scene state
(`architecture_buildings`, serialized; Scene layout changed —
clean rebuild on deploy) with a stated style model
(cottage/townhouse/warehouse/workshop/office_block/barn:
proportion targets, window ratio, floor height, room program).
Generation builds real box nodes for slabs, walls, roof, rooms,
openings and kit modules; openings are inset frames, not
boolean-cut holes. Daylight/ventilation/egress/span are stated
proxies, not simulation or code review.

| op | arguments | example |
|---|---|---|
| `building_list` | `` | `{"op":"building_list"}` — declared buildings census with style names. Read-only. |
| `building_inspect` | `building` | `{"op":"building_inspect"}` — summary, room/opening lists, intent, module size. Read-only. |
| `building_intent_report` | `building` | `{"op":"building_intent_report"}` — area/rooms/window-ratio/max-height vs declared intent, each met or named. Read-only. |
| `building_proportion_report` | `building` | `{"op":"building_proportion_report"}` — width/depth and height/width vs style targets, deviation fractions. Read-only. |
| `floor_plan_report` | `building` | `{"op":"floor_plan_report"}` — per-floor room area/coverage, overlaps and out-of-bounds rooms named. Read-only. |
| `room_program_report` | `building` | `{"op":"room_program_report"}` — style room program present vs missing purposes. Read-only. |
| `circulation_report` | `building` | `{"op":"circulation_report"}` — room-touch graph reachability from exterior doors; unreachable named. Read-only. |
| `egress_report` | `building` | `{"op":"egress_report"}` — exterior doors, worst room-to-door Manhattan distance (stated proxy). Read-only. |
| `opening_report` | `building` | `{"op":"opening_report"}` — doors/windows, window ratio vs target, narrow doors, out-of-wall openings. Read-only. |
| `daylight_report` | `building, samples?` | `{"op":"daylight_report"}` — glazed/floor per room times raycast visible-sky fraction (v7 slice 1, measured). Read-only. |
| `sky_visibility_report` | `building, samples?` | `{"op":"sky_visibility_report"}` — per-opening cosine-weighted visible-sky fraction, main blocker named. Read-only. |
| `sun_path_report` | `latitude_deg?, day_of_year?` | `{"op":"sun_path_report"}` — altitude/azimuth path, sunrise/sunset (stated astronomical model). Read-only. |
| `direct_sun_report` | `building, latitude_deg?, day_of_year?` | `{"op":"direct_sun_report"}` — per-window direct-sun hours, occlusion raycast every 15 solar minutes. Read-only. |
| `ventilation_proxy_report` | `building` | `{"op":"ventilation_proxy_report"}` — opposite-wall cross-ventilation, opening area/volume (stated proxy). Read-only. |
| `structural_grid_report` | `building` | `{"op":"structural_grid_report"}` — 3-module bay grid spans, columns placed, span verdict (stated proxy). Read-only. |
| `facade_rhythm_report` | `building` | `{"op":"facade_rhythm_report"}` — window spacing coefficient of variation per wall/floor. Read-only. |
| `interior_exterior_report` | `building` | `{"op":"interior_exterior_report"}` — orphan openings with no room behind them, interior coverage. Read-only. |
| `modular_kit_report` | `building` | `{"op":"modular_kit_report"}` — module kinds, worst/mean snap error, off-grid pieces named. Read-only. |
| `clearance_report` | `building` | `{"op":"clearance_report"}` — ceiling height, min room dimension, tight rooms named. Read-only. |
| `building_audit` | `building` | `{"op":"building_audit"}` — issue list: proportion, window ratio, no door, plan defects, unreachable, rhythm, off-grid, over-height. Read-only. |
| `building_gate` | `building` | `{"op":"building_gate"}` — pass/fail on audit issues with score. Read-only. |
| `building_declare` | `name, style, use?, roof?, position?, width?, depth?, floors?, floor_height?, seed?, module_size?, facade_jitter?, intent_*?` | `{"op":"building_declare"}` — declare building; unknown style/use/roof refuse by name. Mutating. |
| `building_remove` | `building` | `{"op":"building_remove"}` — remove building and all its nodes. Mutating. |
| `building_copy` | `building, new_name?, position?` | `{"op":"building_copy"}` — copy declared state and geometry. Mutating. |
| `building_generate` | `building` | `{"op":"building_generate"}` — build slab/wall/roof/room/opening nodes from intent; default program + facade rhythm. Mutating. |
| `building_intent_set` | `building, intent_area?, intent_rooms?, intent_window_ratio?, intent_max_height?` | `{"op":"building_intent_set"}` — set intent targets; returns intent report. Mutating. |
| `room_add` | `building, room, purpose?, floor?, x?, z?, w?, d?` | `{"op":"room_add"}` — add declared room; unknown purpose refuses. Mutating. |
| `room_remove` | `building, room` | `{"op":"room_remove"}` — remove room and node. Mutating. |
| `opening_add` | `building, opening?, kind?, wall?, room?, floor?, offset?, width?, height?, sill?` | `{"op":"opening_add"}` — add door/window; unknown kind/wall refuse. Mutating. |
| `opening_remove` | `building, opening` | `{"op":"opening_remove"}` — remove opening and node. Mutating. |
| `modular_kit_apply` | `building` | `{"op":"modular_kit_apply"}` — place snapped wall panels + grid columns; snap error before/after. Mutating. |
| `proportion_repair` | `building` | `{"op":"proportion_repair"}` — resize footprint to style width/depth at constant area, regenerate; ratio before/after. Mutating. |
| `circulation_repair` | `building` | `{"op":"circulation_repair"}` — restore exterior door and missing halls; unreachable before/after. Mutating. |
| `opening_repair` | `building` | `{"op":"opening_repair"}` — clamp openings into walls, add/remove windows to target ratio; ratio before/after. Mutating. |
| `facade_rhythm_repair` | `building` | `{"op":"facade_rhythm_repair"}` — respace windows evenly per wall/floor; spacing CV before/after. Mutating. |
| `building_rescale` | `building, factor` | `{"op":"building_rescale"}` — scale footprint/rooms/openings/modules; area before/after. Mutating. |
| `building_repair_pass` | `building` | `{"op":"building_repair_pass"}` — proportion + circulation + opening + rhythm + kit; audit before/after. Mutating. |

**Vegetation & organic growth (v6 slice 5, agent-native)**

34 own-design ops (1056 → 1090). Biome/scatter consistency judged
the world and grooming judged hair; nothing judged the plant
itself. Declared plants are scene state (`vegetation_plants`,
serialized; Scene layout changed — clean rebuild on deploy) with a
stated species model (oak/pine/birch/willow/palm/cactus/shrub/vine:
branch angle, phyllotaxis divergence, taper, water need, height
curve, allowed biomes, leaf type). Growth is a seeded recursive
branching rule producing real cylinder branch/root nodes and
leaf-cluster spheres — not a botanical simulation. Leaf counts and
leaf area are analytic estimates; seasonal leaf fraction is a
declared table per leaf type.

| op | arguments | example |
|---|---|---|
| `vegetation_list` | `` | `{"op":"vegetation_list"}` — declared plants census with species model names. Read-only. |
| `vegetation_inspect` | `plant` | `{"op":"vegetation_inspect"}` — plant summary, species model, expected height, leaf fraction/colour. Read-only. |
| `growth_model_report` | `plant` | `{"op":"growth_model_report"}` — height vs species age curve h=max*(1-exp(-rate*age)). Read-only. |
| `branch_structure_report` | `plant` | `{"op":"branch_structure_report"}` — branches by depth, terminals, dead, lengths, mean taper. Read-only. |
| `branch_angle_report` | `plant` | `{"op":"branch_angle_report"}` — mean/max branch-angle deviation vs species target, outliers named. Read-only. |
| `phyllotaxis_report` | `plant` | `{"op":"phyllotaxis_report"}` — sibling azimuth step vs species divergence (137.5 golden / 180 vine). Read-only. |
| `canopy_report` | `plant` | `{"op":"canopy_report"}` — canopy radius/area/volume estimate, estimated leaves, leaf-area index. Read-only. |
| `root_structure_report` | `plant` | `{"op":"root_structure_report"}` — root spread/depth/length, root:shoot ratio vs species target. Read-only. |
| `seasonal_state_report` | `plant` | `{"op":"seasonal_state_report"}` — season leaf fraction/colour, leaf nodes, consistency, full table. Read-only. |
| `plant_health_report` | `plant` | `{"op":"plant_health_report"}` — health verdict, wilt index from moisture vs water need, dead fraction. Read-only. |
| `growth_rate_report` | `plant` | `{"op":"growth_rate_report"}` — actual vs expected height, stunted/on_curve/overgrown, yearly growth. Read-only. |
| `biome_fit_report` | `plant` | `{"op":"biome_fit_report"}` — species biome allowed, moisture fit, fit score, plausible. Read-only. |
| `vegetation_spacing_report` | `plant` | `{"op":"vegetation_spacing_report"}` — neighbour distances, canopy gaps, overlaps. Read-only. |
| `light_competition_report` | `plant` | `{"op":"light_competition_report"}` — canopy-overlap shade estimate per rival, light_starved verdict. Read-only. |
| `pruning_need_report` | `plant` | `{"op":"pruning_need_report"}` — dead, overlong and crossing prune candidates named. Read-only. |
| `branch_crossing_report` | `plant` | `{"op":"branch_crossing_report"}` — non-adjacent segments closer than summed radii, pairs named. Read-only. |
| `vegetation_audit` | `plant` | `{"op":"vegetation_audit"}` — issue list: biome mismatch, wilt, dead excess, angle/phyllotaxis deviation, crossings, root imbalance. Read-only. |
| `vegetation_gate` | `plant, threshold` | `{"op":"vegetation_gate"}` — pass/fail on audit score with issues named. Read-only. |
| `vegetation_declare` | `name, species, biome, season, position, age_years, health, moisture, seed, angle_bias_deg?, phyllotaxis_bias_deg?` | `{"op":"vegetation_declare"}` — declare plant; unknown species/biome/season refuse by name, biome mismatch warns. Mutating. |
| `vegetation_remove` | `plant` | `{"op":"vegetation_remove"}` — remove plant and its branch/root/leaf nodes. Mutating. |
| `vegetation_copy` | `plant, new_name, offset` | `{"op":"vegetation_copy"}` — copy plant state and geometry at offset. Mutating. |
| `vegetation_grow` | `plant, grow_depth?, branching?, seed?` | `{"op":"vegetation_grow"}` — seeded recursive growth: real branch/root cylinders + leaf-cluster spheres. Mutating. |
| `vegetation_age_advance` | `plant, years` | `{"op":"vegetation_age_advance"}` — age forward; health moves with wilt, regrows on the height curve. Mutating. |
| `season_set` | `plant, season` | `{"op":"season_set"}` — set season; leaf counts/nodes follow declared leaf-fraction table. Mutating. |
| `moisture_set` | `plant, moisture` | `{"op":"moisture_set"}` — set moisture; wilt before/after. Mutating. |
| `vegetation_prune` | `plant, mode, branch?` | `{"op":"vegetation_prune"}` — prune dead|crossing|overlong|branch subtrees; before/after counts. Mutating. |
| `branch_angle_repair` | `plant` | `{"op":"branch_angle_repair"}` — rotate outlier branches to species angle; deviation before/after. Mutating. |
| `phyllotaxis_repair` | `plant` | `{"op":"phyllotaxis_repair"}` — rotate siblings to species divergence steps; deviation before/after. Mutating. |
| `canopy_thin` | `plant, factor` | `{"op":"canopy_thin"}` — scale leaf counts/clusters by factor; leaves before/after. Mutating. |
| `root_extend` | `plant, target_ratio?` | `{"op":"root_extend"}` — scale root spread to target root:shoot ratio; before/after. Mutating. |
| `vegetation_transplant` | `plant, biome, position` | `{"op":"vegetation_transplant"}` — move plant and biome; fit before/after. Mutating. |
| `vegetation_tend` | `plant` | `{"op":"vegetation_tend"}` — water to species optimum, health +0.25; wilt before/after. Mutating. |
| `vegetation_grove_plant` | `prefix, species, biome, count, radius, min_spacing, seed` | `{"op":"vegetation_grove_plant"}` — plant a spaced grove; biome-impossible grove refused, nothing planted. Mutating. |
| `vegetation_repair_pass` | `plant` | `{"op":"vegetation_repair_pass"}` — prune dead + angle/phyllotaxis repair + watering; audit before/after. Mutating. |
| `vegetation_light_report` | `plant, samples?, shade_threshold?, crowding_radius?` | `{"op":"vegetation_light_report"}` — v8 slice 2: measured visible-sky fraction per alive terminal (cosine-weighted golden-spiral hemisphere raycast vs real scene triangles, own plant excluded, other plants + geometry block, main blocker named) + measured crowding distance to nearest other-plant branch; mean/min sky, shaded/crowded counts. Samples clamp 16..1024, shade_threshold outside 0..1 refused. Read-only. |
| `vegetation_growth_step` | `plant, steps?, years_per_step?, samples?, shade_threshold?, crowding_radius?, crowding_threshold?, phototropism?, suppressed_leaf_loss?` | `{"op":"vegetation_growth_step"}` — v8 slice 2: terminals elongate by species height-curve base * light_factor (measured sky vs declared shade_tolerance) * space_factor (measured crowding), bend toward mean unblocked-ray direction, terminals below shade/crowding thresholds suppressed by name with declared leaf loss, leaf counts recomputed from new length * measured sky, age advances; before/after height/canopy/leaves/mean sky. Steps 1..50, years_per_step (0,50], thresholds/strengths 0..1 refused outside. Mutating. |
| `vegetation_grove_growth_step` | `steps?, years_per_step?, samples?, shade_threshold?, crowding_radius?, crowding_threshold?, phototropism?, suppressed_leaf_loss?` | `{"op":"vegetation_grove_growth_step"}` — v8 slice 2: growth step for every plant; all plants measured before any moves within a step (fair competition — plants shade/crowd each other), per-plant before/after + suppressed named. Refuses if no plants or any plant ungrown. Mutating. |

**Destruction & dynamics quality (v6 slice 4, agent-native)**

34 own-design ops (1022 → 1056). Nothing judged breakage before:
no material fracture model, no debris volume conservation, no
collapse-sequence validity. Declared destruction bodies are scene
state (`destruction_bodies`, serialized; Scene layout changed —
clean rebuild on deploy) bound to target nodes with a stated
material model (glass/ceramic/ice/stone/concrete/wood/metal:
toughness, density, expected cell-size spread). Fracture cells
are a deterministic seeded partition of the bounding volume —
volume fractions sum to 1 — not boolean-cut shard meshes.
Debris pieces are real cube nodes; settling is analytic ballistic
motion to the ground plane, not a contact solver.

| op | arguments | example |
|---|---|---|
| `destruction_body_list` | `` | `{"op":"destruction_body_list"}` — declared destruction bodies census. Read-only. |
| `destruction_body_inspect` | `body` | `{"op":"destruction_body_inspect"}` — body summary, material, target existence. Read-only. |
| `fracture_pattern_report` | `body` | `{"op":"fracture_pattern_report"}` — cell count, volume-frac sum/largest/smallest, cell CV vs material target, state counts. Read-only. |
| `damage_state_report` | `body` | `{"op":"damage_state_report"}` — pristine/damaged/failing/critical/collapsed + integrity + state fractions. Read-only. |
| `debris_budget_report` | `body, budget` | `{"op":"debris_budget_report"}` — piece count vs budget, detached vs debris volume, conservation error. Read-only. |
| `debris_coverage_report` | `body` | `{"op":"debris_coverage_report"}` — settled fraction, spread radius vs footprint. Read-only. |
| `structural_integrity_report` | `` | `{"op":"structural_integrity_report"}` — per-body load path to ground, carried load, unsupported count, sequence violations. Read-only. |
| `collapse_sequence_report` | `` | `{"op":"collapse_sequence_report"}` — ordered sequence + violations (collapses before its support) named. Read-only. |
| `collapse_prediction_report` | `` | `{"op":"collapse_prediction_report"}` — predicted order by integrity minus capped load stress (stated model). Read-only. |
| `impact_energy_report` | `body` | `{"op":"impact_energy_report"}` — absorbed energy vs toughness capacity, margin. Read-only. |
| `fracture_plausibility_report` | `body` | `{"op":"fracture_plausibility_report"}` — cell spread/count wrong for material named (metal shattering like glass, glass too few shards). Read-only. |
| `debris_velocity_report` | `body, speed_cap` | `{"op":"debris_velocity_report"}` — airborne, max speed vs cap, kinetic energy. Read-only. |
| `damage_history_report` | `body` | `{"op":"damage_history_report"}` — events with integrity before/after, dominant kind. Read-only. |
| `support_load_report` | `body` | `{"op":"support_load_report"}` — mass, carried load, load ratio, directly supported bodies. Read-only. |
| `destruction_audit` | `body?` | `{"op":"destruction_audit"}` — issue list: unconserved debris, airborne, implausible speed, no load path, sequence violation, missing debris nodes. Read-only. |
| `destruction_gate` | `min_integrity, max_airborne` | `{"op":"destruction_gate"}` — pass/fail with failures named. Read-only. |
| `reset_readiness_report` | `body` | `{"op":"reset_readiness_report"}` — detached vs present debris volume, missing volume, resettable. Read-only. |
| `dynamics_stability_report` | `body` | `{"op":"dynamics_stability_report"}` — settled/airborne, max speed, closest pair distance, measured OBB contact (penetration, pile height, supported fraction), stable verdict. Read-only. |
| `debris_contact_report` | `body?` | `{"op":"debris_contact_report"}` — measured PCA-OBB SAT contact of settled debris: contact count, penetrating pairs, max penetration, pile height, supported fraction, worst pair named. Read-only. |
| `destruction_body_declare` | `name, target, material, toughness?, density?, volume?, grounded, seed, supports` | `{"op":"destruction_body_declare"}` — declare material body on a target node; unknown material/target refuse by name. Mutating. |
| `destruction_body_remove` | `body` | `{"op":"destruction_body_remove"}` — remove body, debris and shard nodes. Mutating. |
| `destruction_body_copy` | `body, new_name` | `{"op":"destruction_body_copy"}` — copy cells/events/supports; debris not copied. Mutating. |
| `fracture_generate` | `body, cells?, energy, seed` | `{"op":"fracture_generate"}` — cut real power-diagram shard meshes from the target mesh (v7 slice 2); measured shard volumes sum to target volume. Mutating. |
| `shard_report` | `body` | `{"op":"shard_report"}` — shard count/faces, measured volume sum vs target mesh volume, conservation error, debris geometry kinds. Read-only. |
| `fracture_refine` | `body, splits` | `{"op":"fracture_refine"}` — split largest shard seeds, re-cut all shards; debris cleared, named. Mutating. |
| `damage_apply` | `body, kind, magnitude, at?` | `{"op":"damage_apply"}` — record event, integrity -= magnitude/capacity, crack nearest cells, detach when critical. Mutating. |
| `debris_spawn` | `body, speed` | `{"op":"debris_spawn"}` — detached cells' shard nodes become debris (cube fallback, labelled, for copied bodies); measured volume conserved. Mutating. |
| `debris_settle` | `body, gravity, iterations?, tolerance?` | `{"op":"debris_settle"}` — analytic ballistic settle, then contact resolution (PBD gravity + MTV projection) so piles stack without interpenetration. Mutating. |
| `debris_contact_resolve` | `body?, iterations?, tolerance?` | `{"op":"debris_contact_resolve"}` — resolve settled-debris contact: PBD gravity substeps with contact friction, Gauss-Seidel MTV projection split by inverse mass, support drop; before/after penetration and pile height. Positional only, no rotation. Mutating. |
| `debris_prune` | `body, budget` | `{"op":"debris_prune"}` — remove smallest debris pieces (and nodes) to budget. Mutating. |
| `support_link_add` | `body, support` | `{"op":"support_link_add"}` — add support link; self/unknown refuse by name. Mutating. |
| `support_link_remove` | `body, support` | `{"op":"support_link_remove"}` — remove support link. Mutating. |
| `collapse_sequence_set` | `order?` | `{"op":"collapse_sequence_set"}` — explicit order, or topo supporters-first ties by integrity; cycles refuse. Mutating. |
| `collapse_step` | `body?, speed, gravity` | `{"op":"collapse_step"}` — collapse next body: integrity 0, all cells detach, debris spawns and settles. Mutating. |
| `fracture_repair` | `body, fraction` | `{"op":"fracture_repair"}` — reattach detached (largest first), uncrack, shard debris returns home; before/after. Mutating. |
| `destruction_reset` | `body` | `{"op":"destruction_reset"}` — integrity 1, cells intact, shard debris home, events cleared. Mutating. |
| `destruction_repair_pass` | `speed, gravity` | `{"op":"destruction_repair_pass"}` — spawn missing debris, settle, re-sequence; audit before/after. Mutating. |

**Animation depth (v6 slice 1, agent-native)**

34 own-design ops (920 → 954). Existing animation (clips, easing,
drivers, NLA, retarget, rig_foot_slide, verify_anim_deep) authored
and checked curves; this slice judges the motion itself. Every op
samples the clip through the same evaluation apply_frame uses and
composes world positions through the hierarchy, so numbers describe
what plays. Spacing evenness is per-frame step-length CV
(even_spacing_robotic = metronome timing); arc deviation is distance
from the start-end chord; anticipation/follow-through are counter-
move/overshoot ratios against net displacement; foot contact is
world y within contact_threshold of ground_y and slide is horizontal
path length in contact (generic node tracks — rig_foot_slide remains
the rig root-shift repair); loop seam is position plus velocity
delta; retarget fidelity is sampled world deviation normalized by
source path length, missing nodes named. Repairs report before/after
measurements and refuse by name (key collapse, no L/R pair, no foot
node, existing clip without overwrite). No new scene state.

| op | arguments | example |
|---|---|---|
| `motion_quality_report` | `clip, loop_tolerance, jerk_tolerance` | `{"op":"motion_quality_report"}` — quality_score from sampled world motion; even-spacing/loop/jerk/no-arc findings named. Read-only. |
| `motion_arc_report` | `clip` | `{"op":"motion_arc_report"}` — path/chord/arc deviation/turn angles per node. Read-only. |
| `motion_spacing_report` | `clip` | `{"op":"motion_spacing_report"}` — per-frame step spacing, CV, even_spacing flag, head/mid/tail speed, ease ratio. Read-only. |
| `motion_velocity_report` | `clip` | `{"op":"motion_velocity_report"}` — speed mean/max/min/CV + peak frame, units/second. Read-only. |
| `motion_acceleration_report` | `clip` | `{"op":"motion_acceleration_report"}` — acceleration + jerk maxima. Read-only. |
| `motion_anticipation_report` | `clip` | `{"op":"motion_anticipation_report"}` — counter-move ratio in first quarter vs net displacement. Read-only. |
| `motion_followthrough_report` | `clip` | `{"op":"motion_followthrough_report"}` — overshoot ratio + settle frames. Read-only. |
| `foot_slide_report` | `clip, target, ground_y, contact_threshold` | `{"op":"foot_slide_report"}` — contact intervals + world slide distance/speed per foot node. Read-only. |
| `foot_contact_report` | `clip, target, ground_y, contact_threshold` | `{"op":"foot_contact_report"}` — contact fraction/duty factor, lift max, intervals. Read-only. |
| `loop_quality_report` | `clip, tolerance` | `{"op":"loop_quality_report"}` — loop position + velocity seam per node, seamless verdict. Read-only. |
| `loop_seam_report` | `clip` | `{"op":"loop_seam_report"}` — per-track first/last value delta. Read-only. |
| `retarget_fidelity_report` | `clip, target_clip` | `{"op":"retarget_fidelity_report"}` — sampled world deviation over common nodes normalized by source path; fidelity_score; missing named. Read-only. |
| `timing_chart_report` | `clip` | `{"op":"timing_chart_report"}` — key intervals/spacings CV, holds, even_spacing_robotic flag. Read-only. |
| `motion_hold_report` | `clip, speed_tolerance` | `{"op":"motion_hold_report"}` — still intervals per node. Read-only. |
| `motion_symmetry_report` | `clip` | `{"op":"motion_symmetry_report"}` — L/R pairs: phase lag (cross-correlation), amplitude ratio. Read-only; refuses no pair. |
| `motion_energy_report` | `clip` | `{"op":"motion_energy_report"}` — unit-mass kinetic proxy mean/peak/CV per node. Read-only. |
| `motion_compare` | `clip, other` | `{"op":"motion_compare"}` — sampled deviation + similarity_score between clips. Read-only. |
| `motion_audit` | `clip, thresholds` | `{"op":"motion_audit"}` — quality + foot slide + findings + clip census. Read-only. |
| `motion_gate` | `clip, min_score` | `{"op":"motion_gate"}` — pass/fail vs min_score with findings. Read-only. |
| `motion_smooth_repair` | `clip, target, window` | `{"op":"motion_smooth_repair"}` — moving-average bake, endpoints exact; quality before/after. Mutating. |
| `motion_arc_repair` | `clip, target, amount` | `{"op":"motion_arc_repair"}` — sinusoidal +Y lift baked into location tracks; arc before/after. Mutating. |
| `motion_spacing_repair` | `clip, ease` | `{"op":"motion_spacing_repair"}` — ease segments (default sine_inout) to break metronome spacing; before/after. Mutating. |
| `motion_anticipation_add` | `clip, target, amount, frames` | `{"op":"motion_anticipation_add"}` — shift keys later, insert counter-move key at start. Mutating. |
| `motion_followthrough_add` | `clip, target, amount, frames` | `{"op":"motion_followthrough_add"}` — append overshoot + settle keys. Mutating. |
| `foot_slide_repair` | `clip, target, ground_y, contact_threshold` | `{"op":"foot_slide_repair"}` — pin location x/z across contact intervals; slide re-measured. Mutating. |
| `loop_repair` | `clip, blend_frames` | `{"op":"loop_repair"}` — smoothstep delta subtraction over last frames; final equals first exactly. Mutating. |
| `motion_retarget_apply` | `clip, new_name, map, scale, overwrite` | `{"op":"motion_retarget_apply"}` — rename tracks through map (unmapped dropped+named), scale location, fidelity measured. Mutating. |
| `timing_retime` | `clip, factor` | `{"op":"timing_retime"}` — scale key frames; refuses key collapse. Mutating. |
| `motion_hold_add` | `clip, target, frame, hold_frames` | `{"op":"motion_hold_add"}` — insert held pose, later keys shift. Mutating. |
| `motion_ease_apply` | `clip, target, ease` | `{"op":"motion_ease_apply"}` — set easing on segments (none allowed). Mutating. |
| `motion_key_reduce` | `clip, tolerance` | `{"op":"motion_key_reduce"}` — greedy key removal within sampled deviation tolerance. Mutating. |
| `motion_bake_sampled` | `clip, new_name, step, overwrite` | `{"op":"motion_bake_sampled"}` — bake sampled keys into a new clip. Mutating. |
| `motion_mirror_clip` | `clip, new_name, overwrite` | `{"op":"motion_mirror_clip"}` — L/R swap, location x and rotation y/z negated. Mutating. |
| `motion_repair_pass` | `clip, fix_loop, fix_spacing` | `{"op":"motion_repair_pass"}` — foot-slide + loop + spacing repairs as findings require; before/after. Mutating. |


**Rigging domain (v7 slice 5, agent-native)**

17 own-design ops (1278 → 1295), first audit-domain slice: the Blender gap audit's rigging & animation domain filled with native instruments, not Blender's tools. Constraint calibration/stack health, pose-vs-rest and pose commitment with drift proof, IK reachability/singularity, sampled bone paths, breakdown synthesis, coverage by measured use, constraint/pose transfer with measured deltas, stretch ratios, composed audit/repair. Euler interpolation linear in degrees, stated. No new scene state.

| op | arguments | example |
|---|---|---|
| `constraint_offset_report` | `constraint, tolerance` | `{"op":"constraint_offset_report"}` — measured target-vs-source world offset; calibration error on driven channels. Read-only. |
| `constraint_stack_report` | `` | `{"op":"constraint_stack_report"}` — dangling/duplicate/conflicting/bad-weight constraints named. Read-only. |
| `constraint_stack_repair` | `` | `{"op":"constraint_stack_repair"}` — remove dangling+duplicate, clamp weights; conflicts named not removed. Mutating. |
| `pose_delta_report` | `threshold_deg` | `{"op":"pose_delta_report"}` — pose vs rest magnitudes per bone. Read-only. |
| `pose_commit_rest` | `target` | `{"op":"pose_commit_rest"}` — bake pose into rest, world drift re-measured, inv-bind recomputed. Mutating. |
| `ik_reach_report` | `target, at` | `{"op":"ik_reach_report"}` — two-bone reachability, headroom, required bend (law of cosines). Read-only. |
| `ik_chain_audit` | `straight_threshold_deg` | `{"op":"ik_chain_audit"}` — Hand/Foot chains: extension, bend, near-straight singularity. Read-only. |
| `bone_path_report` | `target, clip` | `{"op":"bone_path_report"}` — sampled world path length/speed/turn/bbox. Read-only. |
| `bone_path_compare` | `target, clip_a, clip_b` | `{"op":"bone_path_compare"}` — per-frame path deviation RMS/max. Read-only. |
| `breakdown_pose_synthesize` | `clip, frame, weight` | `{"op":"breakdown_pose_synthesize"}` — key interpolated breakdown pose between bracketing keys. Mutating. |
| `bone_coverage_report` | `` | `{"op":"bone_coverage_report"}` — bones organized by measured use; idle named. Read-only. |
| `constraint_transfer` | `from, to` | `{"op":"constraint_transfer"}` — copy constraints bone-to-bone, duplicates skipped+named. Mutating. |
| `pose_snapshot_compare` | `clip, frame` | `{"op":"pose_snapshot_compare"}` — current pose vs sampled clip pose delta RMS/max. Read-only. |
| `pose_transfer` | `clip, frame, weight` | `{"op":"pose_transfer"}` — blend pose toward clip frame; delta before/after. Mutating. |
| `bone_stretch_report` | `limit` | `{"op":"bone_stretch_report"}` — live/rest segment length ratios, over-limit named. Read-only. |
| `rig_domain_audit` | `` | `{"op":"rig_domain_audit"}` — composed stack+chains+stretch+coverage+calibration issues+score. Read-only. |
| `rig_domain_repair_pass` | `` | `{"op":"rig_domain_repair_pass"}` — mechanically-safe repairs only; remaining issues named. Mutating. |

**Rigging round 2 (v8 slice 5, agent-native)**

16 own-design ops (1466 → 1482), second pass over the re-audit's rigging domain (23 strong+possible left, largest pool): the v7 instruments deepened, not duplicated. Inverse-correction, IK add/clear, motion-path state, stretch/limit reset and copy/paste/clear/collection CRUD candidates name state Kilnz does not carry or verbs already struck — recorded in TODO.md; the measurable territory is constraint residual/influence/dependency/bake, inverse-bind staleness, empirical IK verification, axis/hierarchy/symmetry measurement, whole-rig motion census and pose ranges, control staleness, stretch repair, composed audit. Simulations run on scene copies; no new scene state.

| op | arguments | example |
|---|---|---|
| `constraint_residual_report` | `constraint, tolerance` | `{"op":"constraint_residual_report"}` — measured driven-channel error before/after the real evaluator on a scene copy; partial weights/later source moves leave residual, named. Read-only. |
| `constraint_dependency_audit` | `` | `{"op":"constraint_dependency_audit"}` — self/feedback (source descendant)/mutual/cycle constraint dependencies named; ancestor sources counted, not judged. Read-only. |
| `constraint_influence_report` | `epsilon` | `{"op":"constraint_influence_report"}` — each constraint applied alone on a copy; origin+rotation influence measured, inert (zero-weight/already-satisfied) named. Read-only. |
| `rest_bind_audit` | `tolerance` | `{"op":"rest_bind_audit"}` — stored inv_bind vs inverse(rest), palette rest*inv_bind vs identity, joint_positions vs rest origins; stale joints named. Read-only. |
| `ik_solve_verify` | `target, at` | `{"op":"ik_solve_verify"}` — real two-bone IK solver on a scene copy: tip error, segment-length preservation, bend before/after; scene untouched. Read-only. |
| `bone_axis_report` | `threshold_deg` | `{"op":"bone_axis_report"}` — child-offset direction vs nearest signed local axis (roll convention), rest rotation delta vs parent, non-unit scale named. Read-only. |
| `pose_symmetry_report` | `tolerance_deg` | `{"op":"pose_symmetry_report"}` — .L/.R pose asymmetry under the mirror convention (rotation x,-y,-z; location -x,y,z); unpaired named. Read-only. |
| `bone_hierarchy_report` | `` | `{"op":"bone_hierarchy_report"}` — bone tree roots/depth histogram/longest chain/branching/leaves, parent cycles and duplicate names. Read-only. |
| `bone_motion_census` | `clip, still_threshold` | `{"op":"bone_motion_census"}` — every bone sampled over a clip: path length, mean/max speed, still bones, total path, stated energy proxy. Read-only. |
| `pose_range_report` | `clip, limit_deg` | `{"op":"pose_range_report"}` — per-bone sampled pose rotation/location ranges, worst magnitude and frame vs declared limit. Read-only. |
| `control_rig_audit` | `tolerance` | `{"op":"control_rig_audit"}` — CTRL_<bone> orphan controls named; offset distance/rotation vs live bone measured (IK offset may be intentional). Read-only. |
| `rig_round2_audit` | `` | `{"op":"rig_round2_audit"}` — composed stack+dependency+residual+influence+bind+symmetry+hierarchy+controls+stretch issues+score. Read-only. |
| `constraint_bake_pass` | `constraint` | `{"op":"constraint_bake_pass"}` — evaluate constraints onto pose then remove them; bake move and removal drift measured, unapplied kept+named. Mutating. |
| `rest_bind_repair` | `tolerance` | `{"op":"rest_bind_repair"}` — inv_bind := inverse(rest), joint_positions := rest origins, arrays resized; stale/deviation before/after. Mutating. |
| `pose_symmetry_repair` | `source, tolerance_deg` | `{"op":"pose_symmetry_repair"}` — mirror declared source side (left/right/average) onto .L/.R pairs; asymmetry re-measured after. Mutating. |
| `bone_stretch_repair` | `limit, target` | `{"op":"bone_stretch_repair"}` — clear child pose_loc on over-limit segments; worst ratio/over-limit count before/after. Mutating. |

**Physics & simulation caches domain (v7 slice 6, agent-native)**

16 own-design ops (1295 → 1311), second audit-domain slice: the Blender gap audit's physics & simulation caches domain filled with native instruments, not Blender's tools. Hash-chained caches over the real solvers (debris piece origins, water heightfield, cloth vertices; FNV-1a over 1e-6-quantized values), source-fingerprint staleness, integrity/replay verification, frame diffing, memory budget, truncate-or-rebake repair; mass properties measured from the real mesh; momentum/energy with stated models. Scene layout changed (sim_caches).

| op | arguments | example |
|---|---|---|
| `sim_cache_list` | `` | `{"op":"sim_cache_list"}` — all caches: frames/bytes/integrity/staleness. Read-only. |
| `sim_cache_inspect` | `cache` | `{"op":"sim_cache_inspect"}` — one cache: span, energy ends, model. Read-only. |
| `sim_cache_integrity_report` | `cache` | `{"op":"sim_cache_integrity_report"}` — hash-chain/width/time/NaN scan, first bad frame named. Read-only. |
| `sim_cache_staleness_report` | `cache` | `{"op":"sim_cache_staleness_report"}` — live source fingerprint vs bake; stale measured. Read-only. |
| `sim_cache_frame_report` | `cache, frame` | `{"op":"sim_cache_frame_report"}` — frame stats + delta vs previous frame. Read-only. |
| `sim_cache_compare` | `cache, other, tolerance` | `{"op":"sim_cache_compare"}` — frame-aligned RMS/max, first divergent frame. Read-only. |
| `sim_cache_replay_verify` | `cache` | `{"op":"sim_cache_replay_verify"}` — chain + fingerprint + live re-capture drift. Read-only. |
| `solver_state_audit` | `` | `{"op":"solver_state_audit"}` — debris/water/cloth solver issues named. Read-only. |
| `mass_property_report` | `target, density` | `{"op":"mass_property_report"}` — tetra volume/centroid x declared density; box inertia stated. Read-only. |
| `momentum_energy_report` | `body` | `{"op":"momentum_energy_report"}` — debris KE/PE/momentum; settled PE-only named. Read-only. |
| `sim_budget_report` | `budget_bytes` | `{"op":"sim_budget_report"}` — cache bytes by kind, largest, headroom. Read-only. |
| `physics_domain_audit` | `` | `{"op":"physics_domain_audit"}` — caches + solver state composed issues. Read-only. |
| `sim_cache_bake` | `kind, source, name, frames, dt` | `{"op":"sim_cache_bake"}` — capture solver state hash-chained; water steps, debris/cloth pre/post. Mutating. |
| `sim_cache_repair` | `cache, mode` | `{"op":"sim_cache_repair"}` — auto|truncate|rebake with before/after. Mutating. |
| `sim_cache_prune` | `budget_bytes` | `{"op":"sim_cache_prune"}` — evict oldest caches to fit budget. Mutating. |
| `physics_domain_repair_pass` | `` | `{"op":"physics_domain_repair_pass"}` — resolve penetration, repair caches; before/after issues. Mutating. |

**Physics & simulation caches round 2 (v8 slice 9, agent-native)**

8 own-design ops deepening v7 slice 6: bake/free/add/remove/toggle verbs stay struck (sim_cache_bake/prune own them; fluid guides/noise and dynamic-paint output layers have no Kilnz state to toggle — absence is measured, not invented); the territory is bake completeness, storage cost, determinism, temporal behaviour, fluid stage state, paint layer health and rigid-body keyframe baking.

| op | arguments | example |
|---|---|---|
| `sim_cache_coverage_report` | `cache, expected_frames, expected_duration` | `{"op":"sim_cache_coverage_report"}` — frames vs declared expectation, time gaps and missing-frame estimate. Read-only. |
| `sim_cache_storage_estimate` | `cache, target_frames` | `{"op":"sim_cache_storage_estimate"}` — measured bytes/frame projected, delta-zero fraction, stated delta-bitmap estimate. Read-only. |
| `sim_cache_determinism_report` | `cache` or `kind, source, frames, dt` | `{"op":"sim_cache_determinism_report"}` — same live state baked twice on scene copies, hash-chain identity, scene untouched. Read-only. |
| `sim_cache_temporal_report` | `cache, settle_tolerance` | `{"op":"sim_cache_temporal_report"}` — interval RMS/max, max jump frame, energy slope, momentum drift, settled-from frame. Read-only. |
| `fluid_stage_audit` | `water` | `{"op":"fluid_stage_audit"}` — data/mesh/guides(absent, named)/noise-proxy/cache stages per water body with issues. Read-only. |
| `dynamic_paint_audit` | `target, layer, gradient_threshold` | `{"op":"dynamic_paint_audit"}` — 3-component vertex/corner layers: gamut, gradient, seam discontinuity. Read-only. |
| `physics_round2_audit` | `jump_factor` | `{"op":"physics_round2_audit"}` — duplicate/stale/corrupt/gap/jump/fluid issues + invalidation plan + reclaimable bytes. Read-only. |
| `rigidbody_keyframe_bake_solve` | `cache, clip, fps, replace` | `{"op":"rigidbody_keyframe_bake_solve"}` — debris cache to one location track per piece, deviation/step/live-rest measured. Mutating. |

**Mesh editing domain (v7 slice 7, agent-native)**

18 own-design ops (1311 → 1329), third audit-domain slice: the Blender gap audit's mesh editing domain filled with native instruments, not Blender's tools. A named measured attribute layer (vertex/face/corner domains, serialized) declared from measured sources, converted between domains with measured roundtrip loss, audited for staleness/non-finite values and repaired; topology census (Euler characteristic, components, boundary/nonmanifold/winding, genus only when honestly computable); valence, face quality, edge length, island, symmetry, dihedral and normal-deviation measurement; quad pairing measured and reconstructed only above a quality gate; vertices split only across measured sharp edges; composed domain audit/repair. Primitives, modal edit verbs and mascot meshes struck as rebranding/padding (TODO.md). Mesh layout changed (Mesh::attributes).

| op | arguments | example |
|---|---|---|
| `mesh_attribute_list` | `target` | `{"op":"mesh_attribute_list","target":"Cube"}` — named layers + built-in corner/skin/shape data with staleness. Read-only. |
| `mesh_attribute_report` | `target, attribute` | `{"op":"mesh_attribute_report","target":"Cube","attribute":"curv"}` — stats per component, stale/nonfinite/constant, healthy verdict. Read-only. |
| `mesh_topology_census` | `target` | `{"op":"mesh_topology_census","target":"Cube"}` — V/E/F, Euler characteristic, components, boundary/nonmanifold/winding, genus or named refusal. Read-only. |
| `mesh_valence_report` | `target` | `{"op":"mesh_valence_report","target":"Cube"}` — valence histogram, extraordinary counts vs stated quad/tri ideals. Read-only. |
| `mesh_face_quality_report` | `target` | `{"op":"mesh_face_quality_report","target":"Cube"}` — area/aspect/min-angle/planarity distributions, worst face named. Read-only. |
| `mesh_edge_length_report` | `target` | `{"op":"mesh_edge_length_report","target":"Cube"}` — edge length stats, shortest/longest edges named. Read-only. |
| `mesh_island_report` | `target` | `{"op":"mesh_island_report","target":"Cube"}` — per-component verts/faces/area/signed volume/bounds. Read-only. |
| `mesh_symmetry_report` | `target, axis, plane, tolerance` | `{"op":"mesh_symmetry_report","target":"Cube","axis":"x"}` — matched fraction and mirror deviation within declared tolerance. Read-only. |
| `mesh_dihedral_report` | `target` | `{"op":"mesh_dihedral_report","target":"Cube"}` — dihedral angle distribution, convex/concave/flat counts, sharpest edge. Read-only. |
| `mesh_normal_deviation_report` | `target` | `{"op":"mesh_normal_deviation_report","target":"Cube"}` — authored corner normals vs face/vertex normals, split-normal vertices. Read-only. |
| `mesh_quad_pairing_report` | `target` | `{"op":"mesh_quad_pairing_report","target":"Cube"}` — convex tri-pair candidates, disjoint count, stated quality formula. Read-only. |
| `mesh_domain_audit` | `target` | `{"op":"mesh_domain_audit","target":"Cube"}` — composed issues over census/quality/dihedral/normals/quads/attributes. Read-only. |
| `mesh_attribute_declare` | `target, attribute, source, value, values, domain, components, replace` | `{"op":"mesh_attribute_declare","target":"Cube","attribute":"curv","source":"curvature"}` — declare a measured layer (height/radius/valence/curvature/constant/position/face_area/face_aspect/values). Mutating. |
| `mesh_attribute_convert_domain` | `target, attribute, to` | `{"op":"mesh_attribute_convert_domain","target":"Cube","attribute":"curv","to":"face"}` — convert vertex/face/corner with measured roundtrip loss. Mutating. |
| `mesh_attribute_repair` | `target, attribute, normalize` | `{"op":"mesh_attribute_repair","target":"Cube"}` — resize stale layers (finite-mean fill), fix non-finite, optional normalize. Mutating. |
| `mesh_quad_reconstruct` | `target, min_quality` | `{"op":"mesh_quad_reconstruct","target":"Cube","min_quality":0.7}` — merge disjoint convex pairs above the gate; refuses to force bad quads. Mutating. |
| `mesh_sharp_edge_split` | `target, angle_deg` | `{"op":"mesh_sharp_edge_split","target":"Cube","angle_deg":30}` — duplicate vertices only across measured sharp edges. Mutating. |
| `mesh_domain_repair_pass` | `target` | `{"op":"mesh_domain_repair_pass","target":"Cube"}` — attribute repair, isolated-vertex removal, degenerate-face drop; before/after issues. Mutating. |

**Mesh editing round 2 (v8 slice 9, agent-native)**

8 own-design ops deepening v7 slice 7: primitive/triangulate/remove-doubles verbs stay struck (create/triangulate/weld exist, monkey is a mascot); the territory is corner-colour reversal, split-normal health/repair, knife-projection crossings, rip/seam state, duplicates judged before welding and circularize deviation.

| op | arguments | example |
|---|---|---|
| `mesh_corner_colour_audit` | `target, attribute` | `{"op":"mesh_corner_colour_audit","target":"Cube"}` — corner colour gamut/variance and reversal deviation (0 = reversing changes nothing). Read-only. |
| `mesh_split_normal_audit` | `target` | `{"op":"mesh_split_normal_audit","target":"Cube"}` — authored/zero/nonunit corner normals, angle buckets, split vertices. Read-only. |
| `mesh_knife_projection_audit` | `target, cutter, axis` | `{"op":"mesh_knife_projection_audit","target":"Cube","cutter":"Cutter"}` — cutter outline projected onto target triangles, crossings counted, no cut performed. Read-only. |
| `mesh_rip_seam_audit` | `target` | `{"op":"mesh_rip_seam_audit","target":"Cube"}` — stored UV seams vs live edges, boundary/nonmanifold/coincident duplicates. Read-only. |
| `mesh_duplicate_vertex_audit` | `target, tolerance` | `{"op":"mesh_duplicate_vertex_audit","target":"Cube"}` — duplicate clusters, weld-degenerate faces, attribute disagreement, weld_safe. Read-only. |
| `mesh_circularize_deviation_report` | `target, axis, center, target_radius` | `{"op":"mesh_circularize_deviation_report","target":"Cube"}` — radial deviation, angular coverage/gap, thickness. Read-only. |
| `mesh_round2_audit` | `target` | `{"op":"mesh_round2_audit","target":"Cube"}` — composed duplicate/seam/split-normal/corner-colour issues + score. Read-only. |
| `mesh_split_normal_repair_solve` | `target, threshold_deg` | `{"op":"mesh_split_normal_repair_solve","target":"Cube"}` — author face normals, replace zero/non-finite, clear splits within threshold of smooth, renormalize; before/after. Mutating. |

**Curves/text/metaballs domain (v7 slice 8, agent-native)**

16 own-design ops (1329 → 1345), fourth audit-domain slice: the Blender gap audit's curves/text/metaballs/volumes/clouds domain filled with native instruments, not Blender's tools. Curvature/cusp, knot continuity, self-intersection and parameterization measured on dense samples of the exact NURBS evaluation; tube radius audited against measured radius of curvature; resample/fair/join with measured deviation and gap (bad joins refused); text layout/fit probed from the real font without adding a node; metaball topology/blend measured on the analytic field, threshold solved to a declared volume; cloud extinction integrated; composed domain audit/repair. Drawing gestures, selection/modal verbs and CRUD struck as rebranding/padding (TODO.md). No scene layout change.

| op | arguments | example |
|---|---|---|
| `curve_curvature_report` | `curve, samples` | `{"op":"curve_curvature_report"}` — circumcircle curvature/cusps/turn on dense samples. Read-only. |
| `curve_continuity_report` | `curve` | `{"op":"curve_continuity_report"}` — knot multiplicity continuity bound + measured tangent jumps, seam jump. Read-only. |
| `curve_self_intersection_report` | `curve, samples, tolerance` | `{"op":"curve_self_intersection_report"}` — nonadjacent segment distance, crossings at declared tolerance. Read-only. |
| `curve_parameterization_report` | `curve, samples` | `{"op":"curve_parameterization_report"}` — equal-parameter step uniformity, control-polygon overstatement. Read-only. |
| `curve_tube_audit` | `curve, radius, samples` | `{"op":"curve_tube_audit"}` — tube radius vs measured min radius of curvature, predicted volume/area. Read-only. |
| `loft_audit_report` | `profiles, samples?, nu?, nv?, twist_tol_deg?` | `{"op":"loft_audit_report","profiles":["P0","P1"]}` — v8 slice 4 (#579/#580): measured deviation through declared (offset) profiles, centres/off-axis offsets, correspondence twist + best cyclic shift, orientation, tessellation self-intersection, bbox/volume; defects named, verdict pass/fail. Read-only. |
| `loft_repair_pass` | `name, profiles, samples?, nu?, nv?, twist_tol_deg?` | `{"op":"loft_repair_pass","name":"Fixed","profiles":["P0","P1"]}` — repairs twisted/reversed correspondence by geometry-preserving cyclic shift/reversal (measured before/after twist/self-intersection), builds surface + solid + mesh node; scene untouched on refusal. |
| `tube_sweep_solve` | `name, curve, radius, radius_end?, sides?, stations?, allow_self_intersection?` | `{"op":"tube_sweep_solve","name":"Tube","curve":"Path","radius":0.1}` — capped constant/tapered tube along a curve at arc-length stations, parallel-transport frames; measured radius/frame twist, volume/area vs analytic; radius >= min radius of curvature refused unless allowed. |
| `text_layout_report` | `text, font, size, depth` | `{"op":"text_layout_report"}` — real font layout probe: advance/cap/missing/watertight, nothing added. Read-only. |
| `text_fit_report` | `text, font, size, box_width, box_height` | `{"op":"text_fit_report"}` — fit scale/size and overflow against a declared box. Read-only. |
| `metaball_topology_report` | `set, resolution` | `{"op":"metaball_topology_report"}` — grid volume/components/centroid of the threshold surface. Read-only. |
| `metaball_blend_report` | `set` | `{"op":"metaball_blend_report"}` — pairwise saddle field along centre segments; bridges vs separate. Read-only. |
| `cloud_mass_report` | `cloud, grid` | `{"op":"cloud_mass_report"}` — grid-integrated extinction, peak, extinction-weighted centroid, coverage. Read-only. |
| `curve_domain_audit` | `` | `{"op":"curve_domain_audit"}` — composed issues: curve cusps/validity, metaball components, empty clouds. Read-only. |
| `curve_resample` | `curve, points, name_out` | `{"op":"curve_resample"}` — degree-1 curve through arc-length-uniform points, deviation measured. Mutating. |
| `curve_fair` | `curve, iterations, strength` | `{"op":"curve_fair"}` — Laplacian control-point fairing, curvature/deviation before-after. Mutating. |
| `curve_endpoint_join` | `curve, other, tolerance, points, name_out` | `{"op":"curve_endpoint_join"}` — gap/tangent-measured join; refused beyond declared tolerance. Mutating. |
| `metaball_threshold_solve` | `set, target_volume, resolution, apply` | `{"op":"metaball_threshold_solve"}` — bisect threshold to a declared grid-measured volume. Mutating. |
| `curve_domain_repair_pass` | `` | `{"op":"curve_domain_repair_pass"}` — fair cusped curves, lower empty-surface thresholds; before/after issues. Mutating. |

**Objects & transforms domain (v7 slice 9, agent-native)**

18 own-design ops (1345 → 1363), fifth audit-domain slice: the Blender gap audit's largest domain (objects & transforms, 105 real gaps) filled with native instruments, not Blender's tools. Transform health/hierarchy measure scale defects, world shear, mirroring and parent cycles (which `parent` accepts; composition here is cycle-safe); bounds/overlap/placement measure real-vertex world AABBs against declared ground/bounds/gap; origin offset, instance sharing (shared-mesh hazard named), transform distance, subtree mass and naming are measured; repairs preserve the world matrix or prove invariance — reparent, mirror normalization, ground snap, bounds alignment, distribution, unsharing, composed audit/repair. Collection/view-layer toggles, add-a-thing verbs and modal gestures struck as rebranding/padding (TODO.md). No scene layout change.

| op | arguments | example |
|---|---|---|
| `transform_health_report` | `target` | `{"op":"transform_health_report"}` — zero/negative/non-uniform scale, world shear, mirroring, cycles per node. Read-only. |
| `hierarchy_report` | `` | `{"op":"hierarchy_report"}` — roots/leaves/depth, cycles, dangling parents, duplicate names/ids, invalid refs. Read-only. |
| `world_bounds_report` | `target, scope` | `{"op":"world_bounds_report"}` — real-vertex world AABB, center/size/diagonal, world origins. Read-only. |
| `object_overlap_report` | `target` | `{"op":"object_overlap_report"}` — pairwise AABB overlap volume/IoU/containment/gap. Read-only. |
| `origin_offset_report` | `target` | `{"op":"origin_offset_report"}` — vertex/bbox/volume centroid vs pivot, normalized offset. Read-only. |
| `instance_sharing_report` | `` | `{"op":"instance_sharing_report"}` — shared mesh/material users, exact-duplicate geometry, unreferenced data. Read-only. |
| `transform_distance_report` | `target, other` | `{"op":"transform_distance_report"}` — origin delta/distance, rotation angle, scale ratio, bounds gap. Read-only. |
| `placement_audit` | `ground_y, tolerance, min_gap, bounds_min, bounds_max` | `{"op":"placement_audit"}` — floating/sunk/overlap/out-of-bounds vs declared placement. Read-only. |
| `subtree_mass_report` | `target, scope, density` | `{"op":"subtree_mass_report"}` — signed-volume mass, world area, mass centroid; open meshes flagged. Read-only. |
| `naming_audit` | `` | `{"op":"naming_audit"}` — duplicate/blank/case-folded names, spaces/non-ASCII/length census. Read-only. |
| `object_domain_audit` | `ground_y, tolerance` | `{"op":"object_domain_audit"}` — composed health/hierarchy/sharing/placement issues. Read-only. |
| `reparent_preserve_world` | `target, parent, tolerance` | `{"op":"reparent_preserve_world"}` — reparent keeping world matrix; shear/cycle refused by residual. Mutating. |
| `transform_mirror_normalize` | `target` | `{"op":"transform_mirror_normalize"}` — bake negative scale into geometry, world-invariance proof; shared refused. Mutating. |
| `object_ground_snap` | `target, ground_y, subtree` | `{"op":"object_ground_snap"}` — move subtree so bounds rest on declared ground; gap before/after. Mutating. |
| `object_align_bounds` | `target, reference, axis, mode` | `{"op":"object_align_bounds"}` — align bounds min/center/max to reference; residual measured. Mutating. |
| `object_distribute` | `targets, axis` | `{"op":"object_distribute"}` — even center spacing between extremes; spacing std before/after. Mutating. |
| `mesh_unshare` | `target` | `{"op":"mesh_unshare"}` — copy shared mesh to single-user; users before/after. Mutating. |
| `object_domain_repair_pass` | `ground_snap, ground_y` | `{"op":"object_domain_repair_pass"}` — break cycles, clear dangling/invalid refs, rename duplicates, normalize mirrors. Mutating. |

**Animation depth domain (v7 slice 11, agent-native)**

15 own-design ops (1378 → 1393), seventh audit-domain slice: the Blender gap audit's animation-depth domain (73 real gaps, 12 in the top-200) filled with native instruments, not Blender's tools. Kilnz already had clips/drivers/NLA, anim_bake and the v6 motion-quality family; this slice judges the stored animation data itself — clip census and track-key audit (duplicate tracks/keys, unsorted keys, empty tracks, missing nodes, non-finite values), timing census, extrapolation measured by sampling outside the key range (evaluation clamps), driver-graph audit with clamp saturation measured over the timeline, NLA stack audit, channel coverage against the scene; repairs are structural key clean (not deviation reduction — motion_key_reduce owns that), track transfer and clip merge with conflicts named, declared-envelope keying (no audio decoded), NLA strip and driver repair (disable, not delete), composed domain audit/repair. Clipboard/selection/panel CRUD, handle gestures, keying-set and NLA editor verbs, f-modifier stack CRUD struck as rebranding or already covered (TODO.md). No scene layout change.

| op | arguments | example |
|---|---|---|
| `clip_census_report` | `clip` | `{"op":"clip_census_report","clip":"Walk"}` — tracks/keys/nodes/channels/interp census plus structural defects (empty/duplicate tracks, duplicate/unsorted keys, missing nodes, non-finite). Read-only. |
| `track_key_audit` | `clip, node` | `{"op":"track_key_audit","clip":"Walk"}` — per-track keys, duplicate/non-finite counts, constant tracks, max gap and value step. Read-only. |
| `clip_timing_report` | `clip` | `{"op":"clip_timing_report","clip":"Walk"}` — span, duration at declared fps, keyed-frame coverage, keys/second, longest unkeyed run and hold. Read-only. |
| `clip_extrapolation_report` | `clip, probe_frames` | `{"op":"clip_extrapolation_report","clip":"Walk"}` — samples before/after the key range and measures deviation from the end poses; clamped hold proven, not assumed. Read-only. |
| `driver_graph_audit` | `start, end` | `{"op":"driver_graph_audit"}` — missing source/target nodes, dependency cycles, clamp saturation measured over the frame range. Read-only. |
| `nla_stack_audit` | `frame` | `{"op":"nla_stack_audit"}` — missing clips, weight/repeat range, fades vs strip length, overlaps, influence at a frame. Read-only. |
| `clip_coverage_report` | `clip` | `{"op":"clip_coverage_report","clip":"Walk"}` — covered nodes/channels, animated-but-missing nodes, unanimated scene nodes, coverage fraction. Read-only. |
| `anim_domain_audit` | `` | `{"op":"anim_domain_audit"}` — every clip/driver/strip: defects, unreferenced clips named, composed healthy verdict. Read-only. |
| `clip_key_clean` | `clip` | `{"op":"clip_key_clean","clip":"Walk"}` — sort keys, drop duplicate frames (last wins, as evaluation does), drop empty tracks, merge duplicate node+channel tracks; before/after defects. Mutating. |
| `clip_track_transfer` | `from, to, node, channel, rename_node, replace` | `{"op":"clip_track_transfer","from":"Walk","to":"Run","node":"Hips"}` — copy a node's tracks between clips; existing tracks skipped and named unless replace. Mutating. |
| `clip_merge` | `from, to, replace` | `{"op":"clip_merge","from":"Wave","to":"Walk"}` — merge all tracks; conflicts skipped and named unless replace. Mutating. |
| `clip_envelope_key` | `clip, node, channel, axis, samples, start, step, scale, offset` | `{"op":"clip_envelope_key","clip":"Walk","node":"Box","samples":[0,0.5,1,0.5]}` — declared numeric envelope becomes measured keys on one axis (peak/mean reported); no audio decoded. Mutating. |
| `nla_strip_repair` | `` | `{"op":"nla_strip_repair"}` — drop strips naming missing clips, clamp weights, fix repeats, scale fades to strip length. Mutating. |
| `driver_repair` | `` | `{"op":"driver_repair"}` — disable drivers naming missing nodes or closing cycles (named, not deleted), fix inverted clamp ranges. Mutating. |
| `anim_domain_repair_pass` | `` | `{"op":"anim_domain_repair_pass"}` — key clean every clip, strip repair, driver repair; issues before/after, unreferenced clips named not deleted. Mutating. |

**Motion tracking & masking domain (v7 slice 12, agent-native)**

15 own-design ops (1393 → 1408), eighth audit-domain slice: the Blender gap audit's motion tracking & masking domain (26 real gaps, 11 in the top-200) filled with native instruments, not Blender's tools. Kilnz already had track_points (NCC template tracking), track_camera (LM PnP solve, bake to clip) and track_validate (drift/pose error on synthetic footage); this slice judges the stored track records those ops produce and adds declared polygon masks — record census, per-track quality (lost fraction, score, jitter as RMS second difference, weak tracks named against declared thresholds), per-frame coverage against a declared minimum usable-point count, outlier steps named by speed deviation from the track median, 2D stabilization measured as per-frame median common-mode translation with residual jitter (translation model, stated), bundle-cloud statistics over declared reconstructed points with unmatched names, mask coverage (area/perimeter/centroid/self-intersections in normalized frame coordinates; feather declared, not rendered); repairs are track_clean (drop low-score points and short/weak tracks), track_gap_fill (linear interpolation, filled points marked, score 0), track_smooth (moving average, jitter before/after, max deviation), track_average_synthesize (average named tracks into a new record, RMS deviation measured), mask_declare (declared polygon or square; self-intersection and out-of-frame refused), mask_transform (translate/scale about centroid; leaving the frame refused), composed tracking_domain_audit/repair_pass. Tracking-object CRUD, stabilize membership toggles, marker placement gestures, clipboard and editor verbs struck as rebranding, recorded in TODO.md. SeqState gains a masks JSON member (malformed masks dropped on load) — layout change, clean rebuild on deploy.

| op | arguments | example |
|---|---|---|
| `track_record_list` | `` | `{"op":"track_record_list"}` — stored track records and masks census. Read-only. |
| `track_quality_report` | `track, min_score, max_lost_fraction, max_jitter_px` | `{"op":"track_quality_report","track":"shot1"}` — per-track usable/lost/score/path/jitter, weak tracks named with reasons. Read-only. |
| `track_coverage_report` | `track, min_points` | `{"op":"track_coverage_report","track":"shot1"}` — usable points per frame, frames below the declared minimum named. Read-only. |
| `track_outlier_report` | `track, factor, floor_px` | `{"op":"track_outlier_report","track":"shot1"}` — steps faster than max(floor, factor×median speed), named by track/frame. Read-only. |
| `stabilization_report` | `track` | `{"op":"stabilization_report","track":"shot1"}` — per-frame median common-mode translation, total shake, jitter before/after removing it. Read-only. |
| `bundle_cloud_report` | `points3d, track` | `{"op":"bundle_cloud_report","points3d":{"corner":[0,0,0]}}` — centroid/bounds/RMS radius of declared reconstructed points, unmatched names. Read-only. |
| `mask_coverage_report` | `mask` | `{"op":"mask_coverage_report"}` — mask area/perimeter/centroid/bounds/self-intersections. Read-only. |
| `tracking_domain_audit` | `` | `{"op":"tracking_domain_audit"}` — every record/mask: weak tracks, outliers, coverage, composed healthy verdict. Read-only. |
| `track_clean` | `track, min_score, max_lost_fraction, min_points` | `{"op":"track_clean","track":"shot1"}` — drop low-score points and short/weak tracks; removed named. Mutating. |
| `track_gap_fill` | `track, max_gap` | `{"op":"track_gap_fill","track":"shot1"}` — linearly interpolate lost/missing frames up to max_gap; filled points marked. Mutating. |
| `track_smooth` | `track, window` | `{"op":"track_smooth","track":"shot1","window":3}` — moving-average smoothing; jitter before/after, max deviation. Mutating. |
| `track_average_synthesize` | `track, names, into, as` | `{"op":"track_average_synthesize","track":"shot1","names":["a","b"],"into":"avg"}` — average named tracks into a new record; RMS deviation measured. Mutating. |
| `mask_declare` | `name, points, shape, cx, cy, width, height, feather, replace` | `{"op":"mask_declare","name":"hero","shape":"square","width":0.4,"height":0.2}` — declared polygon/square mask, area measured; self-intersection refused. Mutating. |
| `mask_transform` | `mask, dx, dy, scale` | `{"op":"mask_transform","mask":"hero","scale":0.5}` — translate/scale about centroid; leaving the frame refused. Mutating. |
| `tracking_domain_repair_pass` | `` | `{"op":"tracking_domain_repair_pass"}` — clean + gap-fill every record; issues before/after. Mutating. |
| `track_velocity_report` | `track` | `{"op":"track_velocity_report","track":"shot1"}` — per-track mean/max speed and acceleration, peak frames and fastest track named. Read-only. |
| `track_gap_report` | `track, max_gap` | `{"op":"track_gap_report","track":"shot1","max_gap":2}` — per-track gap runs (start/length), longest named, verdict vs declared max_gap. Read-only. |
| `track_drift_report` | `track, tol` | `{"op":"track_drift_report","track":"shot1","tol":1}` — constant-velocity least-squares fit per track, RMS/max residual, drifting named vs declared tol. Read-only. |
| `track_pair_report` | `track, a, b` | `{"op":"track_pair_report","track":"shot1","a":"const","b":"near"}` — two named tracks' distance stats over common usable frames, closest frame, approach rate. Read-only. |
| `mask_overlap_report` | `a, b, grid` | `{"op":"mask_overlap_report","grid":100}` — pairwise mask IoU/overlap by declared grid sampling, sampled areas beside exact polygon areas. Read-only. |
| `mask_point_report` | `mask, point, x, y` | `{"op":"mask_point_report","point":[0.5,0.5]}` — declared point in/out per mask, signed distance to nearest edge (positive inside). Read-only. |
| `stabilization_solve` | `track, into, suffix, replace` | `{"op":"stabilization_solve","track":"shake"}` — cumulative common-mode correction applied into a new stored record, jitter before/after, source untouched. Mutating. |
| `mask_simplify_solve` | `mask, into, epsilon, max_area_deviation, replace` | `{"op":"mask_simplify_solve","mask":"wiggly","epsilon":0.001}` — Douglas-Peucker at declared epsilon, points before/after, area deviation measured, collapse refused. Mutating. |

**Materials, textures & rendering domain (v7 slice 13, agent-native)**

15 own-design ops (1408 → 1423), ninth audit-domain slice: the Blender gap audit's materials/textures/rendering domain (26 real gaps, 8 in the top-200) filled with native instruments, not Blender's tools. Kilnz already authored materials/textures/UVs/shader graphs and rendered; this slice judges the stored material and texture stores themselves — census with users, duplicates (parameter fingerprint / encoded-byte hash) and unreferenced named, material-to-material field diff, declared-UV texel sampling (nearest + bilinear on the real PNG decoder; JPEG named undecodable-by-design, never guessed), histogram/luminance/clipping measurement, opposite-edge tileability seam diff, an energy-plausibility report with its approximation stated, structural render readiness that does not render; repairs are measured material transfer and variant synthesis (no clipboard), area-average budget resize (downscale only), symmetric edge-crossfade tile repair with seam before/after, reference plane at the texture's real aspect, composed domain audit/repair (range clamps, dangling-slot clears, exact-duplicate material/texture dedupe with users remapped; unreferenced data named, not deleted). Clipboard, file-dialog, external-editor and bare CRUD verbs struck as rebranding, recorded in TODO.md. No scene layout change.

| op | arguments | example |
|---|---|---|
| `material_census_report` | `` | `{"op":"material_census_report"}` — materials with users, slots, fingerprint, issues; duplicate parameters/names and unreferenced named. Read-only. |
| `material_compare_report` | `a, b` | `{"op":"material_compare_report","a":"Hero","b":"Rough"}` — field diffs, slot diffs, unweighted parameter distance (stated). Read-only. |
| `texture_census_report` | `` | `{"op":"texture_census_report"}` — bytes/dimensions/users/hash per texture; duplicate bytes, unreferenced, undecodable named. Read-only. |
| `texture_sample_report` | `texture, points, mode` | `{"op":"texture_sample_report","texture":"T_Grad","points":[[0.5,0.5]]}` — nearest + bilinear RGBA at declared UVs, wrap/clamp. Read-only. |
| `texture_histogram_report` | `texture` | `{"op":"texture_histogram_report","texture":"T_Grad"}` — channel stats, luminance percentiles, clipping/alpha fractions, unique colours. Read-only. |
| `texture_tileability_report` | `texture, threshold` | `{"op":"texture_tileability_report","texture":"T_Grad"}` — opposite-edge seam mean/max diff, tileable verdict vs declared threshold. Read-only. |
| `material_energy_report` | `material` | `{"op":"material_energy_report"}` — linearized albedo luminance, diffuse/F0 split, approx total reflectance; model stated, not a BRDF integral. Read-only. |
| `render_readiness_report` | `` | `{"op":"render_readiness_report"}` — mesh nodes without material/mesh, lights/cameras, dangling/undecodable referenced textures; does not render. Read-only. |
| `material_domain_audit` | `` | `{"op":"material_domain_audit"}` — range/dangling/duplicate/unreferenced issues composed, healthy verdict. Read-only. |
| `material_transfer` | `from, to` | `{"op":"material_transfer","from":"Hero","to":"Ball"}` — parameters + slots copied to a material or node's material; target name/users kept. Mutating. |
| `material_variant_synthesize` | `material, name, roughness, metallic, emission, opacity, transmission, sss, albedo, tint, replace` | `{"op":"material_variant_synthesize","material":"Hero","name":"Rough","roughness":0.1}` — declared fields set/clamped, rest inherited; applied diff measured. Mutating. |
| `texture_resize_solve` | `texture, max_edge, role` | `{"op":"texture_resize_solve","texture":"T_Grad","max_edge":16}` — area-average downscale to declared budget; already-within is a named no-op. Mutating. |
| `texture_tile_repair` | `texture, band` | `{"op":"texture_tile_repair","texture":"T_Grad"}` — symmetric edge crossfade over declared band; seam before/after. Mutating. |
| `reference_plane_declare` | `texture, name, width, replace` | `{"op":"reference_plane_declare","texture":"T_Grad","name":"Ref","width":2}` — ground UV plane at the texture's real aspect, base_color bound. Mutating. |
| `material_domain_repair_pass` | `` | `{"op":"material_domain_repair_pass"}` — clamps, dangling-slot clears, exact-duplicate dedupe with users remapped; issues before/after. Mutating. |
| `material_palette_report` | `threshold, limit` | `{"op":"material_palette_report"}` — albedo palette, nearest colour pairs, duplicates-by-colour and near-duplicates named. Read-only. |
| `material_slot_report` | `` | `{"op":"material_slot_report"}` — per-material slot/texture usage, per-slot users, dangling slots and shared textures named. Read-only. |
| `texture_mipmap_report` | `texture` | `{"op":"texture_mipmap_report","texture":"T_Grad"}` — box-filter mip chain levels/sizes, mean colour per level, energy drift vs level 0. Read-only. |
| `texture_contrast_report` | `texture` | `{"op":"texture_contrast_report","texture":"T_Grad"}` — luminance percentiles, RMS/Michelson contrast, dynamic-range stops, clipping, entropy. Read-only. |
| `render_cost_report` | `samples` | `{"op":"render_cost_report","samples":16}` — stated-model cost estimate from geometry/materials/textures/lights/transmission counts, drivers named. Read-only. |
| `texture_blur_solve` | `texture, into, radius, mode, replace` | `{"op":"texture_blur_solve","texture":"T_Check","radius":2}` — box blur at declared radius into a new named texture, contrast/seam before/after. Mutating. |
| `texture_levels_solve` | `texture, into, gamma, black, white, replace` | `{"op":"texture_levels_solve","texture":"T_Grad","gamma":2}` — declared gamma/black/white point into a new named texture, histogram stats before/after. Mutating. |
| `material_blend_synthesize` | `a, b, t, name, replace` | `{"op":"material_blend_synthesize","a":"Material","b":"Blue","t":0.25}` — blend two materials at declared t into a new material, parameters measured/reported. Mutating. |

**Video sequencer + grease pencil domains (v7 slice 14, agent-native)**

16 own-design ops (1423 → 1439), tenth audit-domain slice: the Blender gap audit's video sequencer domain (32 real gaps, 4 in the top-200) deepened over the existing strip timeline (seq_config/add/remove/report/render, verify_seq_*, declared masks) and grease pencil / 2D animation (28 gaps, 2 in the top-200, new domain) filled with native instruments, not Blender's tools. Retiming is piecewise-constant segment speeds with a solved linear speed-ramp transition, honoured by the renderer's scene-frame mapping; transitions are judged by alpha/gain profile over the real overlap and fades are never stretched past it; a declared polygon mask attaches to a strip and composites binary point-in-polygon (feather declared, not rendered); the strip picture transform (scale/offset) is sampled in compositing; the render plan measures aspect/stretch/letterbox/audio sample-grid alignment and names dangling references without rendering; meta groups shift measured, refusing new same-channel overlaps; the domain audit/repair names gaps/overlaps/hidden/fade/dangling defects and repairs clamps/clears/duplicates. Strokes are declared records (frame/layer/closed/cap/width/points with pressure/opacity) censused across layers/frames, geometry-measured (length, spacing, curvature, self-intersections, cap/fill area), breakdown-synthesized by normalized arc-length correspondence, Douglas-Peucker simplified with deviation measured, and repaired (duplicates, clamps, small closed gaps; intersections named, not cut). Clipboard, playhead, mode-toggle, drawing-gesture and movie-codec verbs struck as rebranding or absent state, recorded in TODO.md. SeqState gains a strokes member — layout change, clean rebuild.

| op | arguments | example |
|---|---|---|
| `seq_retiming_report` | `strip` | `{"op":"seq_retiming_report","strip":"Shot"}` — source span, mean/min/max speed, max speed step, repeated/skipped source frames. Read-only. |
| `seq_transition_report` | `a, b` | `{"op":"seq_transition_report","a":"A","b":"B"}` — overlap/gap, transition kind, alpha/gain profile sum and dip. Read-only. |
| `seq_render_plan_report` | `target_aspect` | `{"op":"seq_render_plan_report","target_aspect":1.7778}` — config aspect, stretch distortion, letterbox fit, audio grid, dangling refs; does not render. Read-only. |
| `seq_domain_audit` | `` | `{"op":"seq_domain_audit"}` — gaps, same-channel overlaps, hidden/invisible, fade and dangling issues composed. Read-only. |
| `stroke_census_report` | `` | `{"op":"stroke_census_report"}` — strokes by layer/frame/cap, missing frames, total length. Read-only. |
| `stroke_geometry_report` | `stroke` | `{"op":"stroke_geometry_report","stroke":"tri"}` — length, spacing, curvature, self-intersections, cap/fill area, defects. Read-only. |
| `seq_retiming_solve` | `strip, from_speed, to_speed, transition_start, transition_frames, clear` | `{"op":"seq_retiming_solve","strip":"Shot","from_speed":0.5,"to_speed":2,"transition_start":5,"transition_frames":5}` — linear speed ramp discretized per frame; before/after source span. Mutating. |
| `seq_transition_solve` | `a, b, frames` | `{"op":"seq_transition_solve","a":"A","b":"B","frames":5}` — fades set within real overlap, channel order fixed, profile measured. Mutating. |
| `seq_mask_attach` | `strip, mask` | `{"op":"seq_mask_attach","strip":"Card","mask":"left"}` — declared mask on a strip, coverage measured; empty mask detaches. Mutating. |
| `seq_strip_transform_solve` | `strip, scale, offset_x, offset_y` | `{"op":"seq_strip_transform_solve","strip":"Card","scale":0.5}` — picture transform sampled in compositing; coverage before/after. Mutating. |
| `seq_group_shift_solve` | `group, strips, delta, clear` | `{"op":"seq_group_shift_solve","group":"act1","strips":["Shot","Card"],"delta":6}` — meta group declare/shift; new same-channel overlaps refused. Mutating. |
| `seq_domain_repair_pass` | `` | `{"op":"seq_domain_repair_pass"}` — fade clamps, dangling mask/camera clears, duplicate removal; issues before/after. Mutating. |
| `stroke_declare` | `name, layer, frame, closed, cap, width, color, points, replace` | `{"op":"stroke_declare","name":"tri","closed":true,"points":[[0,0],[3,0],[3,4],[0,0]]}` — declared stroke record with measured geometry. Mutating. |
| `stroke_interpolate_synthesize` | `a, b, name, t, frame, points, replace` | `{"op":"stroke_interpolate_synthesize","a":"tri","b":"tri2","name":"tri_mid","t":0.5}` — breakdown by arc-length correspondence, deviation measured. Mutating. |
| `stroke_simplify_solve` | `stroke, epsilon, out, replace` | `{"op":"stroke_simplify_solve","stroke":"line","epsilon":0.05}` — Douglas-Peucker, points/length/deviation measured. Mutating. |
| `stroke_repair_pass` | `stroke, cap, uniform_opacity` | `{"op":"stroke_repair_pass","uniform_opacity":0.75}` — duplicates/clamps/closed gaps repaired, defects before/after. Mutating. |

| `seq_frame_stack_report` | `frame` | `{"op":"seq_frame_stack_report","frame":7}` — visual layers bottom-up with alpha, composite alpha, top strip, audio gain sum at a frame. Read-only. |
| `seq_channel_load_report` | `` | `{"op":"seq_channel_load_report"}` — per-channel occupied frames, utilization, overlap frames, longest gap. Read-only. |
| `seq_audio_mix_report` | `` | `{"op":"seq_audio_mix_report"}` — peak gain-sum bound, clip-risk and silent frames, samples per frame. Read-only. |
| `stroke_layer_timing_report` | `layer` | `{"op":"stroke_layer_timing_report","layer":"ink"}` — exposure sheet: holds, missing frames, longest hold, multi-stroke frames. Read-only. |
| `stroke_pressure_profile_report` | `stroke` | `{"op":"stroke_pressure_profile_report","stroke":"ramp"}` — arc-weighted pressure/opacity, peak location, thirds, taper. Read-only. |
| `seq_gap_fill_solve` | `channel, frame, mode` | `{"op":"seq_gap_fill_solve","channel":0,"frame":7,"mode":"extend_previous"}` — fill a channel gap by extending previous or pulling next strip, gap before/after. Mutating. |
| `seq_rendersize_solve` | `strip` | `{"op":"seq_rendersize_solve","strip":"Img"}` — config width/height from the image strip's texture; stretch distortion to 1. Mutating. |
| `stroke_cap_solve` | `stroke, cap` | `{"op":"stroke_cap_solve","stroke":"ramp","cap":"flat"}` — set one stroke's cap, cap/stroke area delta measured. Mutating. |
| `stroke_bake_transform_solve` | `stroke, into, frame, dx, dy, scale, rotate_deg` | `{"op":"stroke_bake_transform_solve","stroke":"line","into":"line2","scale":2}` — bake declared transform into a stroke record, length/centroid measured. Mutating. |

**Final domains: sculpting, painting, text & scripting, extensions, spreadsheet (v7 slice 15, agent-native)**

16 own-design ops (1439 → 1455), FINAL audit-domain slice: the Blender gap audit's remaining new domains (sculpting 12 gaps, texture & vertex painting 8, text & scripting 26, extensions & add-ons 25, spreadsheet 4) filled with native instruments, not Blender's tools. Sculpt masks are declared from measured signed mean curvature (cotan Laplacian; cavity = concave), extracted to a real new mesh, filtered, and used to weight global mesh filtering with volume change measured; pivots are solved (centroid/bounds/mask/declared) and rotation displacement measured; BVH acceleration is audited ray-by-ray against brute force. Paint lives in a declared 3-component vertex attribute layer (Kilnz has no vertex colors; storage stated), with coverage audit, declared stencil projection and declared stroke solving. DSL scripts are audited (unknown verbs named by line) and normalized with idempotence proved, never executed from a text block. Capability manifests are audited/repaired against the live op surface — no storefront, nothing installed. Attribute tables are queried with declared filter/sort/limit. Gesture, clipboard, editor-CRUD and storefront verbs struck as rebranding or absent state, recorded in TODO.md. No layout change; incremental deploy. Domain run slices 5–15 total: +177 own-design ops of the honest ~188 candidates (200 was a ceiling, not a quota).

| op | arguments | example |
|---|---|---|
| `sculpt_accel_audit` | `target, grid, rays` | `{"op":"sculpt_accel_audit","target":"Cube","grid":8}` — BVH built fresh, every probe ray verified against brute force; mismatches named. Read-only. |
| `paint_coverage_report` | `target, layer, base, tolerance` | `{"op":"paint_coverage_report","target":"Cube"}` — painted/unpainted fraction, distinct colors, channel stats. Read-only. |
| `script_audit` | `text` | `{"op":"script_audit","text":"create cube\nbogus x"}` — unknown verbs named by line, whitespace census. Read-only. |
| `script_normalize_solve` | `text, spaces` | `{"op":"script_normalize_solve","text":"\tcreate cube  ","spaces":2}` — indent re-levelled, trailing trimmed, idempotence proved. Read-only. |
| `capability_manifest_audit` | `manifest` | `{"op":"capability_manifest_audit","manifest":{"name":"demo","version":"1.2.3","ops":["paint_coverage_report"],"permissions":["read"]}}` — declared ops vs live surface, semver, permissions. Read-only. |
| `capability_manifest_repair` | `manifest` | `{"op":"capability_manifest_repair","manifest":{"name":"demo","version":"v1.2.3","ops":["nope"],"permissions":[]}}` — unknown dropped named, dedupe/sort, write permission added when needed. Read-only. |
| `attribute_table_query` | `target, columns, filter, sort, limit` | `{"op":"attribute_table_query","target":"Cube","columns":["sculpt_mask","y"],"filter":{"column":"y","op":">","value":0}}` — rows matched/returned measured. Read-only. |
| `final_domain_audit` | `` | `{"op":"final_domain_audit"}` — mask/paint layers across mesh nodes, stale named. Read-only. |
| `sculpt_mask_cavity_declare` | `target, layer, mode, scale` | `{"op":"sculpt_mask_cavity_declare","target":"Cube","mode":"convex"}` — mask from signed mean curvature; coverage measured. Mutating. |
| `sculpt_mask_extract` | `target, layer, threshold, mode, new_name` | `{"op":"sculpt_mask_extract","target":"Cube","threshold":0.5}` — passing faces to a real new mesh; empty refused. Mutating. |
| `sculpt_mask_filter_solve` | `target, layer, mode, iterations, strength` | `{"op":"sculpt_mask_filter_solve","target":"Cube","mode":"smooth"}` — smooth/sharpen/invert with before/after stats. Mutating. |
| `sculpt_filter_solve` | `target, mode, iterations, strength, mask_layer` | `{"op":"sculpt_filter_solve","target":"Cube","mode":"taubin"}` — masked global filter; volume/area/displacement measured. Mutating. |
| `sculpt_pivot_solve` | `target, pivot, pivot_point, mask_layer, angle_deg, axis` | `{"op":"sculpt_pivot_solve","target":"Cube","pivot":"mask","angle_deg":90}` — pivot solved, rotation displacement measured. Mutating. |
| `paint_layer_declare` | `target, layer, source, low, high` | `{"op":"paint_layer_declare","target":"Cube","source":"height"}` — declared paint layer from measured source ramp. Mutating. |
| `paint_stencil_solve` | `target, layer, center, normal, radius, color, base, strength` | `{"op":"paint_stencil_solve","target":"Cube","center":[0,0,1],"radius":0.6}` — declared stencil projected with falloff. Mutating. |
| `paint_stroke_solve` | `target, layer, points, radius, color, base, strength` | `{"op":"paint_stroke_solve","target":"Cube","points":[[-1,1,-1],[1,1,-1]],"radius":0.3}` — declared stroke solved onto layer. Mutating. |

**Remainder domains (v8 slice 12, agent-native)**

16 own-design ops (1574 → 1590): second pass over the re-audit remainders outside v8 slices 5-11 — UV, sculpting, painting, spreadsheet, text & scripting, extensions, asset library, audio, file/scene census — deepening v7 slice 15. Declared inputs measured against live mesh/layer/track state; no new scene state, no layout change. Struck verbs (absent stored BVH/base/package/tag/packed-file state, create/CRUD/storefront verbs, already-owned projection/whitespace territory) recorded in TODO.md.

| op | arguments | example |
|---|---|---|
| `uv_projection_deviation_report` | `target, kind, axis, tolerance` | `{"op":"uv_projection_deviation_report","target":"Cube","kind":"cube"}` — corner UV deviation vs stated ideal planar/cylinder/sphere/cube projection. Read-only. |
| `sculpt_base_drift_report` | `target, base_positions, tolerance` | `{"op":"sculpt_base_drift_report","target":"Cube","base_positions":[[0,0,0]]}` — declared base vs live displacement, volume/area both. Read-only. |
| `sculpt_symmetry_report` | `target, axis, center, tolerance` | `{"op":"sculpt_symmetry_report","target":"Cube","axis":"x"}` — exact mirrored-vertex matching, unmatched named. Read-only. |
| `paint_palette_report` | `target, layer` | `{"op":"paint_palette_report","target":"Cube"}` — distinct colours, entropy, top colours, nearest pair. Read-only. |
| `attribute_column_stats_report` | `target, attribute` | `{"op":"attribute_column_stats_report","target":"Cube"}` — per-component stats, stale/nonfinite named. Read-only. |
| `attribute_outlier_report` | `target, attribute, component, method, threshold` | `{"op":"attribute_outlier_report","target":"Cube","attribute":"mask"}` — Tukey/zscore fences, outlier rows named. Read-only. |
| `script_dependency_report` | `text` | `{"op":"script_dependency_report","text":"create cube\npaint_palette_report"}` — verb census vs live surface, nothing executed. Read-only. |
| `capability_manifest_diff_report` | `manifest_a, manifest_b` | `{"op":"capability_manifest_diff_report","manifest_a":{"name":"a","version":"1.0.0","ops":[],"permissions":["read"]},"manifest_b":{"name":"a","version":"1.1.0","ops":[],"permissions":["read","write"]}}` — ops/permissions diff, escalation/downgrade named. Read-only. |
| `asset_tag_audit` | `tags` | `{"op":"asset_tag_audit","tags":{"Cube":["hero"]}}` — declared tags vs live names, duplicates/collisions/untagged named. Read-only. |
| `audio_frame_cache_report` | `track, fps, threshold` | `{"op":"audio_frame_cache_report","track":"Env","fps":24}` — per-frame peak/sum of declared track, clip/silent frames. Read-only. |
| `remainder_domain_audit` | `` | `{"op":"remainder_domain_audit"}` — UV/layer/audio/embedded-texture census, stale + duplicate names. Read-only. |
| `uv_region_fit_solve` | `target, region, preserve_aspect` | `{"op":"uv_region_fit_solve","target":"Cube","region":[0.25,0.25,0.75,0.75]}` — UV bbox affine-fitted into declared region. Mutating. |
| `sculpt_symmetry_solve` | `target, axis, center, tolerance` | `{"op":"sculpt_symmetry_solve","target":"Cube","axis":"x"}` — mutual mirrored pairs averaged, before/after asymmetry. Mutating. |
| `paint_quantize_solve` | `target, layer, into, levels` | `{"op":"paint_quantize_solve","target":"Cube","levels":4}` — per-channel quantization, colour error measured. Mutating. |
| `paint_layer_blend_solve` | `target, a, b, into, t` | `{"op":"paint_layer_blend_solve","target":"Cube","b":"paint_b","t":0.5}` — linear per-vertex layer blend. Mutating. |
| `attribute_clamp_solve` | `target, attribute, min, max, fill` | `{"op":"attribute_clamp_solve","target":"Cube","attribute":"mask","min":0,"max":0.5}` — declared range clamp, nonfinite filled. Mutating. |

**Agent protocol depth + domain verification (v5 slice 3)**

31 own-design ops (562 → 593). Family D already had one-shot
transactions, idempotency, capability lists, plans and presence
join/leave; this slice deepens them: handoff with verifiable
digest, open transaction groups, conflict-detecting idempotency
with a receipt chain, negotiated verdicts, a work queue with
per-step verdicts, heartbeat touch intent, and measured
check/gate/repair triads per domain. Physics verification is
spec-based (the scene stores no bodies); repair stores the
corrected spec.

| op | arguments | example |
|---|---|---|
| `session_handoff` | `actor`, `to` (optional), `note` | `{"op":"session_handoff","actor":"alice","to":"bob"}` — store a handoff package with state digest (scene/journal hashes, tick, opset, counts). |
| `session_resume` | `id`, `actor`, `force` | `{"op":"session_resume","id":"handoff-1","actor":"bob"}` — verify live digest against the handoff; mismatch refuses by field unless `force`. |
| `session_digest` | — | `{"op":"session_digest"}` — current state digest. Read-only. |
| `txn_begin` | `actor`, `label` | `{"op":"txn_begin","actor":"alice"}` — open a transaction group (one open per actor), snapshot taken. |
| `txn_apply` | `id`, `actor`, `ops` | `{"op":"txn_apply","id":"txn-1","ops":[...]}` — apply ops inside the open group; stops at first failure, group stays open. |
| `txn_commit` | `id`, `actor` | `{"op":"txn_commit","id":"txn-1"}` — close the group, work kept. |
| `txn_rollback` | `id`, `actor` | `{"op":"txn_rollback","id":"txn-1"}` — restore the begin snapshot; result proves digest restored. |
| `txn_status` | `id` (optional) | `{"op":"txn_status"}` — list transaction groups. Read-only. |
| `idem_apply` | `key`, `actor`, `inner` | `{"op":"idem_apply","key":"k1","inner":{...}}` — apply once per key; duplicate returns stored receipt/result; same key with a different op refuses as conflict. |
| `idem_receipt` | `key` (optional) | `{"op":"idem_receipt"}` — receipt chain with verification. Read-only. |
| `cap_negotiate` | `ops`, `domains`, `required` | `{"op":"cap_negotiate","ops":["txn_begin"],"domains":["rigging"]}` — proceed/degraded/blocked verdict with missing ops/domains named. Read-only. |
| `work_submit` | `actor`, `label`, `steps` | `{"op":"work_submit","actor":"alice","steps":[{"op":{...}}]}` — queue plan steps, unknown ops refused at submit. |
| `work_run` | `id`, `limit` | `{"op":"work_run","id":"work-1"}` — run pending steps, per-step verdicts, stops on failure, resume runs the rest. |
| `work_status` | `id` (optional) | `{"op":"work_status"}` — queue inspection. Read-only. |
| `presence_heartbeat` | `actor`, `intent`, `note` | `{"op":"presence_heartbeat","actor":"alice","intent":["Crate"]}` — heartbeat with declared touch intent; conflicts with other actors named. |
| `touch_conflicts` | `actor`, `objects` or `ops` | `{"op":"touch_conflicts","actor":"bob","objects":["Crate"]}` — pre-flight conflict check vs intents and open transactions. Read-only. |
| `verify_rig_check` | — | `{"op":"verify_rig_check"}` — measured rigging findings (parents, cycles, skin weights, constraints), lens named. Read-only. |
| `verify_rig_gate` | `max_errors`, `max_warnings` | `{"op":"verify_rig_gate"}` — pass/fail verdict vs thresholds. Read-only. |
| `verify_rig_repair` | — | `{"op":"verify_rig_repair"}` — bounded named repairs (detach invalid parents, renormalise skin, clamp/remove constraints), before/after counts. |
| `verify_anim_check` | — | `{"op":"verify_anim_check"}` — measured animation findings (fps, tracks, keys, NLA, drivers). Read-only. |
| `verify_anim_gate` | `max_errors`, `max_warnings` | `{"op":"verify_anim_gate"}` — verdict. Read-only. |
| `verify_anim_repair` | — | `{"op":"verify_anim_repair"}` — sort/dedupe keys, drop empty/dangling tracks, clamp NLA. |
| `verify_material_check` | — | `{"op":"verify_material_check"}` — measured material findings (ranges, slots, indices). Read-only. |
| `verify_material_gate` | `max_errors`, `max_warnings` | `{"op":"verify_material_gate"}` — verdict. Read-only. |
| `verify_material_repair` | — | `{"op":"verify_material_repair"}` — clamp ranges, clear dangling slots/indices. |
| `verify_physics_check` | `spec` (optional) | `{"op":"verify_physics_check","spec":{...}}` — measured spec findings (dt, mass, duplicates, initial overlap). Read-only. |
| `verify_physics_gate` | `spec`, `max_errors`, `max_warnings` | `{"op":"verify_physics_gate"}` — verdict. Read-only. |
| `verify_physics_repair` | `spec` (optional) | `{"op":"verify_physics_repair","spec":{...}}` — corrected spec returned and stored. |
| `verify_seq_check` | — | `{"op":"verify_seq_check"}` — measured sequencer findings (config, strips, overlaps). Read-only. |
| `verify_seq_gate` | `max_errors`, `max_warnings` | `{"op":"verify_seq_gate"}` — verdict. Read-only. |
| `verify_seq_repair` | — | `{"op":"verify_seq_repair"}` — clamp strip/config fields, clear missing camera refs. |

**P13 registry (v3.0 P13 slice 1)**

The registry lists the 255 AI-native features by family (A–L), each with a stable id, family, status (`built` / `not_built`) and the op(s) that implement it, plus the 62 parity-equal features tracked separately (family M). It is generated from `PROPOSAL.md` §6.2 by `tools/gen_p13_registry.py` into `engine/src/scene/p13_registry.hpp`; a feature is marked `built` only when its implementing op exists, is dispatched, advertised, documented and tested. Families A (16 features), B (20 features), C (20 features), D (30 features), E (20 features), F (20 features), G (20 features) and H (18 of 18) and I (18 features), J (20 features), K (10 features) and L (43 features) are built.

| op | arguments | example |
|---|---|---|
| `p13_list` | `family` (optional, A–M), `status` (optional, `built`/`not_built`), `novel` (optional bool), `parity` (optional bool) | `{"op":"p13_list","family":"A"}` — the registry entries matching the filters, with a count and how many are built. Read-only. |
| `p13_status` | — | `{"op":"p13_status"}` — per-family totals and built counts, plus novel (255) / parity-equal (62) / tracked (317) totals. Read-only. |

That is **668 op names**. `ping` and `initialize` report the live count, so an
agent can assert coverage rather than trusting this table.

**Objects & transforms round 2 (v8 slice 6, agent-native)**

15 own-design ops (1482 → 1497), second pass over the re-audit's objects domain (15 strong+possible left): collection exporter/importer CRUD, ocean bake, hair adds, paths update, shaderfx, subdivision_set, holdout and forcefield toggle candidates struck as CRUD/toggles/other domains' state (TODO.md); the measurable territory is census, inheritance, dependency, pivot orientation, proximity, alignment, export manifest, light-probe coverage, instance realization, scale bake, transform reset, grid snap, copy-transform, composed audit/repair. No new scene state.

| op | arguments | example |
|---|---|---|
| `object_type_census_report` | `` | `{"op":"object_type_census_report"}` — counts by node type, mesh/material presence, totals, mesh-node defects named. Read-only. |
| `transform_inheritance_report` | `target, scope` | `{"op":"transform_inheritance_report"}` — local vs world scale/determinant/shear per node; inherited mirror/shear named with source ancestor. Read-only. |
| `object_dependency_report` | `target` | `{"op":"object_dependency_report"}` — parent/mesh/material dependencies + children/clip/driver/constraint counts; dangling and orphan references named. Read-only. |
| `pivot_orientation_report` | `target, tolerance_deg` | `{"op":"pivot_orientation_report"}` — PCA principal axis of world vertices vs pivot axes, centroid/origin offset, alignment verdict. Read-only. |
| `object_proximity_report` | `near_gap, isolated_gap` | `{"op":"object_proximity_report"}` — nearest AABB gap per mesh node, near pairs, isolated named. Read-only. |
| `object_alignment_audit` | `target, scope, tolerance` | `{"op":"object_alignment_audit"}` — eigen collinearity/coplanarity of origins, principal-axis spacing mean/std/CV. Read-only. |
| `export_manifest_report` | `target, scope` | `{"op":"export_manifest_report"}` — unique meshes/materials/textures, counts, bounds, stated payload estimate, readiness issues. Read-only. |
| `light_probe_coverage_report` | `points, grid, threshold` | `{"op":"light_probe_coverage_report"}` — declared probe irradiance under stated inverse-square/cone falloff, coverage fraction. Read-only. |
| `object_round2_audit` | `` | `{"op":"object_round2_audit"}` — composed census/dependency/manifest/proximity/inheritance issues. Read-only. |
| `instance_realize_solve` | `` | `{"op":"instance_realize_solve"}` — shared meshes copied to single-user (first user keeps original), bounds deviation measured. Mutating. |
| `object_scale_bake_solve` | `target` | `{"op":"object_scale_bake_solve"}` — bake local scale into geometry/shape deltas/corner normals, winding fixed, shared refused. Mutating. |
| `transform_reset_solve` | `target, location, rotation, scale, dry_run` | `{"op":"transform_reset_solve"}` — reset selected channels; origin/bounds displacement measured, dry-run restores. Mutating. |
| `object_grid_snap_solve` | `target, grid, all, subtree` | `{"op":"object_grid_snap_solve"}` — snap world origins to declared grid, move measured. Mutating. |
| `object_copy_transform_solve` | `target, source, location, rotation, scale` | `{"op":"object_copy_transform_solve"}` — copy selected transform channels source to target, before/after. Mutating. |
| `object_round2_repair_pass` | `grid, snap_tolerance, realize_instances, bake_scale` | `{"op":"object_round2_repair_pass"}` — realize instances, snap near-grid roots, optional scale bake; before/after issues. Mutating. |


**Curves/text/metaballs round 2 (v8 slice 7, agent-native)**

14 own-design ops (1497 → 1511), second pass over the re-audit's curves domain (14 strong+possible left) against the v7 slice 8 surface: particle conversion, pen/bezier gestures, spline_type_set, lattice make_regular, delete, sculptmode_toggle and radius_set candidates struck as other families' state, gestures, selection/modal verbs or absent storage (TODO.md); make_segment/tilt_clear deepen as measured close/frame instruments. No new scene state.

| op | arguments | example |
|---|---|---|
| `curve_torsion_report` | `curve, samples` | `{"op":"curve_torsion_report"}` — discrete torsion, total twist, sign changes, planarity (covariance spectrum). Read-only. |
| `curve_proximity_report` | `curve, other, tolerance, samples` | `{"op":"curve_proximity_report"}` — two-curve min distance, closest points, Hausdorff both ways, touching verdict. Read-only. |
| `curve_frame_report` | `curve, stations, declared_twist_deg` | `{"op":"curve_frame_report"}` — parallel-transport holonomy, closure mismatch, Frenet flips. Read-only. |
| `text_wrap_report` | `text, box_width, size, depth, line_spacing` | `{"op":"text_wrap_report"}` — greedy word wrap, every line measured with the real font; over-wide word named overflow. Read-only. |
| `metaball_surface_report` | `set, resolution` | `{"op":"metaball_surface_report"}` — grid volume, gradient-corrected surface area, sphericity, centroid, inside bbox. Read-only. |
| `metaball_carve_report` | `set, resolution` | `{"op":"metaball_carve_report"}` — negative-ball carved volume/fraction and component change, measured with/without. Read-only. |
| `cloud_transmittance_report` | `cloud, axis/direction, grid, steps` | `{"op":"cloud_transmittance_report"}` — ray optical depth grid, transmittance exp(-tau), opaque fraction. Read-only. |
| `curve_round2_audit` | `near_tolerance, close_tolerance, holonomy_tolerance_deg` | `{"op":"curve_round2_audit"}` — composed near-touch pairs, unclosed gaps, holonomy, sphericity/carve, opaque cloud. Read-only. |
| `text_depth_solve` | `text, target_volume, size` | `{"op":"text_depth_solve"}` — extrusion depth for a declared volume, verified by rebuild; nothing added. Read-only. |
| `curve_split_solve` | `curve, fraction, points, name_out_a/b` | `{"op":"curve_split_solve"}` — split at a declared arc fraction; lengths, tangent angle, deviation measured. Mutating. |
| `curve_simplify_solve` | `curve, tolerance, samples, name_out` | `{"op":"curve_simplify_solve"}` — Douglas-Peucker to a declared tolerance; deviation measured. Mutating. |
| `curve_close_solve` | `curve, tolerance, points, name_out` | `{"op":"curve_close_solve"}` — close one curve across its measured endpoint gap; refused beyond tolerance. Mutating. |
| `metaball_centroid_solve` | `set, centroid, resolution, apply` | `{"op":"metaball_centroid_solve"}` — translate set so grid-measured centroid lands on target; error/volume re-measured. Mutating. |
| `curve_round2_repair_pass` | `close_tolerance, cloud_target_tau` | `{"op":"curve_round2_repair_pass"}` — close small gaps in place (deviation recorded); optional declared-tau cloud density scale. Mutating. |


**Animation + node graphs round 2 (v8 slice 8, agent-native)**

15 own-design ops (1511 → 1526), second pass over the re-audit's animation (6 left) and node-graphs (6 left) remainders against the v7 slice 10/11 surfaces: simulation/repeat/closure zone placement, add_collection/add_zone/read_viewlayers, channels_ungroup, fmodifier_copy, sound_to_samples and actionclip_add candidates struck as editor verbs or absent state (TODO.md); the territories deepen as measured instruments. No new scene state.

| op | arguments | example |
|---|---|---|
| `clip_bake_deviation_report` | `clip, step` | `{"op":"clip_bake_deviation_report"}` — uniform-step linear reconstruction vs true curve, max/RMS deviation per track. Read-only. |
| `clip_adaptive_bake_solve` | `clip, into, tolerance, uniform_step, replace` | `{"op":"clip_adaptive_bake_solve"}` — new clip adaptively subdivided to the declared tolerance; measured deviation and key count vs uniform. Mutating. |
| `clip_reference_audit` | `clip` | `{"op":"clip_reference_audit"}` — clip users (NLA strips, active clip), unreferenced/dangling/duplicate names. Read-only. |
| `clip_reference_replace_solve` | `from, to, replace_active` | `{"op":"clip_reference_replace_solve"}` — swap NLA strip clip references old to new, count measured; missing/same refused. Mutating. |
| `track_overshoot_report` | `clip` | `{"op":"track_overshoot_report"}` — sampled range vs key range per track; bezier/ease overshoot segments named. Read-only. |
| `nla_blend_sample_report` | `start, end` | `{"op":"nla_blend_sample_report"}` — per-frame strip influences and blended channel values over the declared range. Read-only. |
| `driver_sensitivity_report` | `driver, delta, start, end` | `{"op":"driver_sensitivity_report"}` — central-difference driver gain, clamp saturation, dead drivers named. Read-only. |
| `clip_time_reverse_solve` | `clip, into, replace` | `{"op":"clip_time_reverse_solve"}` — reversed clip, tangents swapped/negated, eases mirrored, step holds inserted; deviation measured. Mutating. |
| `graph_output_sensitivity_report` | `graph, delta` | `{"op":"graph_output_sensitivity_report"}` — perturb exposed numeric params +/-delta; output volume/bounds/centroid movement, inert named. Read-only. |
| `graph_equivalence_report` | `graph, other, tolerance` | `{"op":"graph_equivalence_report"}` — two graphs evaluated on copies; counts/bounds/volume and sampled vertex Hausdorff measured. Read-only. |
| `graph_determinism_report` | `graph, runs` | `{"op":"graph_determinism_report"}` — evaluate repeatedly; geometry hash/counts/bounds identity measured. Read-only. |
| `graph_scene_reference_audit` | `graph` | `{"op":"graph_scene_reference_audit"}` — scene_mesh/group/shader-texture references naming missing targets, reachability labelled. Read-only. |
| `graph_instance_census_report` | `` | `{"op":"graph_instance_census_report"}` — group instances across graphs, target usage, unused-as-group, depth, recursion. Read-only. |
| `shader_equivalence_report` | `graph, other, tolerance` | `{"op":"shader_equivalence_report"}` — two shader graphs evaluated; material field diffs and differing fields measured. Read-only. |
| `shader_sensitivity_report` | `graph, delta` | `{"op":"shader_sensitivity_report"}` — perturb declared literal inputs +/-delta; material movement measured, inert named. Read-only. |

## Render quality: `--samples`

Supersampling is a *session setting*, not a scene op, so it has its own method —
the same dial the `--samples` flag and the REPL's `samples` command write:

```json
{"jsonrpc":"2.0","id":1,"method":"samples"}                  -> {"samples":2,"min":1,"max":16,"default":2}
{"jsonrpc":"2.0","id":2,"method":"samples","params":{"value":4}}  -> {"samples":4,"min":1,"max":16,"default":2}
```

`render` also accepts a per-call `samples`, which overrides the session value for
that render only:

```json
{"jsonrpc":"2.0","id":3,"method":"render","params":{"path":"hero.png","width":1920,"height":1080,"samples":8}}
```

The accepted range is owned by `src/core/samples.hpp` — `kSamplesMin = 1`,
`kSamplesMax = 16`, `kDefaultSamples = 2` — one place, so the flag, the REPL
command, this protocol and the Python binding cannot drift apart. The renderer
draws at $$N \times N$$ the target resolution and box-filters back down, so cost
grows with $$N^2$$: 16×16 is 256 samples per output pixel. Reach for it on a
final still, not on an animation.

## Error codes

| Code | Name | Raised when | `data` |
|---|---|---|---|
| `-32700` | parse error | the line is not valid JSON | `received_bytes` |
| `-32600` | invalid request | JSON, but not a request object (or no string `method`) | — |
| `-32601` | method not found | unknown `method` | `methods[]` — what does exist |
| `-32602` | invalid params | wrong param type or a required field missing | `received`, `hint` / `usage` |
| `-32603` | internal error | kiln itself failed | — |
| `-32000` | op failed | an op ran and reported failure (also returned as `result.ok=false`) | the op's message |
| `-32001` | no target | an op needs a node or mesh and none is selected | `hint` |
| `-32002` | not found | a named node does not exist | — |
| `-32003` | no camera | nothing to render with | — |
| `-32004` | io error | reading or writing a file failed | `path` |
| `-32005` | bad samples | samples outside `[1, 16]` | `min`, `max`, `default`, `usage` |
| `-32006` | unsupported | a real feature kiln does not implement | — |

`-32768..-32000` is JSON-RPC's reserved range; `-32000..-32099` is the server's
slice, and `-32000..-32006` is what this server defines. Nothing below `-32006`
is used.

Every one of these leaves the process running: the session stays usable after a
bad call, which is what makes a long agent loop safe.

## Worked example

A complete session — geometry, a selection-sensitive edit chain, framing, quality,
render, export, the scene summary, and a handled failure. This is
`examples/rpc_session.py`, verbatim and runnable:

```python
import sys, os
sys.path.insert(0, "bindings")
from kiln_rpc import Kiln, OpFailed

with Kiln("./kiln") as k:
    print(f"connected: {k}")            # <Kiln ./kiln protocol='kiln-rpc' v1 ops=79>

    # create -> extrude -> re-select -> bevel ->
    # re-select -> inset. bevel clears the face selection, so the
    # selection has to be re-made before each op that needs one.
    for op in [
        {"op": "create", "primitive": "plane", "name": "Ground", "size": [12, 1, 12]},
        {"op": "color", "target": "Ground", "albedo": [0.30, 0.32, 0.36], "roughness": 0.9},
        {"op": "create", "primitive": "cube", "name": "Box", "size": [1.4, 1.4, 1.4],
         "translation": [0, 0.7, 0], "albedo": [0.88, 0.42, 0.18]},
        {"op": "select_faces", "target": "Box", "region": "top"},
        {"op": "extrude", "amount": 0.55},
        {"op": "select_faces", "target": "Box", "region": "top"},
        {"op": "bevel", "amount": 0.10},
        {"op": "select_faces", "target": "Box", "region": "top"},
        {"op": "inset", "amount": 0.18},
        {"op": "mode", "mode": "object"},
        {"op": "create", "primitive": "sphere", "name": "Ball", "size": [0.5, 0.5, 0.5],
         "translation": [1.9, 0.5, 0.3], "albedo": [0.95, 0.78, 0.28]},
        {"op": "move", "target": "Ball", "translation": [1.9, 0.5, 0.3]},
        {"op": "frame", "axis": "iso"},          # no target = frame everything
    ]:
        print(" ", op["op"], "->", k.op(op)["message"])

    # a batch is one request; it stops at the first failure
    k.ops([{"op": "color", "target": "Ball", "albedo": [0.95, 0.78, 0.28], "roughness": 0.25},
           {"op": "select", "target": "Box"}])

    k.samples(4)                                  # session render quality
    k.render("hero.png", 960, 540, samples=4)     # or per-call
    k.export("hero.glb")

    desc = k.describe()
    print("nodes:", [(n["name"], n["type"]) for n in desc["nodes"]])

    try:
        k.op({"op": "frame", "target": "NoSuchNode"})
    except OpFailed as exc:
        print(f"handled: [{exc.code}] {exc.message}")   # [-32000] frame: no node 'NoSuchNode'
    print("still alive:", k.describe() is not None)      # True — the session survived
```

Run it:

```bash
cd kiln
make                      # builds ./kiln
python3 examples/rpc_session.py ./kiln
```

### The same thing as raw protocol lines

```bash
printf '%s\n' \
  '{"jsonrpc":"2.0","id":1,"method":"op","params":{"op":"create","primitive":"cube","name":"Box"}}' \
  '{"jsonrpc":"2.0","id":2,"method":"op","params":{"op":"select_faces","target":"Box","region":"top"}}' \
  '{"jsonrpc":"2.0","id":3,"method":"op","params":{"op":"extrude","amount":0.6}}' \
  '{"jsonrpc":"2.0","id":4,"method":"samples","params":{"value":4}}' \
  '{"jsonrpc":"2.0","id":5,"method":"render","params":{"path":"out.png"}}' \
  '{"jsonrpc":"2.0","id":6,"method":"shutdown"}' \
  | ./kiln --rpc
```

```
{"id":1,"jsonrpc":"2.0","result":{"message":"created Box","ok":true}}
{"id":2,"jsonrpc":"2.0","result":{"message":"selected 1 faces on Box","ok":true}}
{"id":3,"jsonrpc":"2.0","result":{"message":"extruded 1 faces by 0.600000","ok":true}}
{"id":4,"jsonrpc":"2.0","result":{"default":2,"max":16,"min":1,"samples":4}}
{"id":5,"jsonrpc":"2.0","result":{"height":540,"path":"out.png","samples":4,"width":960}}
{"id":6,"jsonrpc":"2.0","result":{"bye":true}}
```

## Client, not a second implementation

`bindings/kiln_rpc.py` is ~30 lines of plumbing over `subprocess` and `json`.
Everything it can do maps to one of the methods above, so the protocol stays the
only thing that has to be learned.

It raises on failure rather than returning sentinels, and the two classes carry
the structured payload so a caller branches on `code` instead of parsing text:

- `KilnError` — a JSON-RPC refusal. Attributes: `.code`, `.message`, `.data`.
- `OpFailed` (a `KilnError`) — the op ran and said no.

`try_op()` / `try_command()` return the failure instead of raising, for callers
that want to inspect it. `Kiln()` as a context manager guarantees the subprocess
is reaped.

## Verification

The interface was checked end to end, and the evidence is reproducible:

- **REPL parity** — the same 10 op-arrays run through the REPL and through the
  RPC produce a **byte-identical scene** (`save` → md5 match) and a
  **byte-identical render** (`preview` → md5 `9925399be6dd98da38ecb97d1e6be57a`).
- **No regression** — a fixed scene rendered by the pre-change binary and by this
  one gives an identical PNG (`89ffa9631bb2d1ac57c8baf0a07fcf34`) and an
  identical glTF export (`460ed423a44d39371df21e7cc5b9baf0`). Omitting `--samples`
  and passing `--samples 2` are byte-identical, so the default is preserved.
- **Errors are data** — 14 deliberately malformed frames (bad JSON, non-object
  frame, no method, unknown method, wrong param type, unknown op, missing node,
  `samples 0`, `samples 99`, non-numeric samples, missing file, unwritable path,
  frame on an empty scene) each produced a structured error naming the field or
  the range, the process **exited 0**, wrote nothing to stderr, and a fresh
  session started normally afterwards.
- **Clean build** — `make -j2` with `-Wall -Wextra`, zero warnings.
