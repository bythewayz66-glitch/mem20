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
| `save` | `{path}` | `{path}` — kiln scene JSON |
| `open` | `{path}` | `{path, nodes}` — undoable, like the REPL's `open` |
| `reset` | — | `{nodes: 0}` |
| `ping` | — | `{protocol, version, ops, methods[], ready}` |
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
| `translate` | `target`, `delta` (or `delta` alone in vertex mode) | `{"op":"translate","target":"Box","delta":[0,0.2,0]}` |
| `rotate` / `set_rotation` | `target`, `rotation` (degrees) or `delta` | `{"op":"rotate","target":"Box","rotation":[0,45,0]}` |
| `scale` / `set_scale` | `target`, `scale` or `delta` | `{"op":"scale","target":"Box","scale":[1.5,1,1]}` |
| `color` / `set_material` | `target`, `albedo`, `roughness`, `metallic`, `emission`, `sss` (0–1, default 0), `sss_scale` (> 0, default 0.2 world units) | `{"op":"color","target":"Box","albedo":[0.88,0.42,0.18]}` — `sss` is the subsurface-transmission strength (v2.0 P11 slice 2): a backlit slab with `sss` 1 transmits direct light from its exit face attenuated by exp(−thickness/`sss_scale`); 0 is opaque. |
| `apply` | — | `{"op":"apply"}` — bake the transform |

**Textures**

| op | arguments | example |
|---|---|---|
| `texture_import` | `path`, `slot` (`base_color\|metallic_roughness\|normal\|occlusion\|emissive`, default `base_color`), `material` or `target`, `name`, `role` (`hero\|normal\|modular\|small`, default `normal`) | `{"op":"texture_import","path":"brick.png","target":"Box"}` — loads a real PNG/JPEG, reads width/height from the header, and refuses it when the longest edge exceeds the role's budget (hero 2048, normal/modular 1024, small 512) |
| `texture_create` | `name`, `kind` (`checker\|gradient\|noise`), `size`, `colors` ([[r,g,b],[r,g,b]]), `cells` (checker), `seed`, `octaves` (1-8), `frequency`, `mode` (`fbm\|billow\|ridged`, noise), `slot`, `material` or `target`, `role` | `{"op":"texture_create","name":"T_Checker","kind":"checker","size":256,"cells":8}` — generates a real PNG in memory, so a DSL-built model can be textured with no external file. `noise` is deterministic 2D value-noise fBm through the a→b colour ramp (same seed → byte-identical PNG) |
| `set_texture` | `texture` (name or index), `slot`, `material` or `target`, `texcoord` | `{"op":"set_texture","target":"Box","slot":"base_color","texture":"T_Checker"}` |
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
| `weld_distance` | `distance` | `{"op":"weld_distance","distance":0.002}` |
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
| `smooth` | `factor`, `iters` | `{"op":"smooth","factor":0.5,"iters":2}` |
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
| `weight_cleanup` | `mode` (`smooth\|normalise\|prune\|all`, default `all`), `threshold` (default 0.01), `iterations` (default 1) | `{"op":"weight_cleanup","mode":"all"}` — smooths weights with face neighbours, binds all-zero vertices to their nearest joint, prunes weights below threshold, renormalises; returns before/after zero-weight counts, worst weight-sum deviation, pruned and changed counts. Fails if any vertex still does not sum to 1. |
| `rig_check` | — | `{"op":"rig_check"}` — the rigging build gate: every skinned vertex's weights sum to 1, no zero-weight verts, no bad joint slots, every bone bound to a skinned mesh. Fails with the counts when any check fails. |
| `mocap_import` | `path` | `{"op":"mocap_import","path":"walk.bvh"}` — reads the animations of a BVH / FBX / any assimp-readable file into named clips (no geometry). Returns `clips`, `tracks`, `keys`, `fps`, `dropped_static` (constant Location/Scale tracks assimp fills per joint with the rest offset / identity scale — dropped, because applying one would set a bone's pose offset to its own rest offset), and `unmatched` channel names (nodes not in this scene; `retarget` reports those as dropped). |
| `shape` | `name`, `value` | `{"op":"shape","name":"smile","value":1}` |
| `clip_create` | `name`, `fps` | `{"op":"clip_create","name":"Walk","fps":24}` |
| `clip_list` | — | `{"op":"clip_list"}` |
| `clip_set` | `name` | `{"op":"clip_set","name":"Walk"}` |
| `clip_delete` | `name` | `{"op":"clip_delete","name":"Walk"}` |
| `key` | `target`, `frame`, `channel` (`location\|rotation\|scale`), `location` / `rotation` / `scale` | `{"op":"key","target":"Box","frame":1,"channel":"location","location":[0,0,0]}` |
| `set_frame` / `frame_at` | `frame` | `{"op":"set_frame","frame":12}` |
| `retarget` | `clip`, optional `map` (object: source bone name → rig bone name) | `{"op":"retarget","clip":"Walk"}` — renames tracks by `map` before the name match, so mocap whose joint names differ from the rig's is not dropped wholesale; reports `mapped` and `dropped`. |
| `ik` / `ik_two_bone` | `target` (bone), `at` (position) | `{"op":"ik_two_bone","target":"Hand.L","at":[0.5,1,0]}` |
| `skin` | `bones` (list of bone names; omit to bind every bone) | `{"op":"skin","bones":["Hips","Spine"]}` |

**Level of detail**

| op | arguments | example |
|---|---|---|
| `lod` | omit `level` to build; `level` to switch | `{"op":"lod"}` · `{"op":"lod","level":1}` — builds LOD1–3 with the QEM decimator at 60 / 30 / 15% of the LOD0 triangle count (budgets.py fractions). UVs, normals and skin weights are preserved through the decimation (per-vertex, averaged on collapse; skin weights merged per joint and renormalised to 1). A level that cannot reach its ceiling fails the op with the reason — a level is never shipped over budget, and a mesh with fewer than 4 triangles cannot be reduced at all. `describe` reports per-level triangles in `lod_levels`. |
| `export_lods` | `path`, `format` (`glb`, `fbx` or `obj`, default `glb`), `levels` (1–3, default 3) | `{"op":"export_lods","path":"hero.glb"}` — writes `hero_LOD0.glb` … `hero_LOD3.glb`, one file per level, in the chosen format. Delivery format decided at Stage 4: separate files, not one GLB with an MSFT_lod extension — glTF core has no LOD concept, Blender's glTF add-on does not list MSFT_lod, Godot 4 does not build LOD groups from it on import, and FBX/OBJ have no LOD extension at all. Returns a report: per-level file, triangles, ceiling, fraction, `has_uv`, `skinned`, `lights`, plus a `dropped` list (FBX PBR limits; OBJ cannot carry lights) and a `notice` (Godot uses hand-made LODs as separate nodes with visibility ranges). GLB/OBJ exports are byte-identical across runs; FBX carries a second-resolution CreationTimeStamp, so compare parsed content, not hashes. |

**B-Rep solids (v2.0 P7 slice 1)**

A solid is a real B-Rep: faces/edges/vertices with closed, watertight topology, stored in `Scene::solids` — not a mesh relabelled. Solids have no node and no mesh until `solid_tessellate` makes one, and no node transform: they live in world space as built, so `solid_create`'s `translation` moves the vertices themselves. Booleans are exact on the polyhedral operands (the result's volume is the exact volume of the boolean of the tessellated inputs; the volume identity S1+S2−S1∩S2 holds to float rounding). The deviation from the analytic ideal-curved-primitive volume is pure input tessellation error: sphere r=0.5 is −1.6% at segments 32 and −0.4% at segments 64; the sphere–sphere lens is −2.7% at segments 32 and −0.69% at segments 64. This slice's booleans are convex-polyhedron exact CSG: operands must be convex, so `solid_create` refuses a torus and a plane, and `solid_from_mesh` refuses a non-convex mesh. NURBS, loft/sweep/revolve landed in P7 slice 2 (below); fillets landed in P7 slice 3 (below), and the sketch constraint solver is the final P7 slice, not this one.

| op | arguments | example |
|---|---|---|
| `solid_create` | `primitive` (`cube\|sphere\|cylinder\|cone`), `name`, `size`, `segments` (default 24), `translation` | `{"op":"solid_create","primitive":"cube","name":"Box","size":[2,2,2]}` — a 2×2×2 box: volume 8.0, 6 faces, 8 verts, 12 edges. A torus is refused (not convex) and a plane is refused (encloses no volume). |
| `solid_boolean` | `a`, `b`, `mode` (`union\|intersect\|difference`), `name` | `{"op":"solid_boolean","mode":"union","a":"A","b":"B","name":"U"}` — unit cubes offset 0.5 in x: union 1.5, intersection 0.5, difference 0.5, exact. Disjoint operands fail with an empty-result error; the two operands may not be the same solid; a result that fails `solid_check` is never stored. |
| `solid_volume` | `solid` (or `name`) | `{"op":"solid_volume","solid":"Box"}` — volume, surface area, face and vert counts. |
| `solid_check` | `solid` (or `name`) | `{"op":"solid_check","solid":"Box"}` — fails with the reason if the solid is not a valid closed solid (not watertight, degenerate face, non-planar face, non-manifold edge). Since P7 slice 3 it also verifies per-face outward winding: an edge traversed the same way by both incident faces fails with "wound inward", a stored normal disagreeing with the winding fails, and for a convex solid each face normal must point away from the centroid. A mixed-orientation mesh with positive global volume now fails instead of passing. |
| `solid_tessellate` | `solid` (or `name`), `target` (mesh/node name) | `{"op":"solid_tessellate","solid":"Ball","target":"BallMesh"}` — makes a mesh node from the solid and reports triangles and signed volume. |
| `solid_from_mesh` | `target` (mesh node), `name` | `{"op":"solid_from_mesh","target":"BallMesh","name":"BallSolid"}` — a closed, watertight, convex mesh becomes a solid with identical volume. A non-convex mesh (torus) is refused. |
| `solid_fillet` | `solid` (or `name`), `radius` (> 0), `edges` (`all` default, or `edge`), `edge` [v0, v1] (for `edge`), `segments` (default 8), `result` (default `<solid>_fillet`) | `{"op":"solid_fillet","solid":"Box","radius":0.1}` — all edges of a unit cube filleted at r=0.1: volume 0.975442 vs analytic 0.975587, watertight, 2246 faces. `{"op":"solid_fillet","solid":"Box","radius":0.1,"edges":"edge","edge":[0,1],"segments":16}` — one edge filleted: volume 0.997841 vs analytic 0.997854, 22 faces. A result that fails the hardened `solid_check` is never stored. |

**Fillets (v2.0 P7 slice 3)**

`solid_fillet` rounds a selected edge — or all edges — of a convex solid at a given radius, replacing the edge with a tangent cylindrical surface. All edges: the solid is eroded by r (each face plane moved inward by r), then the boundary of the Minkowski sum of the eroded solid with a ball of radius r is built — flat faces offset back out, cylindrical strips along the eroded edges (slerp between the face normals), and spherical patches over the eroded vertices (gnomonic projection onto the tangent plane at the normal cone's centre, ear-clipped, then subdivided on the sphere by a slerp grid so the patch rim meets the strip sides exactly). One edge: the two adjacent faces are trimmed back to their tangent lines (tangent distance r·cot(α/2), α the interior dihedral angle), a cylindrical strip is inserted from the cylinder centres at the two ends, and the end face at each end has its corner replaced by the arc chain. The single-edge form only builds for an extruded end — a simple vertex (exactly three faces meet) whose third face is perpendicular to the edge. Anything outside that is refused with the reason named, never built wrong and never silently shrunk: a radius too large for the solid (the erosion leaves fewer than 4 faces), a radius whose tangent point would pass the next vertex, vertices that share no edge, a curved rim (the tangent point does not lie on a straight side edge), a non-simple end vertex, an end face that is not perpendicular to the edge, or a non-convex input. Measured volumes (radius 0.1, segments 16): unit cube all edges 0.975442 vs analytic 0.975587 (−0.015%, segments 8: 0.975010); box 2×1×1 all edges 1.966808 vs analytic 1.967003 (−0.010%); unit cube one edge 0.997841 vs analytic 0.997854 (−0.0013%, segments 8: 0.997804). The faceted round surfaces sit slightly below the analytic ideal and converge with segment count. Every fillet result passes the hardened `solid_check` before it is stored. The DSL verb is `solid_fillet Box 0.1`, `solid_fillet Box 0.1 all segments 16`, `solid_fillet Box 0.1 edge 0 1`, with a `result` option for the output name.

**NURBS curves and surfaces (v2.0 P7 slice 2)**

A NURBS curve (degree, control points, knots, weights) and a NURBS surface (u/v degrees, control net, knots, weights) are real kernel data in `Scene::curves` / `Scene::surfaces`, evaluated in double precision by de Boor — not a mesh. `nurbs_circle` is the exact rational circle (degree 2, 9 control points, weights 1 / √2/2 alternating): it evaluates on the circle to 2e-8. Loft / sweep / revolve build a surface and, when the profiles close it, a solid plus a mesh node from the tessellated, capped surface. Caps need closed, planar, convex profiles (a centroid fan); anything else stores the surface only and reports the reason instead of failing — the surface is real and usable. A sweep along a closed path needs no caps (capping the seam ring would put a disc inside the tube and make its edges non-manifold); a revolve about Z needs caps only at open profile ends, and a profile point on the axis is a pole, not a cap. Booleans on NURBS-derived solids are out of scope for this slice: a torus is refused by the convexity check, and a lofted cylinder (convex, valid) unions with a box at nv=2 but fails at the default nv=32 — the slice-1 boolean's T-junction splitting does not converge on the stacked-row side triangulation. `solid_from_mesh` refuses a non-convex mesh with a convexity reason. Measured volumes (tessellation error, shrinking with `nu`/`nv`): loft of two r=1 circles 2 apart 6.273 vs 2π = 6.283 (−0.16%, nu=64); sweep of an r=0.5 circle along a straight 3-long path 2.352 vs 0.75π (−0.16%); sweep torus (R=1, r=0.25) 1.228 vs 2π²Rr² = 1.234 (−0.45%, stations 32, nv=48); revolve cylinder 6.273 (−0.16%), cone 2.091 vs 2π/3 (−0.16%), torus 1.230 (−0.32%, nv=64). Solid → mesh → solid round-trips the loft cylinder with identical volume; the same loft/sweep/revolve scene exported to GLB 3× is byte-identical.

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
| `graph_node` | `graph`, `type`, `name`, `x`, `y` | `{"op":"graph_node","graph":"Body","type":"primitive","name":"Base"}` |
| `graph_set` | `graph`, `node`, `socket`, `value` | `{"op":"graph_set","graph":"Body","node":"Base","socket":"size","value":[1,1,1]}` |
| `graph_param` | `graph`, `name`, `node`, `socket`, `value?`, `type?` | `{"op":"graph_param","graph":"Parts","name":"count","node":"Arr","socket":"count","value":3}` — exposes the named socket as a parameter of the graph, so a `group` node instantiating this graph gets a `count` input with default 3. The parameter's type is taken from the socket (here `int`) and `value` must be that type, or a number coercible to it; `type`, when given, must match. A duplicate parameter name, a missing node, a missing socket, a type mismatch, or a mesh socket is refused with the reason. A parameter's default comes from `value`, or from the socket's own literal when none is given, and is refused when neither is usable. DSL verb: `graph_param Parts count Arr count 3`. |
| `graph_link` | `graph`, `node`, `from`, `socket` | `{"op":"graph_link","graph":"Body","node":"Out","from":"Base","socket":"mesh"}` |
| `graph_unlink` | `graph`, `node`, `socket` | `{"op":"graph_unlink","graph":"Body","node":"Out","socket":"mesh"}` |
| `graph_delete_node` | `graph`, `node` | `{"op":"graph_delete_node","graph":"Body","node":"Base"}` |
| `graph_evaluate` | `graph`, `node?` | `{"op":"graph_evaluate","graph":"Body"}` — bakes the output into a scene mesh node (so the normal export path carries it) and returns `data` with the output summary plus a `nodes` array: one outcome row per node. A mesh node reports `verts`, `triangles`, `volume`, `bounds_min`/`bounds_max`, `watertight`; a value node reports its `value`; a node on no path to the output reports `evaluated: false` and nothing else. A missing input, a cycle, an unknown op, or an unset op socket fails with the reason. |
| `graph_info` | `graph` | `{"op":"graph_info","graph":"Body"}` — the graph's nodes with their sockets and literals, plus a `params` array: each exposed parameter with `name`, `type`, `node`, `socket`, `default`. |
| `graph_types` | — | `{"op":"graph_types"}` — every node type with its inputs. The `op` entry carries an `ops` array: the eight wrappable ops (mirror, array, bevel, decimate, subdivide, solidify, extrude, inset) with their parameter sockets. The `group` entry notes that a group node needs `target` (a graph name) and takes its inputs from that graph's parameters. |
| `graph_delete` | `graph` | `{"op":"graph_delete","graph":"Body"}` |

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
| `import` / `import_gltf` / `import_fbx` | `path`, `replace` | `{"op":"import_gltf","path":"model.glb"}` |
| `import_obj` | `path`, `replace` | `{"op":"import_obj","path":"model.obj"}` |
| `export_obj` | `path` | `{"op":"export_obj","path":"out.obj"}` |
| `export_fbx` | `path` | `{"op":"export_fbx","path":"out.fbx"}` — FBX 7.5 (binary) via assimp. Returns `meshes`, `materials`, `textures`, `lights`, `bones`, `clips`, plus a `dropped` list and a `notice`: metallic has no FBX/Phong slot and is not written, roughness is mapped to Phong shininess as `shininess = 100 * (1 - roughness)^2`, the emissive colour is written but assimp writes no EmissiveFactor (so an assimp re-import reads emissive 0), and the exporter's CreationTimeStamp (second resolution) means two exports a second apart are not byte-identical — compare parsed content, not hashes. Geometry, UVs, normals, skinning, diffuse colour, the embedded diffuse texture and animation curves survive; lights survive as effective colour (linear colour × intensity) with spot angle, but range is not carried (assimp has no range field) — see `TODO.md`, "Pillar 2 — Export parity" and "Lighting — v1.5 Pillar 4", for the measured evidence. |
| `light_add` | `type` (`sun\|point\|spot`, default `sun`), `name`, `color` (sRGB, or `albedo`), `intensity` (≥ 0, default 1), `range` (world units, 0 = unlimited), `angle` (spot full cone, 1–180°, default 60), `translation`, `rotation` | `{"op":"light_add","type":"spot","name":"Key","translation":[0,4,0],"rotation":[-90,0,0],"intensity":3,"angle":60}` — creates a real light node. A light exists only if an agent or an import put it there; there is no default Sun. Returns the light (`type`, `color`, `intensity`, `range`, `angle_deg`, `baked: false`). |
| `light_set` | `target` (name or `id`), `type`, `color`, `intensity`, `range`, `angle`, `translation`, `rotation` | `{"op":"light_set","target":"Sun","intensity":2}` — sets only the fields given; refuses negative intensity/range and an angle outside 1–180°. |
| `light_report` | — | `{"op":"light_report"}` — every light in the scene with type, colour (sRGB), intensity, range and angle, plus per-format coverage (`glb`: KHR_lights_punctual, all types; `fbx`: effective colour only, no range; `obj`: cannot carry lights) and the baking status: all live, none baked — baking into a texture is the `light_bake` op (v2.0 P11 slice 2), which stores the baked texture in the scene store; no light is marked baked by it. |
| `render_pathtrace` | `path` (must end `.png`), `width`/`height` (8–1024, default 320×180), `samples` (1–1024, default 16), `bounces` (0–16, default 4), `seed` (0–2^53, default 0), `exposure` (> 0, default 1), `passes` (comma list of `diffuse,specular,emission,shadow,depth`, default none), `depth_far` (0.1–1000, default 10) | `{"op":"render_pathtrace","path":"out.png","samples":64,"bounces":4,"seed":7}` — the path tracer (v2.0 P11 slice 1, passes + environment + fog in slice 2): multi-bounce diffuse + GGX specular path tracing with shadows, next-event estimation over every punctual light, emissive surfaces as area lights, base-colour and metallic-roughness textures sampled. A ray that misses returns the environment radiance (procedural sky or texture, set by `env_set`) instead of black; a homogeneous fog medium attenuates rays by exp(−density × distance) and scatters them with a Henyey–Greenstein phase function (Sun shadow rays are not attenuated — the Sun is outside the medium). Materials with `sss` > 0 transmit backlight through a slab (see `set_material`). Physically based where the preview is stylised: a Point is colour×intensity/d² (not the preview's 1/(1+0.1d²)), cut to zero past `range`. Deterministic: same scene, settings and seed render byte-identically. Returns `path`, `width`, `height`, `samples`, `bounces`, `seed`, `exposure`, `triangles`, `hit_fraction`, `mean` (linear RGB), `seconds`, `bytes`, and a `passes` array (each `name` + `path`) when `passes` is given. Read-only — pushes no undo state. |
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

Family F is verification as a service: the gate other tools call. Every gate op measures the live scene against a named rule and reports the measurement with its verdict, instead of asking the caller to believe a claim. A finding is `{code, severity, mesh, message, location}` — `severity` is `fail` (the gate fails), `warn` (should fix, gate still passes) or `info` (measured, no judgement) — and `gate_fixable` adds `fix_op` / `fix_params` to each finding. `mesh` is the node's name, not the mesh name: node names are unique in the scene and are what ops address via `target`, while mesh names come from the primitive ("Cube") and repeat across nodes. All twenty gate ops are read-only: they push no undo entry, advance no tick, and write no files. The gate never fixes anything itself; it names the fix. Default budgets (overridable per call, either top-level keys or under `budgets`): `max_tris_per_mesh` 65535, `max_total_tris` 1000000, `max_materials` 16, `max_textures` 32, `max_texture_px` 4096, `max_texture_memory_mb` 256, `max_draw_calls` 512, `max_slots_per_material` 5. LOD ceilings mirror budgets.py: LOD1 60%, LOD2 30%, LOD3 15%. `gate_validate` runs the full suite (topology, budgets, material slots, UV overlap, texel density, normal strength, LOD chain, collision, scale, naming, interpenetration) and passes with zero `fail` findings. `gate_preflight` and `gate_import_sim` are fixed, documented rule tables over measured scene values — there is no target-engine SDK and no Unity, Godot or Unreal install on this host, so they predict what the target engine's documented importer does, they do not run that importer. Unity's table: 16-bit index limit 65535 vertices per mesh (fail over), texture edge 8192, Z-up to Y-up with a -90deg X rotation on import, metres in and out, quads triangulated on import. Godot's table: 32-bit indices (no 65k limit), texture edge 8192, no axis conversion (glTF is Y-up natively), metres in and out. Unreal's table: 32-bit indices, texture edge 8192, Y-up to Z-up, scale x100 on import (metres to centimetres), a COL_ / UCX_ collision proxy is required (fail without one), and a lightmap UV channel is required (fail when any mesh has no UVs). `gate_perf_predict` estimates 1 draw call per mesh node, 32 bytes per vertex, and texture bytes x 4/3 for mipmaps. `gate_shader_variants` estimates worst case 2^n over the n binary features used anywhere (base-colour texture, normal map, metallic-roughness map, occlusion map, emissive map, SSS, skinned); warn over 256, fail over 1024. `gate_uv_overlap` uses a 16x16 grid over UV space; a triangle overlaps when its UV bounding box shares a cell with another triangle, and the heatmap (16x16 triangle counts, row-major) is returned so the report can be argued with. `gate_texel_density` measures texels per world unit per face as sqrt(uv_area x texel_count / world_area) using the mesh node's base-colour texture, and reports mean / stddev / min / max and the coefficient of variation; faces over 2x the mean or under 0.5x are listed as outliers; warn over CV 0.5, fail over CV 1.0. `gate_normal_strength` decodes the PNG normal map (JPEG normal maps are refused — kiln has no JPEG decoder — and reported, never silently skipped) and measures the mean angular deviation of its texel normals from flat (0, 0, 1); under 2 deg the map is nearly flat and wasted, over 45 deg it is too strong. `gate_nonmanifold` reports edges shared by more than two faces with their endpoint positions (first 20). `gate_degenerate` reports zero-area faces (area under 1e-12), duplicate vertices (same quantised position) and non-finite vertices, with indices (first 20 each). `gate_scale_consistency` compares each mesh's world-space bounding diagonal with the scene median; over 10x either way warns. `gate_naming` enforces one convention for meshes, nodes, materials and textures alike: PascalCase letters, digits and underscores, starting with an uppercase letter, no spaces. `gate_interpenetration` tests triangle pairs in world space with a bounding-box prefilter and a segment-triangle test; coplanar overlapping triangles are NOT counted (the test has no answer for them), and a mesh pair whose triangle product exceeds 200,000 is skipped and reported as `not_checked` rather than silently passed. Collision proxies are a naming convention, not a scene type: a mesh whose name starts with `COL_` or `UCX_` is a proxy, and `gate_collision_proxy` checks that each visual mesh has a proxy whose world-space bounds contain it (1% tolerance); a scene with no proxies reports one `collision_missing` warning per visual mesh, not a failure, unless `require_collision` is set. A proxy named `COL_<visual>` / `UCX_<visual>` has an intended mesh and is not an orphan even when it fails to enclose it — only a proxy with no visual mesh at all is `collision_orphan`. `gate_fixable` follows the `verify_repair_plan` precedent: a finding whose code has a real fixing op in the kernel carries that op and its params (holes → `fill`, non-manifold → `remesh`, degenerate → `weld_distance`, inverted winding → `flip_normals`, over-budget triangles → `decimate` with ratio limit/actual, too-large texture → `texture_bake` at the budget size, UV overlap / out-of-range / texel variance → `uv_unwrap` with seams auto, LOD failures → `lod` rebuild, missing collision → `create` a box proxy sized to the visual mesh, non-enclosing proxy → `scale`, orphan proxy → `delete`, scale outlier → `scale` by median/diagonal, naming violation → `rename` to the sanitised name, interpenetration → `translate` along the least-penetration axis by the measured overlap plus 0.01 in the measured push-out direction, vertex-limit → `decimate`); a finding with no fixing op is listed under `unfixable` with the reason, never given a made-up op. One documented exception: `fill` fills a boundary loop that has no face, so a lone plane's boundary loop — which already has a face — is correctly refused by `fill` ("fill: no loop"); the `holes` → `fill` mapping applies to a missing face, not to a plane. The codes with no fixing op today are `normal_strength` (no normal-map strength op exists), `over_budget_materials`, `over_budget_textures`, `shader_variant_explosion` and `material_slots_over` (no material-merge or slot-clear op exists), and `non_finite` (no op repairs NaN/infinite vertices). That is a kernel gap, recorded here and in TODO.md, not a property of the gate.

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
| `gate_normal_strength` | `mesh` (optional), `normal_weak_deg` (default 2.0), `normal_strong_deg` (default 45.0) | `{"op":"gate_normal_strength"}` — normal-map strength validation: decodes the PNG normal map and measures the mean angular deviation of its texel normals from flat; under the weak threshold the map is nearly flat and wasted, over the strong threshold it is too strong. JPEG normal maps are refused (no JPEG decoder) and reported. Read-only. |
| `gate_nonmanifold` | `mesh` (optional) | `{"op":"gate_nonmanifold"}` — non-manifold report with locations: edges shared by more than two faces, with endpoint positions and face counts (first 20). Read-only. |
| `gate_degenerate` | `mesh` (optional) | `{"op":"gate_degenerate"}` — degenerate geometry report: zero-area faces, duplicate vertices and non-finite vertices, with indices (first 20 each). Read-only. |
| `gate_scale_consistency` | `mesh` (optional), `scale_outlier_factor` (default 10.0) | `{"op":"gate_scale_consistency"}` — scale coherence across an asset set: each mesh's world-space bounding diagonal against the scene median; over the factor either way warns. Read-only. |
| `gate_naming` | — | `{"op":"gate_naming"}` — naming-convention conformance: PascalCase letters, digits and underscores, starting with an uppercase letter, no spaces, for meshes, nodes, materials and textures alike. Read-only. |
| `gate_interpenetration` | `mesh` (optional) | `{"op":"gate_interpenetration"}` — detects mesh interpenetration in a scene: triangle-triangle intersection in world space with a bounding-box prefilter; coplanar overlaps are not counted, and a mesh pair over 200,000 triangle pairs is reported `not_checked` rather than silently passed. Each intersecting pair carries the least-penetration axis, overlap distance and push-out direction. Read-only. |
| `gate_fixable` | `mesh` (optional), `budgets` (optional object), `require_collision` (optional bool) | `{"op":"gate_fixable"}` — every finding carries the op that fixes it: the full gate suite, split into `fixable` (each finding with `fix_op` and `fix_params`) and `unfixable` (each finding with the reason no fixing op exists — today `normal_strength`, `over_budget_materials`, `over_budget_textures`, `shader_variant_explosion`, `material_slots_over` and `non_finite`). Read-only. |

**P13 registry (v3.0 P13 slice 1)**

The registry lists the 255 AI-native features by family (A–L), each with a stable id, family, status (`built` / `not_built`) and the op(s) that implement it, plus the 62 parity-equal features tracked separately (family M). It is generated from `PROPOSAL.md` §6.2 by `tools/gen_p13_registry.py` into `engine/src/scene/p13_registry.hpp`; a feature is marked `built` only when its implementing op exists, is dispatched, advertised, documented and tested. Families A (16 features), B (20 features), C (20 features), D (30 features) and E (20 features) are built; families F–L are `not_built`.

| op | arguments | example |
|---|---|---|
| `p13_list` | `family` (optional, A–M), `status` (optional, `built`/`not_built`), `novel` (optional bool), `parity` (optional bool) | `{"op":"p13_list","family":"A"}` — the registry entries matching the filters, with a count and how many are built. Read-only. |
| `p13_status` | — | `{"op":"p13_status"}` — per-family totals and built counts, plus novel (255) / parity-equal (62) / tracked (317) totals. Read-only. |

That is **290 op names**. `ping` and `initialize` report the live count, so an
agent can assert coverage rather than trusting this table.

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
