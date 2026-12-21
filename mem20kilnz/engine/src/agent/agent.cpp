#include "agent.hpp"
#include "../core/rpc.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <set>
#include <sstream>
#include <unistd.h>
#include <unordered_map>
#include <vector>

namespace kiln {
namespace {

std::string lower_copy(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(std::string s) {
    auto notsp = [](int ch) { return !std::isspace(ch); };
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), notsp));
    s.erase(std::find_if(s.rbegin(), s.rend(), notsp).base(), s.end());
    return s;
}

std::vector<std::string> split_ws(const std::string& s) {
    std::istringstream in(s);
    std::vector<std::string> t;
    std::string x;
    while (in >> x) t.push_back(x);
    return t;
}

bool is_number(const std::string& s) {
    if (s.empty()) return false;
    char* end = nullptr;
    std::strtod(s.c_str(), &end);
    return end && *end == 0;
}

float to_f(const std::string& s, float d = 0) {
    if (!is_number(s)) return d;
    return std::strtof(s.c_str(), nullptr);
}

bool parse_vec3_tokens(const std::vector<std::string>& t, size_t i, Vec3& v) {
    if (i + 2 >= t.size()) return false;
    if (!is_number(t[i]) || !is_number(t[i + 1]) || !is_number(t[i + 2])) return false;
    v = {to_f(t[i]), to_f(t[i + 1]), to_f(t[i + 2])};
    return true;
}

nlohmann::json vecj(Vec3 v) { return nlohmann::json::array({v.x, v.y, v.z}); }

const char* kSystemPrompt = R"(You are kiln, a Linux-native 3D modeler. Convert the user's request into a JSON array of operations. Output JSON only.

Each op is an object with field "op". Supported ops:
- {"op":"create","primitive":"cube|plane|sphere|cylinder|cone|torus|camera|light|sun|point|empty","name":"Box","size":[1,1,1],"translation":[0,0,0],"rotation":[0,0,0],"scale":[1,1,1],"albedo":[r,g,b],"roughness":0.45,"metallic":0}
- {"op":"delete","target":"Box"}
- {"op":"duplicate","target":"Box"}
- {"op":"rename","target":"Box","to":"Hero"}
- {"op":"select","target":"Box"}
- {"op":"move","target":"Box","translation":[x,y,z]}
- {"op":"translate","target":"Box","delta":[dx,dy,dz]}
- {"op":"rotate","target":"Box","rotation":[x,y,z]}  (degrees, absolute) or {"delta":[...]}
- {"op":"scale","target":"Box","scale":[x,y,z]}
- {"op":"color","target":"Box","albedo":[r,g,b],"roughness":0.4,"metallic":0.1}
  (albedo values are sRGB display values, 0-1 like a colour picker; the glTF exporter converts them to linear baseColorFactor on export)
- {"op":"texture_import","path":"brick.png","target":"Box","slot":"base_color","role":"normal"}
  (PNG/JPEG only; the longest edge must fit the role budget: hero 2048, normal/modular 1024, small 512)
- {"op":"texture_create","name":"T_Checker","kind":"checker|gradient|noise","size":256,"cells":8,"colors":[[1,1,1],[0,0,0]]}
  (kind "noise" takes "mode":"fbm|billow|ridged","seed":0,"octaves":4,"frequency":4)
- {"op":"set_texture","target":"Box","slot":"base_color","texture":"T_Checker"}
- {"op":"normal_strength","target":"Box","scale":0.5} or {"op":"normal_strength","target":"Box","target_mean_deg":23.5}
  (sets the material's normal_scale directly, or solves it from the PNG normal map so the effective mean deviation hits the target; a flat map is refused — scaling cannot create detail)
- {"op":"material_merge","into":"Hero","from":"HeroAlt"}
  (into wins every scalar/PBR property; empty texture slots on into adopt from's textures; nodes using from move to into; from is removed and its orphaned textures dropped and reported)
- {"op":"slot_clear","target":"Box","slot":"emissive"}
  (empties one texture slot; a texture left unreferenced is dropped from the store and reported — undo restores it)
- {"op":"uv_box","target":"Box","scale":1} or {"op":"uv_planar","target":"Box","axis":"z","scale":1}
  (generate real UVs first, then assign a texture: a mesh with no UVs cannot show one)
- {"op":"uv_unwrap","target":"Box","seams":"auto|none|[[a,b],...]","padding":0.01} or {"op":"uv_report","target":"Box"}
  (seam-based LSCM unwrap; uv_report measures the UVs a mesh already carries: area stretch and conformal ratio per chart)
- {"op":"texture_bake","target":"Box","source":"Other","size":256,"slot":"base_color","filter":"nearest|bilinear","name":"T_Baked"}
  (resamples the source mesh's texture onto the target's UV layout; source defaults to the target; only PNG sources bake)
- {"op":"parent","target":"Child","parent":"Parent"}
- {"op":"lookat","eye":[x,y,z],"center":[x,y,z]}
- {"op":"set_camera","target":"Camera","fov":50}
- {"op":"select_faces","target":"Box","region":"top|bottom|left|right|front|back|all"} or {"faces":[0,1]}
- {"op":"extrude","amount":0.5,"region":"top"}
- {"op":"inset","amount":0.15,"region":"top"}
- {"op":"delete_faces","region":"bottom"}
- {"op":"mode","mode":"face|edge|vert|object"}
- {"op":"select_edges","region":"top"} or {"axis":"y"} or {"edges":[[0,1]]}
- {"op":"select_edge_loop","region":"top"}
- {"op":"select_edge_ring","axis":"y"}
- {"op":"select_verts","region":"top"} or {"verts":[0,1,2]}
- {"op":"loop_cut","cuts":1,"axis":"y"}
- {"op":"bevel","amount":0.12}
- {"op":"subdivide","cuts":1,"region":"all"}
- {"op":"merge"}
- {"op":"fill"}
- {"op":"mirror","axis":"x"}
- {"op":"solidify","thickness":0.08}
- {"op":"array","count":4,"axis":"x","spacing":1.2} or {"offset":[1.2,0,0]}
- {"op":"spin","steps":8,"angle":360,"axis":"y"}
- {"op":"bridge"}
- {"op":"join","other":"Sphere"}
- {"op":"ground"}
- {"op":"origin"}
- {"op":"triangulate"}
- {"op":"poke"}
- {"op":"flip"}
- {"op":"dissolve"}
- {"op":"duplicate_faces","amount":0.2}
- {"op":"separate"}
- {"op":"weld","distance":0.001}
- {"op":"smooth","factor":0.5,"iters":2}
- {"op":"push","amount":0.1}
- {"op":"sphere","factor":1}
- {"op":"flatten","axis":"y"}
- {"op":"randomize","amount":0.05}
- {"op":"apply"}
- {"op":"bisect","axis":"y","distance":0}
- {"op":"snap","grid":0.1}
- {"op":"split"}
- {"op":"connect"}
- {"op":"grow"}
- {"op":"invert"}
- {"op":"linked"}
- {"op":"rig","kind":"biped|quadruped|face","pose":"tpose|apose"}
- {"op":"bind"}
- {"op":"pose","target":"UpperArm.L","rotation":[0,0,40]}
- {"op":"rest"}
- {"op":"shape","name":"smile","value":1}
- {"op":"lod"} or {"op":"lod","level":1}
- {"op":"describe"}
- {"op":"translate","delta":[0,0.2,0]}  (moves selected verts in edit mode)
- {"op":"new"}
- {"op":"undo"}
- {"op":"redo"}
- Intent compilation, Family A (v3.0 P13 slice 1). The brief is a documented grammar — shapes (cube, sphere, cylinder, cone, torus, plane), sizes (big/small/tall, numbers with m/cm/mm), colours, finishes (rough/smooth/metallic/matte/glossy), counts, placement (next to/above/under/below/behind/in front of/on the ground/centered/in a row), styles (medieval/modern/rustic/industrial/futuristic/minimal), negatives ("no cylinders", "no sharp edges"). Words outside the grammar are reported as unmapped, never guessed.
  - {"op":"intent_compile","brief":"a red cube next to a blue sphere"}  (compiles the brief into an op plan stored on the scene; run the plan's steps with apply_ops to build it)
  - {"op":"intent_clarify"}  (blocking questions for the stored brief)
  - {"op":"intent_conformance"}  (scores the live scene against the brief, 0-1 per check)
  - {"op":"intent_deviate"}  (the checks that fail, with measured values)
  - {"op":"intent_to_tests"}  (compiles the brief into a conformance suite stored on the scene)
  - {"op":"intent_style_lock","style":"medieval"}  (locks a palette and finish ranges; or pass palette/roughness/metallic/banned directly)
  - {"op":"intent_expand_set","theme":"medieval street|forest|village"}  (deterministic set plan)
  - {"op":"p13_list","family":"A"}  / {"op":"p13_status"}  (the 255 AI-native features: which are built, which are not)
- Self-verification, Family B (v3.0 P13 slice 2). Rule-based checks over the live scene, renders and journal — no vision model, no learned proportions, no ML calibration. B01 is the only mutating verify op (it applies corrections); the rest are read-only.
  - {"op":"verify_render_critique"}  (render, score, apply the correction the measurement names, repeat until it converges)
  - {"op":"verify_silhouette"}  (projected coverage mask score: coverage, components, holes, hull ratio)
  - {"op":"verify_proportion"}  (humanoid bone ratios or brief-stated sizes against the reference table)
  - {"op":"verify_conform"}  (does the render match the words: intent checks plus colour presence)
  - {"op":"verify_multi_view"}  (front/side/three-quarter/top, worst view named)
  - {"op":"verify_topology_health"}  (every defect class, per mesh)  / {"op":"verify_repair_plan"}  (ordered fix-op list)
  - {"op":"verify_adversarial"}  (decimate, displace, shrink: what broke)  / {"op":"verify_confidence"}  (weighted aggregate with reasons)  / {"op":"verify_uncertainty"}  (weakest check named)
  - {"op":"verify_hallucination_guard","claimed":[{"op":"create","name":"Box"}]}  (claimed ops the journal never saw)
  - {"op":"verify_convergence","scores":[0.5,0.7,0.71]}  (stop on measured improvement, not a guess)
  - {"op":"verify_contact_sheet","path":"sheet.png"}  (four views in one PNG)  / {"op":"verify_material_critique"}  (PBR plausibility)  / {"op":"verify_render_classify"}  (failure class, not vibe)
  - {"op":"verify_oracle_synth","type":"chair"}  (author a pass/fail oracle for an asset type)  / {"op":"verify_spec_oracle_run"}  (run the stored suite)
  - {"op":"verify_evidence","dir":"evidence"}  (bundle: renders, metrics, spec, journal)  / {"op":"verify_self_diff","baseline":"evidence/manifest.json"}  (what changed)  / {"op":"verify_regression_gate","baseline":"evidence/manifest.json"}  (block a degrading change)
- Provenance and determinism, Family C (v3.0 P13 slice 3). Seeds, recipes, stamps, lineage and rebuild checks over the op journal — no model anywhere; hashes are kiln-local FNV-1a, not braid CIDs.
  - {"op":"prov_seed","seed":42}  (set the generation seed; bare prov_seed reports it)  / {"op":"prov_recipe"}  (the op journal as the recipe; prov_recipe embed turns GLB embedding on)  / {"op":"prov_replay"}  (rebuild from the live journal, or from a file's embedded recipe with "path")
  - {"op":"prov_stamp"}  (spec hash + engine version + op-set version; prov_stamp store saves it)  / {"op":"prov_environment"}  (engine build, flags, platform)  / {"op":"prov_rng_isolation","stream":"hero","count":8}  (independent deterministic draws per stream)
  - {"op":"prov_determinism_check","build":true}  (two rebuilds byte-identical?)  / {"op":"prov_determinism_check","a":"x.glb","b":"y.glb"}  (two files byte-identical?)  / {"op":"prov_cross_machine"}  (conditions for cross-machine determinism)
  - {"op":"prov_vertex_lineage"}  (which op produced which vertex)  / {"op":"prov_scene_graph_lineage"}  (prompt -> op -> node -> mesh)  / {"op":"prov_change_journal"}  (attributed change log)
  - {"op":"prov_rebuild_verify"}  (replay, export, byte-compare with the reference)  / {"op":"prov_tamper_detect"}  (against the stored manifest; prov_tamper_detect store saves it)  / {"op":"prov_lineage_through_edit","mesh":"Cube"}  (the op chain that touched one mesh)
  - {"op":"prov_semantic_diff","from":0,"to":5}  (what changed between two journal points)  / {"op":"prov_intent_diff"}  (human ops vs agent ops)  / {"op":"prov_braid_commit"}  (content-addressed lineage commit record; verify re-derives the chain)
  - {"op":"prov_recipe_portable"}  (does the recipe run on another machine?)  / {"op":"prov_recipe_minimize"}  (smallest reproducing op set)  / {"op":"prov_honest_origin"}  (generated vs authored vs imported, per mesh)
- Agent protocol, Family D (v3.0 P13 slice 4). Many actors sharing one scene: schemas, capability handshake, atomic batches, dry runs, idempotency, pre/postconditions, invariants, read-only sessions, forks, locks, leases, costs, budgets, jobs, streams, dependency order, error taxonomy, receipts, reviewable plans and the op-set version. Time is a logical tick (one per applied mutating op); leases expire in ticks, not seconds. Receipts are unsigned content hashes; signing is the caller's job.
  - {"op":"proto_schema","name":"create"}  (parameter table for one op)  / {"op":"proto_capabilities","requested":["create","decimate"]}  (which wanted ops exist)  / {"op":"proto_gap","ops":["creat"]}  (nearest known op for an unknown name)
  - {"op":"proto_transaction","ops":[...]}  (all ops or none)  / {"op":"proto_dry_run","ops":[...]}  (predict on a clone; file ops never run)  / {"op":"proto_idempotency","inner":{...},"key":"k1"}  (a retried op cannot double-apply)
  - {"op":"proto_preconditions","inner":{...}}  / {"op":"proto_postconditions","inner":{...}}  / {"op":"proto_invariants"}  (scene lint)  / {"op":"proto_readonly","action":"start","session":"s1"}  (start/end/list)
  - {"op":"proto_fork","action":"fork","branch":"feature"}  (fork/checkout/merge/delete/list)  / {"op":"proto_lock","action":"acquire","owner":"alice"}  (acquire/release/list; scope defaults to the scene)  / {"op":"proto_lease","action":"acquire","owner":"alice","ttl":10}  (acquire/release/renew/list; ttl is ticks)
  - {"op":"proto_cost_estimate","inner":{...}}  / {"op":"proto_budget_plan","mesh":"Cube","max_tris":1000}  / {"op":"proto_constraint_solve","meshes":[{"name":"Cube"}],"total_tris":1000}  / {"op":"proto_parallel_partition","ops":[...]}  (independent op sets)
  - {"op":"proto_partial_failure","ops":[...]}  (apply what can apply, report the rest)  / {"op":"proto_checkpoint","action":"create","ops":[...]}  (create/apply/resume/restart/status/delete/list)  / {"op":"proto_job","action":"create","ops":[...]}  (create/step/cancel/status/list)
  - {"op":"proto_stream","what":"journal","since":0,"count":10}  (chunked results)  / {"op":"proto_dep_resolve","ops":[...]}  (dependency order, then atomic apply)  / {"op":"proto_error_taxonomy"}  (the error table)  / {"op":"proto_self_describing_error","message":"..."}  (class + fix op)
  - {"op":"proto_status"}  (verified status: journal replay + invariants; a claim is verified, never asserted)  / {"op":"proto_namespace","action":"create","namespace":"alice"}  (create/assign/delete/list; create with "namespace" prefixes node names)  / {"op":"proto_receipt"}  (hash-chain receipt for a journal entry)
  - {"op":"proto_plan_apply","action":"plan","ops":[...]}  (plan/review/apply/status/delete/list)  / {"op":"proto_cost_benefit","routes":[{"name":"a","ops":[...]}]}  (cheapest route)  / {"op":"proto_opset_version"}  ("1:<count>:<hash>"; pass "seen" to detect a change)

- Generation strategy, Family E (v3.0 P13 slice 5). Deterministic seeded variation of an intent plan, scored by a named fitness (critique 0.5 / conformance 0.3 / budget 0.2, renormalized over the components that apply). No neural model: a seed jitters the plan (size +/-5%, translation +/-0.1, albedo +/-0.05, curved segments from {12,24,32,48}) through a splitmix64 stream. Candidates build on fresh scenes; only apply/materialize writes the winner live, atomically. Quarantine keeps the failed plan so it can be restored, never silently retried. Style is material parameters only, never reshaped geometry.
  - {\"op\":\"gen_seed_search\",\"brief\":\"a red cube\",\"count\":8}  (ranked candidates; apply materializes the winner)  / {\"op\":\"gen_population\",\"brief\":\"a red cube\",\"count\":8,\"keep\":2,\"name\":\"p1\"}  (score, keep the best, the rest recorded rejected)  / {\"op\":\"gen_novelty\",\"population\":\"p1\"}  (most novel seed + a diverse subset)
  - {\"op\":\"gen_quarantine\",\"action\":\"list\"}  (list/add/restore/clear; restore rebuilds the stored plan)  / {\"op\":\"gen_budget_first\",\"brief\":\"a red sphere\",\"max_tris\":1000}  (budget from the start; over-budget candidates rejected with the count named)  / {\"op\":\"gen_family\",\"mesh\":\"Cube\",\"count\":3}  (variants of one approved design, scored by critique + fidelity)
  - {\"op\":\"gen_style_transfer\",\"source\":\"Cube\",\"target\":\"Ball\"}  (material parameters only: albedo, roughness, metallic, emission, sss)  / {\"op\":\"gen_set_coherence\"}  (scale to the reference/median longest dimension, palette remap, unified roughness/metallic)  / {\"op\":\"gen_diversity\",\"threshold\":0.1}  (pairwise feature distances; cull quarantines the lower-fitness duplicate)
  - {\"op\":\"gen_coverage\",\"types\":[\"cube\",\"sphere\"]}  (which types are present, which are missing)  / {\"op\":\"gen_gap_drive\",\"plan\":\"cov1\"}  (one brief per missing type, best of 3 seeds, materialized)  / {\"op\":\"gen_cluster_prompts\",\"prompts\":[\"a red cube\",\"a red box\"]}  (token Jaccard + union-find, default threshold 0.6)
  - {\"op\":\"gen_retry_strategy\",\"brief\":\"a red cube\",\"failure\":\"too many triangles\"}  (a different strategy for the cause, never a repeat; unhandled causes are recorded with no strategy)  / {\"op\":\"gen_learn_prompt\",\"brief\":\"a detailed red cube\",\"failure\":\"too many triangles\"}  (fixed rewrite table; unhandled causes recorded with no rewrite)  / {\"op\":\"gen_category_templates\",\"action\":\"list\"}  (list/get/add/instantiate; built-ins use grammar shape words only)
  - {\"op\":\"gen_negative_prompt\",\"brief\":\"a red cube\",\"negatives\":[\"sphere\"]}  (stored per brief; candidates that violate a negative are rejected with the reason named)  / {\"op\":\"gen_weight_schedule\",\"action\":\"create\",\"name\":\"s1\",\"preset\":\"balanced\"}  (balanced / conformance_first / diversity_first / budget_first; step function by generation)  / {\"op\":\"gen_curriculum\",\"briefs\":[\"a red cube\",\"a red cube next to a blue sphere\"]}  (simple-to-complex order; next returns the following brief)
  - {\"op\":\"gen_reference_lock\",\"action\":\"lock\",\"mesh\":\"Cube\"}  (pin a reference as a style anchor; check scores a mesh against it)  / {\"op\":\"gen_batch_scoring\"}  (a whole batch: 0.5 mean fitness + 0.3 diversity + 0.2 coherence)

- Verification as a service, Family F (v3.0 P13 slice 6). The gate other tools call: every op measures the live scene against a named rule and reports the measurement with its verdict. All gate ops are read-only; the gate never fixes anything itself, it names the fix. Preflight and import-sim are fixed, documented rule tables over measured scene values — no target-engine SDK and no engine install on this host. Collision proxies are a naming convention (COL_ / UCX_ meshes). Findings with no fixing op in the kernel are listed under `unfixable` with the reason, never given a made-up op.
  - {\"op\":\"gate_validate\"}  (the full gate suite: topology, budgets, UV, texel density, normals, LODs, collision, scale, naming, interpenetration)  / {\"op\":\"gate_budget\",\"max_total_tris\":1000}  (enforce poly, texture and material budgets)  / {\"op\":\"gate_report\"}  (machine-readable conformance report, schema kiln-gate-report/1)
  - {\"op\":\"gate_preflight\",\"target\":\"unity\"}  (pre-flight for unity, godot or unreal)  / {\"op\":\"gate_import_sim\",\"target\":\"unreal\"}  (predict what the target engine will do: triangulation, axis conversion, scale, vertex splits)  / {\"op\":\"gate_perf_predict\"}  (draw calls, triangles, texture memory: 1 draw call per mesh node, 32 bytes per vertex, texture bytes x 4/3 for mipmaps)
  - {\"op\":\"gate_texture_budget\"}  (texture memory and dimension budgets)  / {\"op\":\"gate_shader_variants\"}  (worst case 2^n over the binary features used anywhere)  / {\"op\":\"gate_lod_chain\"}  (each LOD reduces and stays valid, ratios under the 60/30/15% ceilings)
  - {\"op\":\"gate_collision_proxy\"}  (COL_ / UCX_ proxies enclose the visual mesh)  / {\"op\":\"gate_material_count\"}  (material and slot budgets)  / {\"op\":\"gate_uv_overlap\"}  (16x16 UV heatmap; a face overlaps when it shares a cell with another face)
  - {\"op\":\"gate_texel_density\"}  (texels per world unit per face; variance reported as coefficient of variation)  / {\"op\":\"gate_normal_strength\"}  (mean angular deviation of the normal map from flat; under 2 deg is wasted, over 45 deg is too strong)  / {\"op\":\"gate_nonmanifold\"}  (edges shared by more than two faces, with locations)  / {\"op\":\"gate_degenerate\"}  (zero-area faces, duplicate vertices, non-finite vertices)
  - {\"op\":\"gate_scale_consistency\"}  (bounding diagonal vs the scene median; over 10x either way warns)  / {\"op\":\"gate_naming\"}  (PascalCase letters, digits and underscores, starting uppercase, no spaces)  / {\"op\":\"gate_interpenetration\"}  (triangle-triangle intersection in world space; coplanar overlaps not counted)  / {\"op\":\"gate_fixable\"}  (every finding with its fixing op, or under `unfixable` with the reason)

- Novel geometry intelligence, Family G (v3.0 P13 slice 7). Analysis and self-repair that mesh editors do not do. Thirteen geo ops measure and are read-only; seven repair and mutate (canonicalize, silhouette_decimate, lod_autorepair, symmetry_repair, pack_feedback, retopo_agent, and budget_allocate with `apply`). Visibility is measured with a real software rasterizer (orthographic, 64x64, six axis views, z-buffered). `geo_engine_breakage` and `geo_rig_from_image` are honest about their limits: breakage is a fixed Unity rule table over measured values, no Unity install on this host; the rig proposal reads a PNG silhouette's proportions, it does not see a pose.
  - {\"op\":\"geo_explain\"}  (describe a mesh in words: shape class, size, what's odd)  / {\"op\":\"geo_defect_survey\"}  (full defect census by class, with locations)  / {\"op\":\"geo_mesh_diff\",\"a\":\"Cube\",\"b\":\"Ball\"}  (semantic diff: counts, volume, Hausdorff distance)  / {\"op\":\"geo_canonicalize\",\"a\":\"Cube\",\"b\":\"Ball\"}  (centre, uniform scale to unit longest edge, principal-axis alignment)
  - {\"op\":\"geo_curvature_budget\"}  (where curvature is concentrated, by dihedral buckets)  / {\"op\":\"geo_poly_attribution\"}  (which feature costs which triangles, by crease-split regions)  / {\"op\":\"geo_cost_per_pixel\"}  (triangles per visible pixel from six rasterized views)  / {\"op\":\"geo_silhouette_decimate\",\"ratio\":0.5}  (decimate until the silhouette IoU meets the threshold, backing off to gentler ratios)
  - {\"op\":\"geo_lod_autorepair\"}  (detect and fix holes and flips in generated LODs)  / {\"op\":\"geo_symmetry_detect\"}  (the asset's real symmetry plane, by mirror distance)  / {\"op\":\"geo_symmetry_repair\"}  (average paired vertices across the detected plane; unpaired vertices left alone)  / {\"op\":\"geo_anomaly\"}  (spikes, pinches, self-intersection, flipped normals)
  - {\"op\":\"geo_health_score\"}  (one 0..1 health number with itemised deductions)  / {\"op\":\"geo_budget_allocate\",\"total_tris\":1000}  (spend a triangle budget where it is visible; plan only unless `apply` is true)  / {\"op\":\"geo_detail_allocate\"}  (spend texels where they are seen, by face visibility)  / {\"op\":\"geo_engine_breakage\"}  (predict what Unity will complain about, from its documented importer rules)
  - {\"op\":\"geo_pack_feedback\"}  (UV packing that iterates on measured overlap)  / {\"op\":\"geo_rig_from_image\",\"path\":\"ref.png\"}  (propose a rig and bone map from a PNG silhouette)  / {\"op\":\"geo_retopo_agent\"}  (quad retopology that re-runs on measured defect feedback)  / {\"op\":\"geo_complexity_map\"}  (agent-readable per-voxel complexity map)

- Cross-engine interop, Family H (v3.0 P13 slice 8). Format handling as intent preservation: every conversion reports what it keeps, loses, or approximates in intent terms. H13/H14 are a cleanroom FBX 7.4 reader and writer (geometry, normals, UVs, Phong materials with PBR custom properties, hierarchy, transforms; no skinning, animation, lights or embedded textures yet). H15 is a faceted STEP/IGES subset (triangles as planar faces, millimetres). H16 is USDA text and USDZ (stored-entry zip); the binary .usd crate is not supported. H17 is Alembic geometry-cache read/write via the real Alembic 1.8.12 SDK (vendored): Ogawa .abc, one OPolyMesh per mesh node under an OXform carrying the node's world matrix, per-vertex normals and UVs, static single sample; no skinning, animation, materials or lights. Target-engine checks are fixed documented rule tables over measured scene values — no Unity, Godot or Unreal install on this host. Draco, meshopt and KTX2 are detected and honestly reported unsupported (no decoders in kiln).
  - {\"op\":\"interop_intent_preserving\",\"format\":\"fbx\"}  (convert and report what was lost, in intent terms; writes the file when `path` is given)  / {\"op\":\"interop_lossy_predict\",\"format\":\"glb\"}  (predict loss before converting)  / {\"op\":\"interop_auto_format\",\"target\":\"godot\"}  (choose the right format for a target engine)  / {\"op\":\"interop_multi_target\"}  (one asset, validated for Unity, Godot and Unreal in a single call)
  - {\"op\":\"interop_roundtrip_gate\"}  (round-trip verification as a standard gate: export, re-import, compare counts/volume/bounds)  / {\"op\":\"interop_extension_aware\",\"path\":\"model.glb\"}  (Draco, meshopt, KTX2 detection and handling)  / {\"op\":\"interop_unit_normalize\",\"units\":\"cm\",\"up\":\"z\"}  (auto-normalize scale, units and axis)  / {\"op\":\"interop_material_intent\",\"format\":\"fbx\"}  (preserve material intent across formats)
  - {\"op\":\"interop_rig_map_infer\",\"source_root\":\"Hips\",\"target_root\":\"Hips\"}  (auto-infer a bone map between two rigs)  / {\"op\":\"interop_retarget_foot\",\"clip\":\"Walk\",\"source_root\":\"Hips\",\"target_root\":\"Hips\"}  (retarget animation preserving foot contacts)  / {\"op\":\"interop_axis_convert\",\"from_up\":\"y\",\"to_up\":\"z\"}  (Y-up / Z-up / handedness conversion, verified by round-trip)  / {\"op\":\"interop_bake_transforms\"}  (bake transform hierarchies safely; skinned and shared meshes are refused with the reason)
  - {\"op\":\"interop_fbx_write\",\"path\":\"model.fbx\"}  (cleanroom FBX 7.4 writer, binary or `format` ascii)  / {\"op\":\"interop_fbx_read\",\"path\":\"model.fbx\"}  (cleanroom FBX reader, binary or ASCII)  / {\"op\":\"interop_step\",\"path\":\"model.step\",\"format\":\"step\",\"action\":\"write\"}  (STEP and IGES read/write, faceted subset)  / {\"op\":\"interop_usd\",\"path\":\"model.usda\",\"format\":\"usd\",\"action\":\"write\"}  (USD and USDZ read/write)  / {\"op\":\"interop_alembic\",\"path\":\"model.abc\",\"action\":\"write\"}  (Alembic geometry-cache read/write, Ogawa .abc via the real SDK)  / {\"op\":\"interop_compat_report\",\"target\":\"unity\"}  (full compatibility report for a target engine, schema kiln-compat-report/1)

- Rigging and animation intelligence, Family I (v3.0 P13 slice 9). The animation domain taken seriously: rigs from measured proportions, motion analysed and repaired from what the clip actually does, gaits and plans synthesised as real keyframes. No learned motion model and no pose estimator anywhere: gaits are named phase curves over the biped's real bone names, plans solve the live two-bone IK toward a stated goal. Retargeting and motion blending preserve foot contacts by vertical root correction at planted frames (joint angles remap 1:1 by name); foot-slide removal shifts the Hips location keys. Pole vectors come from live chain geometry; FK/IK blending interpolates Euler degrees and reports the tip positions so the blend can be checked.
  - {\"op\":\"rig_from_proportions\",\"height\":1.7,\"leg_length\":0.85}  (biped rig from measured proportions; digitigrade adds metatarsals)  / {\"op\":\"rig_family\",\"family\":\"fish\",\"segments\":6}  (biped, quadruped, avian, insect, serpent or fish, with measured height/span)  / {\"op\":\"rig_digitigrade\",\"stance\":\"digitigrade\"}  (convert leg chains between digitigrade and plantigrade, heel height measured before/after)  / {\"op\":\"rig_facial\",\"head_mesh\":\"Head\"}  (face and ear rig placed from measured head-mesh bounds)
  - {\"op\":\"rig_control_rig\",\"mode\":\"auto\"}  (FK for the axial chain, IK for limb tips; fk/ik/both delegate to the kernel control rig)  / {\"op\":\"rig_map_infer\",\"source_root\":\"Hips\",\"target_root\":\"Hips\"}  (bone map by name tokens, hierarchy depth and bone-length ratio, with roles and confidence)  / {\"op\":\"rig_retarget\",\"clip\":\"Walk\",\"source_root\":\"Hips\",\"target_root\":\"Hips\"}  (retarget with foot-contact preservation; writes `<clip>_retargeted`)  / {\"op\":\"rig_foot_slide\",\"clip\":\"Walk\"}  (detect foot sliding; `\"apply\": true` removes it)
  - {\"op\":\"rig_ground_align\",\"ground_y\":0}  (plant onto a ground mesh or plane, tilt from the measured slope between the feet)  / {\"op\":\"rig_pole_vector\",\"tip\":\"Hand.L\"}  (pole vector, bend angle; `\"apply\": true` with `\"pole\"` twists the mid joint)  / {\"op\":\"rig_fk_ik_blend\",\"tip\":\"Hand.L\",\"target\":[0.5,1.2,0.3],\"blend\":0.5}  (FK/IK blend for a two-bone chain, tip positions reported)  / {\"op\":\"rig_weight_norm\"}  (diagnose weight defects per class, apply the minimal cleanup)
  - {\"op\":\"rig_mocap_import\",\"path\":\"walk.bvh\"}  (BVH/FBX import plus cleanup: static rotation tracks dropped, foot sliding removed)  / {\"op\":\"rig_motion_blend\",\"a\":\"Walk\",\"b\":\"Run\",\"weight\":0.5}  (blend two clips into a new clip, contact-aware)  / {\"op\":\"rig_procedural_gait\",\"gait\":\"walk\",\"frames\":24}  (walk, run or idle cycle as real keyframes)  / {\"op\":\"rig_motion_plan\",\"goal\":{\"type\":\"reach\",\"bone\":\"Hand.R\",\"target\":[0.5,1.2,0.3]}}  (plan reach, move_to, crouch or look_at as a keyframed clip, reached error measured)
  - {\"op\":\"rig_validate\"}  (every rig problem: orphans, cycles, duplicates, zero-length bones, asymmetry, missing bones, bad weights, dangling controls)  / {\"op\":\"rig_solve_report\"}  (which solver produced a pose and why: constraints re-run, IK residuals, per-bone provenance)
- Animation, all of it (v4.0 P6). F-curves are first-class: curve_report lists keys/interp/ease/tangents and samples a frame; curve_edit deletes, moves, retimes (scale_time/offset_time, collision-refused) and sets value/interp/ease/tangents. Easing warps segment time with the analytic sine/quad/cubic/quart/expo/circ/back/bounce/elastic in/out/inout curves (key op takes "ease"; ease_eval measures one). Drivers compute one channel component from another by a named expression (linear/square/sqrt/sine/abs, scale/offset/clamp), cycle-refused, evaluated in dependency order after the clip sample. NLA strips place clips on the timeline with repeat, weight, fades and replace/additive blending over the active clip, in stack order. anim_bake samples the stack (or one clip, optionally with drivers) into a plain linear clip, which is how easing/NLA/drivers reach glTF. motion_path keys a node or rig root along an arc-length-parameterized Catmull-Rom spline through waypoints, facing travel direction.
  - {\"op\":\"curve_report\",\"clip\":\"bob\",\"frame\":12}  (curves, keys, sampled value)  / {\"op\":\"curve_edit\",\"action\":\"set_ease\",\"target\":\"Box\",\"channel\":\"location\",\"frame\":1,\"ease\":\"cubic_out\"}  (delete/move/set_value/set_interp/set_ease/set_tangents/scale_time/offset_time)  / {\"op\":\"ease_eval\",\"ease\":\"bounce_out\",\"u\":0.5}  (analytic easing value; no args lists all 28)
  - {\"op\":\"driver_add\",\"name\":\"gear\",\"source\":\"Wheel\",\"source_channel\":\"rotation\",\"source_axis\":\"x\",\"target\":\"Axle\",\"target_channel\":\"rotation\",\"target_axis\":\"x\",\"mode\":\"linear\",\"scale\":-0.5}  / {\"op\":\"driver_eval\"}  (apply drivers now; set_frame applies them too)  / {\"op\":\"nla_add\",\"name\":\"wave\",\"clip\":\"Wave\",\"start\":10,\"weight\":0.5,\"fade_in\":6,\"blend\":\"additive\"}  / {\"op\":\"nla_report\",\"frame\":12}  (strips with influence at a frame)
  - {\"op\":\"anim_bake\",\"name\":\"baked\",\"source\":\"stack\",\"drivers\":true}  (stack to plain clip for export)  / {\"op\":\"motion_path\",\"target\":\"Hips\",\"name\":\"patrol\",\"frames\":96,\"waypoints\":[[0,1,0],[2,1,0],[2,1,2],[0,1,2]],\"closed\":true}  (constant-speed spline, facing travel)
- Curves, text, metaballs, volumes, clouds (v4.0 P8). text_create extrudes a string from a real TrueType font file on the host (cleanroom glyf/cmap/hmtx/kern reader; no font vendored, missing font refused by name; kern-table kerning, no GPOS, no hinting). Metaballs are an implicit field with compact support (Wyvill polynomial, negative strength carves), evaluable analytically and polygonized by scalar-field surface nets. Clouds are bounded heterogeneous volumes (fBm value-noise extinction in a box with edge falloff) the path tracer renders by delta tracking with quadrature shadow transmittance; noise 0 is a constant-density box that reproduces Beer-Lambert exactly. curve_measure reports NURBS arc length and bounds; curve_mesh builds a capped bevel tube along a curve with parallel-transport frames.
  - {\"op\":\"text_create\",\"text\":\"Kilnz\",\"name\":\"Sign\",\"size\":1.0,\"depth\":0.2}  (extruded text mesh, watertight, advance measured)  / {\"op\":\"metaball_create\",\"name\":\"Blob\",\"threshold\":0.5,\"balls\":[{\"center\":[0,0.5,0],\"radius\":1.0}]}  / {\"op\":\"metaball_add\",\"set\":\"Blob\",\"center\":[0.8,0.5,0],\"radius\":0.8}  / {\"op\":\"metaball_field\",\"set\":\"Blob\",\"point\":[0,0.5,0]}  (analytic field + gradient)  / {\"op\":\"metaball_polygonize\",\"set\":\"Blob\",\"resolution\":64}  (isosurface mesh, volume measured)
  - {\"op\":\"cloud_create\",\"name\":\"Cumulus\",\"center\":[0,3,0],\"size\":[6,2,4],\"density\":1.5,\"coverage\":0.3}  / {\"op\":\"cloud_density\",\"cloud\":\"Cumulus\",\"point\":[0,3,0]}  (sigma_t at a point)  / {\"op\":\"cloud_report\",\"cloud\":\"Cumulus\"}  (mean density, per-axis optical depth + transmittance)
  - {\"op\":\"curve_measure\",\"curve\":\"Rail\"}  (arc length + bounds)  / {\"op\":\"curve_mesh\",\"curve\":\"Rail\",\"radius\":0.05,\"sides\":12,\"stations\":64}  (capped tube along the curve)
- Physics (v4.0 P12). Fixed-step deterministic CPU simulation, double precision; a simulation is a pure function of its spec and mutates only when it bakes a clip or writes a node. Rigid bodies are spheres/oriented boxes with inertia, restitution and friction, contacts sphere-sphere/sphere-box/box-box/planes, distance-rod and spring constraints. Cloth and soft bodies are PBD (distance constraints; soft adds a volume/pressure constraint) against plane/sphere colliders. Particles are a seeded emitter with cone spread, lifetime, drag and plane bounce. Force fields are analytic accelerations (gravity/wind/wind_drag/drag/vortex/attractor) shared by every solver. Bake to ship: rigid and particles bake location/rotation/scale clip tracks, cloth/soft bake shape keys plus a morph-weights clip, all exporting to GLB.
  - {\"op\":\"physics_field\",\"kind\":\"vortex\",\"point\":[1,0,0],\"strength\":2}  (field acceleration at a point)  / {\"op\":\"physics_rigid\",\"bodies\":[{\"name\":\"Ball\",\"position\":[0,2,0],\"radius\":0.5,\"restitution\":0.8}],\"steps\":480,\"bake_clip\":\"drop\"}  (drop and bounce, baked to a clip)
  - {\"op\":\"physics_cloth\",\"nx\":11,\"ny\":11,\"pin_edge\":\"top\",\"steps\":240,\"node\":\"Curtain\",\"bake_clip\":\"drape\"}  (PBD cloth, morph bake)  / {\"op\":\"physics_soft\",\"radius\":0.5,\"center\":[0,1,0],\"steps\":240,\"node\":\"Jelly\",\"bake_clip\":\"squash\"}  (soft sphere drop)
  - {\"op\":\"physics_particles\",\"burst\":100,\"rate\":60,\"lifetime\":2,\"seed\":7,\"steps\":240}  (seeded emitter; same seed, same hash)
- Sequencer + motion tracking (v4.0 P14). The sequencer is a strip timeline stored on the scene: scene strips (live scene posed by apply_frame at a mapped scene frame, through a named camera), colour strips and image strips on numbered channels, composited bottom-up with opacity and fade ramps (a crossfade is the incoming strip fading in over what is beneath). seq_report is the exact cut list; seq_render writes a real MJPEG AVI and/or PNG frames with exact frame counts. Audio strips (kind audio, WAV path, gain, source_offset_s, frame fades) mix sample-accurately onto the frame grid and mux into the AVI as a PCM stream, with an optional WAV sidecar (audio_path); seq_config sets sample_rate/channels. Motion tracking is classical NCC template matching (fixed first-frame template, parabolic subpixel peak, lost flag under a named score) over rendered scene frames or supplied PNGs; track_camera solves the camera by Levenberg-Marquardt PnP over the renderer's exact projection from tracked points plus known 3D points, roll included (rotation_deg.z, init_roll_deg to seed it), and can bake a camera node + clip. track_validate measures tracker drift and solve error on synthetic footage with a known camera path. Round 2 (v8 slice 11): seq_frame_stack_report measures the per-frame layer stack and composite alpha, seq_channel_load_report channel utilization/gaps, seq_audio_mix_report the peak gain-sum clip-risk bound; seq_gap_fill_solve fills a channel gap measured, seq_rendersize_solve sets config size from an image strip's texture; stroke_layer_timing_report is the exposure sheet, stroke_pressure_profile_report arc-weighted pressure, stroke_cap_solve and stroke_bake_transform_solve measured stroke edits.
  - {\"op\":\"seq_add\",\"name\":\"ShotA\",\"kind\":\"scene\",\"start\":1,\"duration\":48,\"source_in\":1,\"camera\":\"CamA\"}  / {\"op\":\"seq_add\",\"name\":\"ShotB\",\"kind\":\"scene\",\"start\":41,\"duration\":48,\"source_in\":1,\"camera\":\"CamB\",\"channel\":1,\"fade_in\":8}  (8-frame crossfade)  / {\"op\":\"seq_report\"}  (cut list)  / {\"op\":\"seq_render\",\"path\":\"cut.avi\"}  (exact frames, MJPEG AVI)
  - {\"op\":\"track_points\",\"seeds\":[{\"name\":\"corner\",\"x\":120.5,\"y\":80.5}],\"frame_start\":1,\"frame_end\":48,\"store\":\"shot1\"}  / {\"op\":\"track_camera\",\"track\":\"shot1\",\"points3d\":{\"corner\":[0.5,1,0]},\"init_eye\":[4,2,6],\"bake_clip\":\"solved\"}  (PnP solve, baked camera clip)  / {\"op\":\"track_validate\",\"points3d\":[{\"name\":\"corner\",\"point\":[0.5,1,0]}]}  (drift + pose error vs known path)
- FreeCAD tail (v4.0 P15): Draft, Path/CAM, Robot, BIM, Inspection, Measure (STEP/IGES already existed, Family H). Draft is a named 2D entity set on a plane (line/rectangle/circle/arc/polyline/dimension/annotation; dimensions carry measured values) exported to SVG/DXF. cam_toolpath makes a 2.5D profile/pocket/drill toolpath with tool-radius offset and stepdown passes, emitting millimetre G-code (scene metres x1000) with feed/spindle recorded; no machine is controlled. Robot is a serial kinematic chain: exact FK, damped-least-squares IK with joint limits and measured end-effector error (position only). BIM elements are parametric wall (real opening cutouts)/slab/column/beam mesh nodes with analytic quantities checked against measured mesh volume. inspect_deviation measures closest-surface deviation of a mesh against a reference (max/RMS/signed/within-tolerance). measure_query answers distance/angle/length/area/volume directly.
  - {\"op\":\"draft_create\",\"name\":\"Plan\"}  / {\"op\":\"draft_add\",\"draft\":\"Plan\",\"kind\":\"rectangle\",\"corner\":[0,0],\"size\":[4,3]}  / {\"op\":\"draft_add\",\"draft\":\"Plan\",\"kind\":\"dimension\",\"from\":[0,0],\"to\":[4,0],\"offset\":-0.5}  / {\"op\":\"draft_report\",\"draft\":\"Plan\"}  / {\"op\":\"draft_export\",\"draft\":\"Plan\",\"path\":\"plan.svg\",\"format\":\"svg\"}
  - {\"op\":\"cam_toolpath\",\"mode\":\"pocket\",\"shape\":\"rectangle\",\"size\":[0.2,0.1],\"tool_diameter\":0.01,\"depth\":0.03,\"stepdown\":0.01,\"feed\":800,\"spindle\":12000,\"path\":\"pocket.nc\"}  (mm G-code, passes + cut length + time estimate)
  - {\"op\":\"robot_create\",\"name\":\"Arm\",\"joints\":[{\"axis\":\"z\",\"length\":1},{\"axis\":\"z\",\"length\":1}]}  / {\"op\":\"robot_fk\",\"robot\":\"Arm\",\"angles_deg\":[90,-90]}  / {\"op\":\"robot_ik\",\"robot\":\"Arm\",\"target\":[1,1,0]}  (error + converged reported)
  - {\"op\":\"bim_element\",\"name\":\"Wall1\",\"kind\":\"wall\",\"length\":6,\"height\":3,\"thickness\":0.2,\"openings\":[{\"x\":1,\"width\":1,\"height\":2.1,\"sill\":0}]}  / {\"op\":\"bim_report\"}  (quantities by kind)  / {\"op\":\"inspect_deviation\",\"mesh\":\"Part\",\"reference\":\"Ref\",\"tolerance\":0.001}  / {\"op\":\"measure_query\",\"kind\":\"distance\",\"points\":[[0,0,0],[3,4,0]]}


- Collaborative agent modelling (beyond v3.0): several named actors building ONE scene through the shared journal. collab_join/collab_leave register presence; collab_presence reports who is present, each actor's last journaled action, and the journal head (length + hash) to base work on. collab_submit takes an actor, the journal length their batch was authored against (base), and an op batch: base == head fast-forwards; a stale base merges when the batch touches disjoint objects from everything that landed since, and refuses naming every conflict (object, intervening entry, actor) when it does not — refused submissions are journaled with their conflict record, readable via collab_log. Touch sets are name-based and conservative: identity fields (target/name/mesh/object/node/parent/child), scene-wide for selection/index/scene ops. collab_undo reverts one actor's submission by replaying the journal without it, refusing when later work touched the same objects, so one actor's undo never clobbers another's. collab_replay proves the journal alone reconstructs the live scene byte-for-byte. Transport is this engine's RPC channel: actors share one engine, submissions serialize in journal order; there is no network server and no multi-process sync is claimed.
  - {\"op\":\"collab_join\",\"actor\":\"alice\"}  / {\"op\":\"collab_presence\"}  (who is here, last actions, journal head)  / {\"op\":\"collab_submit\",\"actor\":\"alice\",\"base\":12,\"ops\":[{\"op\":\"create\",\"primitive\":\"cube\",\"name\":\"Crate\"}]}  (merge or named conflicts)  / {\"op\":\"collab_undo\",\"actor\":\"alice\"}  (revert own last submission)  / {\"op\":\"collab_log\"}  (the shared journal)  / {\"op\":\"collab_replay\"}  (journal reconstructs the scene)
- Public asset marketplace (beyond v3.0), provenance as product: market_list snapshots a node's subtree as GLB bytes, SHA-256 hashes them, and records a listing with seller, title, tags, licence, price, the Family C provenance manifest (per-mesh geometry hashes + recipe hash) and the Family F gate verdict measured at listing time. market_search/market_listing discover listings and inspect provenance; market_acquire verifies payload and manifest hashes against the listing before granting a licence and appending to the ledger (optionally writing the delivered GLB to a path); market_verify checks delivered bytes against a listing so tampering fails by name; market_delist withdraws a listing (seller only); market_ledger reports transactions and per-actor totals. Price is recorded data only: no payment rail is connected, no money moves, and every result says settlement is not settled. Skinned assets and snapshots over 64 MiB are refused by name; animation is not carried in the snapshot.
  - {\"op\":\"market_list\",\"seller\":\"alice\",\"title\":\"Red crate\",\"target\":\"Crate\",\"price\":25,\"licence\":\"royalty-free\",\"tags\":[\"prop\"]}  / {\"op\":\"market_search\",\"query\":\"crate\"}  / {\"op\":\"market_listing\",\"listing\":1}  (provenance manifest + gate record)  / {\"op\":\"market_acquire\",\"listing\":1,\"buyer\":\"bob\",\"path\":\"/tmp/crate.glb\"}  (hash-verified delivery)  / {\"op\":\"market_verify\",\"listing\":1,\"path\":\"/tmp/crate.glb\"}  / {\"op\":\"market_ledger\"}
- Manufacture-grade solid kernel (beyond v3.0): booleans are exact on any valid closed solid, convex or not — torus, L-bracket and NURBS-derived solids (loft/sweep/revolve at full density) union/intersect/difference with volumes exact on the tessellated operands; classification tests offset samples against the other solid's actual surface (BVH ray parity, exact winding-number fallback), and an invalid operand or invalid result is refused with the defect named. solid_create accepts torus; solid_from_mesh accepts any closed mesh. solid_manufacture_check answers "can this part be made" with measured evidence: watertight/manifold defects named, enclosed voids, separate bodies, self-intersections located, sampled minimum wall thickness (inward ray from every surface centroid, sample count reported), overhang area against a build direction (base area separate), and held tolerances (smallest edge/face, worst planarity), with a pass/fail verdict against caller thresholds. Fillets remain convex-only and refuse non-convex input by name.
  - {\"op\":\"solid_create\",\"primitive\":\"torus\",\"name\":\"Ring\",\"size\":[2,2,0.5],\"segments\":48}  / {\"op\":\"solid_boolean\",\"mode\":\"difference\",\"a\":\"Bracket\",\"b\":\"Drill\",\"name\":\"Part\"}  / {\"op\":\"solid_manufacture_check\",\"solid\":\"Part\",\"min_wall\":0.002,\"max_overhang_fraction\":0.1}  (verdict + defects + measured wall/overhang/tolerances)
- mem20 substrate integration, Family J (v3.0 P13 slice 10). Kilnz as a citizen of mem20: toolchest registration any agent can discover, a memory-backed asset catalogue, content-addressed lineage in the braid (kiln-local FNV-1a hashes, not submitted anywhere), skills learned from journal ops that actually ran, crew fan-out and task splitting for subagents, chains with mem20yetiz and other organs (external steps are recorded, never executed), honest external-output labelling, roadmap reporting from the live registry, confidence handoffs, failure propagation with the Family D error taxonomy, shared recipes, estate-wide dedup by content hash, a request queue with a schema and quotas enforced at fulfil time, asset lifecycle, reproducible release bundles, and a recorded final say on native-vs-delegated. No live mem20 server and no network in this engine: named actors share one engine, and a record that was never acted on says so.
  - {\"op\":\"mem_toolchest\",\"action\":\"register\"}  (register Kilnz: live op count, families, hardware)  / {\"op\":\"mem_catalog\",\"action\":\"add\",\"target\":\"Cube\"}  (catalogue a live mesh, measured hash and triangles)  / {\"op\":\"mem_braid\",\"action\":\"commit\",\"asset\":\"Cube\"}  (braid commit, FNV-1a hash chain)  / {\"op\":\"mem_skill_capture\",\"action\":\"capture\",\"name\":\"box-and-paint\"}  (learn a skill from the journal's successful ops)
  - {\"op\":\"mem_crew_fanout\",\"name\":\"crew-1\",\"members\":[\"a\",\"b\"],\"briefs\":[\"a red cube\",\"a blue sphere\"]}  (fan out briefs across a crew; each builds for real)  / {\"op\":\"mem_task_split\",\"brief\":\"a red cube next to a blue sphere\",\"agents\":[\"a\",\"b\"]}  (split an intent plan into tasks with dependencies)  / {\"op\":\"mem_cross_tool\",\"steps\":[{\"tool\":\"kilnz\",\"op\":{\"op\":\"create\",\"primitive\":\"cube\"}},{\"tool\":\"mem20yetiz\",\"op\":\"render\"}]}  (chain Kilnz with other organs; external steps are not executed)  / {\"op\":\"mem_fallback_label\",\"action\":\"add\",\"output\":\"hero.png\",\"tool\":\"blender\"}  (label external output honestly)
  - {\"op\":\"mem_roadmap_report\"}  (P13 progress from the live registry)  / {\"op\":\"mem_confidence_handoff\",\"action\":\"send\",\"from\":\"a\",\"to\":\"b\",\"confidence\":0.9,\"uncertainty\":0.1,\"payload\":\"hero\"}  (pass confidence between agents)  / {\"op\":\"mem_capability_advertise\"}  (advertise capabilities: live ops, families, hardware)  / {\"op\":\"mem_failure_log\",\"action\":\"log\",\"message\":\"no mesh named 'Cube'\"}  (log a failure, classified by the error taxonomy)
  - {\"op\":\"mem_recipe_share\",\"action\":\"share\",\"brief\":\"a red cube\",\"ops\":[{\"op\":\"create\",\"primitive\":\"cube\"}]}  (share a prompt-to-op recipe)  / {\"op\":\"mem_dedup\",\"action\":\"report\"}  (estate-wide dedup by content hash)  / {\"op\":\"mem_request_queue\",\"action\":\"submit\",\"agent\":\"dreamer\",\"brief\":\"a red cube\"}  (request an asset; fulfil builds it, quota-checked)  / {\"op\":\"mem_request_protocol\",\"request\":{\"agent\":\"dreamer\",\"brief\":\"a red cube\"}}  (validate a request against the schema)
  - {\"op\":\"mem_quota\",\"action\":\"set\",\"agent\":\"dreamer\",\"max_assets\":5,\"max_triangles\":10000}  (per-agent quotas)  / {\"op\":\"mem_lifecycle\",\"action\":\"transition\",\"asset\":\"Cube\",\"to\":\"review\"}  (draft, review, publish, archived)  / {\"op\":\"mem_release_bundle\",\"action\":\"create\",\"assets\":[\"Cube\"]}  (reproducible bundle with provenance and manifest hash)  / {\"op\":\"mem_trump\",\"action\":\"decide\",\"task\":\"hero-model\",\"decision\":\"native\",\"reason\":\"needs kiln rigging\"}  (final say on native-vs-delegated, recorded)

- Neural generation, Family L backend (v4.5 slice 6). Real CPU diffusion inference: LCM_Dreamshaper_v7 (MIT) via ONNX Runtime, text-to-image/texture PNG with full provenance (model revision, weight SHA-256s, seed, steps, guidance, measured latency) recorded in genpipe state. Weights are fetched separately (tools/fetch_neural.py, 4.1 GB cache, hash-verified before every generation); without backend or weights the op refuses by name — there is no procedural fallback and no safety checker. Defaults 256x256, 4 LCM steps, guidance 8.0; same seed reproduces byte-identical output.
  - {\"op\":\"gen_neural_status\"}  (backend built? weights present? model/licence/cache)  / {\"op\":\"gen_neural_generate\",\"prompt\":\"seamless rusty metal texture\",\"out\":\"tex.png\",\"seed\":42}  (real generation; DSL: gen_neural_generate tex.png 42 seamless rusty metal texture)
- Beauty (v4.5 slice 8): the critique loop. beauty_critique measures the scene against a brief (reference turnaround PNGs per view, measured observation ratios, palette) and returns named defects with suggested ops plus a documented beauty_score; beauty_form reports cross-section profiles, axis ratios, asymmetry, detail density and sharp-edge fraction; beauty_wear bakes geometry-driven wear (edge wear, cavity grime, scratches) into base/roughness/normal/occlusion maps; beauty_finish_texture finishes any texture (or a neural generation) with seamless tiling, palette harmonisation and denoise; beauty_present renders a turntable/contact sheet under a fixed studio rig; beauty_compare gives the side-by-side verdict. Records land in provenance and ship with the asset. No vision model: every metric is a named formula over measured numbers.
  - {\"op\":\"beauty_critique\",\"brief\":{\"observations\":{\"y/x\":0.5},\"palette\":[[0.8,0.2,0.1]]}}  / {\"op\":\"beauty_form\"}  / {\"op\":\"beauty_wear\",\"target\":\"Crate\",\"seed\":7}  / {\"op\":\"beauty_finish_texture\",\"texture\":\"T_Raw\",\"seamless\":true}  / {\"op\":\"beauty_present\",\"path\":\"sheet.png\",\"mode\":\"turntable\"}  / {\"op\":\"beauty_compare\",\"a_record\":0,\"b_record\":1}
- Reference library (v5 slice 2): reference sets (seven-view turnaround, texture reference, observations) indexed by subject/view/stage with provenance (source, licence, measurer, date), persisted in scene JSON, queried in small bounded answers so evidence stays out of active context. Views referenced by path + SHA-256 + measured dimensions; ref_verify names missing/changed files. Measurements structured (ratio/angle/length/colour); ref_brief assembles the beauty_critique/lens brief shape. OCR ingestion extracts dimension labels from blueprint/spec images via tesseract (CPU); no backend = named refusal + ref_measure_add manual path, never faked.
  - {\"op\":\"ref_subject_add\",\"name\":\"axolotl\",\"kind\":\"creature\"}  / {\"op\":\"ref_view_add\",\"subject\":\"axolotl\",\"view\":\"front\",\"stage\":1,\"path\":\"refs/front.png\",\"source\":\"turnaround set\",\"licence\":\"CC0\"}  / {\"op\":\"ref_measure_add\",\"subject\":\"axolotl\",\"name\":\"y/x\",\"kind\":\"ratio\",\"value\":0.62}  / {\"op\":\"ref_palette_set\",\"subject\":\"axolotl\",\"colours\":[[0.9,0.7,0.7]]}  / {\"op\":\"ref_query\",\"subject\":\"axolotl\",\"what\":\"view\",\"view\":\"front\"}  / {\"op\":\"ref_list\"}  / {\"op\":\"ref_brief\",\"subject\":\"axolotl\"}  / {\"op\":\"ref_verify\"}  / {\"op\":\"ref_remove\",\"subject\":\"axolotl\"}  / {\"op\":\"ref_ocr_status\"}  / {\"op\":\"ref_ocr_ingest\",\"subject\":\"crate\",\"path\":\"blueprint.png\"}
- Lens viewport (v5 slice 1): live camera (view_orbit/view_pan/view_zoom/view_spin/view_preset/view_save/view_recall/view_focus/view_turntable/view_state) persists across sculpt ops; ten lenses (lens_contour/lens_depth/lens_linework/lens_normal/lens_uv/lens_material/lens_section/lens_ghost/lens_curvature/lens_thickness) each return image + exact measurements from render buffers (picture as code); pixel_measure/pixel_pick trace any pixel to the node/face/material that placed it. beauty_critique defects name their lens.
- Refinement (v5 slice 4): refine_seam_report/refine_seam_blend make multi-piece sculpts read as one form (nothing living has seams); refine_contour_smooth evens contour flow preserving silhouette; refine_proportions nudges toward observation ratios; refine_symmetry measures/corrects mirror deviation with protected parts; refine_fair reduces curvature variance preserving volume; refine_silhouette pushes/pulls toward a reference silhouette; refine_pass runs the bounded measured loop. Every op reports before/after measurements.
- UV flow (v5 slice 5): uv_flow_report/uv_flow_seams measure UV offset and direction breaks across part seams; pattern_flow_check measures stripe phase continuity; uv_density_report/uv_direction_report/uv_texel_footprint measure texel density and texture direction per part; uv_seam_visibility scores seam contrast under the real texture; texture_probe/texture_surface_report sample what the render will show without rendering; uv_atlas_report/uv_worst_triangles/uv_mirror_check/uv_island_report/uv_seam_gate complete the measurement set. Repairs: uv_unify_field/uv_sphere_field/uv_wrap_axis write continuous fields (stripes wrap a leg, not run vertical); uv_stitch_field/uv_continuity_solve/uv_phase_align close seam breaks preserving layout; uv_direction_align rotates UVs to an axis; uv_density_equalize/uv_density_set fix texel density; uv_relax_field relaxes across seams; uv_seam_hide searches offsets minimising seam contrast; uv_atlas_pack packs parts; pattern_texture_create makes stripe/dot/grid textures; uv_repair_pass runs the bounded measured loop. Every op reports before/after numbers.
- Material transmission (v5 slice 6): transmission_set/transmission_preset (glass/water/ice/diamond/resin/amber/wing_membrane/frosted_glass)/membrane_make/glass_make author real transmission (KHR transmission/volume/ior/specular, exported to glTF); transmission_probe/translucency_score/see_through_check measure what light actually passes through a part and whether the background is visible through it; thickness_measure/thickness_bake measure geometric thickness; attenuation_report/attenuation_curve/attenuation_fit handle volume colour; fresnel_report/refraction_report/ior_sweep give the interface physics; membrane_report/light_through_report/transmission_render_check/transmission_compare/transmission_report complete measurement; transmission_audit/transmission_gate/transmission_repair/transmission_tune/transmission_pass fix setups and tune to a measured goal score. Opacity is not transmission: never fake glass with alpha. Multi-interface optics (v8 slice 3): optics_trace_report traces one declared ray through every transmissive interface in the scene (medium stack for nested/overlapping bodies, Snell + exact Fresnel + Beer-Lambert per segment, TIR reflects and continues, opaque stop/escape named, deviation + lateral shift measured); optics_deviation_report sweeps incidence angles at a target with analytic parallel-slab comparison where it applies; optics_focus_report sends a parallel grid bundle through a target and fits the exit rays' least-squares focal point with concentration ratio. Geometric optics only: no dispersion, unpolarized Fresnel, faceted triangles, open sheet = single thin interface.
- Intent & planning (v5 slice 8): intent_declare/intent_preset_apply (creature/vehicle/prop) store versioned declared intent (parts, proportions, materials, style, quality) in scene JSON; plan_build derives an ordered op plan with expected measurement per step and named gaps, plan_next/plan_coverage track it; intent_check/intent_diff/intent_gate/intent_score grade the model per constraint with measured/target/deviation; proportion_target_set/proportion_report/proportion_correct declare and fix ratios; style_fingerprint/style_compare/style_capture/style_match measure and match a named style vector for cast consistency; intent_repair_pass fixes missing parts/materials/proportions with score before/after. Declare what it should be, then prove it.
- Provenance & merge (v5 slice 9): provenance_query/provenance_timeline/part_history/actor_report/provenance_why/provenance_chain answer who/when/why from the journal in bounded pages; provenance_annotate records actor+reason; snapshot_create/branch_scene store named scene states, branch_checkout/snapshot_restore load them; scene_diff/snapshot_compare/history_diff report semantic per-field changes with measured deltas; merge_preview/merge_scenes three-way merge two agents' edits from a common base with named measured conflicts, merge_resolve/merge_abort finish or drop a held merge, merge_history lists completed merges; replay_verify proves the journal rebuilds the live scene hash-for-hash; audit_model/audit_record give the one-call provenance+intent+quality+replay report. Never merge blind: preview first, resolve conflicts by name.
- Verification round 2 + deformation (v5 slice 10): verify_rig_deep/verify_anim_deep/verify_material_deep/verify_physics_deep measure per-bone influence, curve continuity/overshoot, material energy conservation, mesh mass/inertia; skin_weight_audit/weight_gradient_report name bad sums, orphans and sharp weight edges, skin_weight_repair/smooth/prune/transfer and weight_mirror fix them with before/after numbers; deform_quality_report/deform_volume_report/deform_stretch_map measure posed-vs-rest volume, area and edge stretch; deform_twist_report exposes candy-wrapper collapse per cross-section, pose_stress_test finds the worst joint under extreme rotations, deform_correct builds a corrective shape key with gain searched against measured volume; deform_gate/deform_audit/deform_repair_pass gate and repair the whole deformation state.
- Manufacture / CAM (v5 slice 11): printer profiles (fdm_0.4/fdm_0.6/fdm_0.25/resin, unit_mm converts scene units) drive printability_report/printability_gate (manifold, wall distribution, overhang, voids, min feature, bed fit per part, defects named), overhang_report/wall_thickness_report/void_report/min_feature_report/bed_fit_report measure each failure mode; print_orient_search scores the 24 axis rotations by a stated formula, print_orient_apply/print_lay_flat place the part on the bed; support_plan/support_generate/support_remove plan and build real support columns with removal risk; slice_layer_report/slice_preview measure layer cross-sections as data, bridge_report names unsupported spans; tolerance_fit measures mating-part clearance with interpenetration depth, tolerance_repair scales the adjustable part and re-measures; material_estimate/print_time_estimate/print_compare state their model; wall_thicken/print_split/print_scale_to_fit/part_nest/void_drain_hole/cam_repair_pass repair with before/after numbers. A model that cannot be printed is not finished.
- Interop verification + scene/lighting (v5 slice 12): interop_roundtrip exports the live scene (glb/fbx/obj), re-imports through the real importer and diffs semantically — every loss named per field, unnamed loss is the failure bar; interop_loss_report compares all three formats and recommends one; engine_profile_list/engine_profile_check grade against godot/blender/unreal constraints before export, interop_prepare fixes duplicate names and out-of-range material values, interop_bake_detail bakes detail fields to textures so they survive; scene_composition_report/focal_hierarchy_report/sight_line_report/scale_consistency_report measure balance, focal weight, occlusion and scale outliers from camera projection; lighting_coverage_report/lighting_contrast_report/lighting_shadow_report/lighting_score sample surface irradiance with the model stated, lighting_three_point/lighting_design_pass/lighting_balance build and tune rigs with before/after score; camera_framing_check/shot_list_check grade thirds/headroom/subject size per shot with violations named, framing_suggest/camera_frame_subject/shot_list_apply place cameras by solved distance; composition_arrange/focal_emphasize repair balance and hierarchy; scene_audit/scene_gate/scene_repair_pass compose the whole check. Prove it survives the other engine before you ship it.
- Audio-reactive & performance (v6 slice 3): audio_track_declare stores declared phoneme/beat/envelope/dialogue tracks as scene data (the engine never transcribes speech); audio_wav_analyze parses a real WAV (PCM/float) into a measured RMS envelope + onset beat track, other formats refuse by name. viseme_preset_apply creates 14 viseme shape keys, lip_sync_bake keys morph weights from phoneme timing with coarticulation, lip_sync_report/lip_sync_offset_report measure aperture MAE/correlation and frame offset against the phoneme track, lip_sync_repair shifts the mouth into sync. beat_alignment_report names off-beat accent keys, beat_snap_repair snaps them, beat_accent_add keys accents on the beat. expression_preset_apply (joy/sad/anger/fear/surprise/disgust/neutral, paired _L/_R), expression_asymmetry_report/expression_readability_report/expression_combination_report grade symmetry, declared-prototype readability and conflicting blends; symmetry/blend repairs fix with before/after. performance_timing_report/dialogue_overlap_report/reaction_timing_report measure cue gaps, overlaps, holds and reaction latency; envelope_drive_bake/envelope_correlation_report drive and grade amplitude-mapped motion; performance_audit/performance_gate/performance_repair_pass compose the judgement. Performance judged against the sound.
- Quality capstone (v6 slice 9): golden_declare pins the measured whole-model metrics (counts, topology defects, UV/material fractions, duplicates, orphans, bbox) as a baseline with per-metric tolerances; golden_declare_from_metrics pins a declared baseline from another release (unknown metrics refuse by name). golden_compare_report/golden_drift_report name every drifted metric with delta, allowed band and severity; quality_waiver_grant suppresses one named metric until tick expiry with a required reason, never deleting evidence. quality_score_report states its weighted formula (topology/completeness/hygiene/presence), quality_family_rollup_report/quality_coverage_report judge across every declared family, quality_run_record appends a scored run, quality_trend_report/quality_regression_report measure direction against prior runs and the pin, quality_budget_set/report hold metric limits, golden_staleness_report ages the baseline, quality_outlier/consistency/evidence reports name the odd meshes, duplicate names and missing proof. release_readiness_report and release_candidate_declare issue ready/blocked verdicts with named blockers; capstone_audit/capstone_gate compose the judgement and quality_name_repair/quality_orphan_prune/quality_material_repair/capstone_repair_pass fix hygiene with before/after numbers. Prove the model did not silently get worse.
- Delivery & accessibility (v6 slice 10, the last mile): delivery_profile_declare sets a platform budget (mobile/web/desktop/ar_vr/print presets, stated byte model over measured counts); delivery_budget_report/delivery_platform_fit_report judge fit, delivery_manifest_pin/delivery_manifest_report pin and check the FNV checksum, license_declare/attribution_add record SPDX obligations from a stated subset, naming_repair sanitizes filesystem-unsafe names, scale_plausibility_report/scale_normalize check measured height against a declared real-world reference and unit. Accessibility: alt_text_generate_all assembles alt text from measured node facts only, color_vision_report names material pairs confusable under a stated deuteranopia simulation, material_contrast_report is the WCAG luminance ratio vs the declared background, motion_safety_report counts clip direction reversals/sec as a flash proxy; repairs carry before/after numbers and delivery_gate/accessibility_gate compose the verdict. Prove the asset can ship and be used by someone who cannot see the render.
- Agent collaboration round 2 (v6 slice 8): crew_task_declare/decompose build a task graph with scope objects, dependencies, priority and effort; crew_task_claim takes work under an expiring lease (logical tick, scope conflicts and unmet dependencies refuse by name), crew_task_progress/complete (evidence required — done without evidence refuses), crew_task_block/release, crew_lease_extend, crew_reassign. crew_review_submit records approve/request_changes/reject verdicts between agents (self-review refuses by name; request_changes reopens a done task), crew_handoff_offer/accept pass work as a package with artifacts, crew_consensus_vote measures weighted agreement (latest vote per voter, consensus at two-thirds). crew_plan/dependency (cycles named, critical path by effort)/claim_conflict/lease/workload/review/consensus/handoff/ownership/blocked/schedule (topological, ready set)/coverage (mesh nodes vs scoped)/stale/quality reports judge the crew; crew_audit/crew_gate compose the judgement and crew_repair_pass releases expired leases, unblocks satisfied tasks and resolves scope conflicts with before/after numbers. Declared state judged by stated rules — no process scheduling or messaging is claimed. A fleet that can prove it agrees.
- Water & fluids surface (v6 slice 7): water_body_declare binds a declared kind (pond/lake/river/ocean/pool/waterfall/marsh, stated wave/flow/foam/clarity/tide model) with extent, level and target waterline; water_surface_generate builds a real surface grid mesh plus foam patch nodes, displaced from a shallow-water heightfield simulation (v7 slice 3: water_sim_step integrates height+velocity with CFL dt and reflecting banks, splash_emit/ripple_emit inject zero-net-volume disturbances that propagate and decay, foam follows measured steepness; heightfield only, no overturning waves). waterline_report grades level against target, wave_spectrum_report measures steepness against the breaking threshold, foam_coverage_report compares patch coverage with kind+steepness expectation, flow_field_report measures divergence numerically from the analytic field, current_report/transit and discharge proxy, splash_report grades ballistic droplet arcs for plausibility, buoyancy_report is Archimedes on declared density, waterline_contact_report measures submerged fraction, shoreline/clarity (Beer-Lambert)/tide/volume/ripple reports state their models. wave_preset_apply/flow_field_set/foam_apply/splash_emit/ripple_emit/tide_set change state; waterline/foam/flow repairs, water_calm (also damps the sim) and water_repair_pass fix with before/after numbers; water_audit/water_gate compose the judgement. Water judged with numbers.
- Architecture & hard-surface (v6 slice 6): building_declare binds a declared style (cottage/townhouse/warehouse/workshop/office_block/barn, stated proportion/window-ratio/program model) with use, footprint, floors, roof and intent targets; building_generate builds real slab/wall/roof/room/opening box nodes from the intent (openings are inset frames, not boolean-cut holes). building_intent_report grades area/rooms/window-ratio/height against intent, building_proportion_report measures width/depth and height/width against the style, floor_plan_report names overlapping and out-of-bounds rooms, room_program_report names missing purposes, circulation_report walks the room-touch graph from exterior doors, egress_report measures room-to-door distance, opening_report, daylight_report/sky_visibility_report/direct_sun_report measure raycast sky-visibility and sun occlusion against real geometry (sun position a stated astronomical model; v7 slice 1), sun_path_report states that model, ventilation_proxy_report states its proxy model, structural_grid_report measures bay spans, facade_rhythm_report scores window spacing variance, interior_exterior_report names orphan openings, modular_kit_report measures kit snap error, clearance_report checks ceiling and room dimensions. proportion/circulation/opening/facade-rhythm repairs and modular_kit_apply fix with before/after numbers; building_audit/building_gate/building_repair_pass compose the judgement. Buildings judged against intent.
- Vegetation & organic growth (v6 slice 5): vegetation_declare binds a declared species (oak/pine/birch/willow/palm/cactus/shrub/vine, stated branch-angle/phyllotaxis/water-need/height-curve/biome model) with biome, season, moisture, health and age; vegetation_grow grows real branch/root cylinder nodes and leaf-cluster spheres by a seeded recursion (not a botanical simulation, leaf counts are analytic estimates). branch_angle_report/phyllotaxis_report grade naturalism against the species, canopy_report/root_structure_report judge crown and root:shoot balance, seasonal_state_report/season_set follow the declared leaf-fraction table, plant_health_report measures wilt from moisture vs water need, biome_fit_report names a cactus in a wetland, spacing/light-competition reports judge neighbours, pruning_need/branch_crossing name candidates. vegetation_prune/branch_angle_repair/phyllotaxis_repair/canopy_thin/root_extend/transplant/tend repair with before/after numbers, vegetation_grove_plant plants spaced groves and refuses biome-impossible ones, vegetation_audit/vegetation_gate/vegetation_repair_pass compose the judgement. Vegetation feedback (v8 slice 2): vegetation_light_report raycasts measured visible-sky fraction per alive terminal (own plant excluded, other plants and scene geometry block, main blocker named) plus measured crowding distance; vegetation_growth_step/vegetation_grove_growth_step elongate terminals by species height-curve base * light_factor (measured sky vs declared shade_tolerance) * space_factor (measured crowding), bend toward open sky (phototropism), suppress shaded/crowded terminals by name with leaf loss, grove steps measure all plants before moving any. Plants judged with numbers.
- Destruction & dynamics quality (v6 slice 4): destruction_body_declare binds a declared material class (glass/ceramic/ice/stone/concrete/wood/metal, stated toughness/density/cell-spread model) to a target node; fracture_generate cuts real power-diagram shard meshes from the target mesh (v7 slice 2; measured shard volumes sum to target volume, shard_report audits conservation), fracture_pattern_report/fracture_plausibility_report grade shard distribution against the material. damage_apply records impact/blast/heat/fatigue/crush events, drops integrity by energy over capacity, cracks nearest cells and detaches them when critical; debris_spawn turns detached cells' shard nodes into debris (labelled cube fallback for copied bodies), debris_budget_report audits volume conservation, debris_settle lands pieces ballistically then resolves PCA-OBB contact (v7 slice 4: support placement stacks piles, SAT MTV projection removes interpenetration; debris_contact_report/debris_contact_resolve measure and repair penetration, pile height, support; positional only, no rotation/friction), debris_coverage_report/debris_velocity_report/dynamics_stability_report judge spread, speed, contact and rest. support_link_add builds the load graph; structural_integrity_report/support_load_report name unsupported bodies and carried load, collapse_sequence_set orders supporters first, collapse_sequence_report names violations, collapse_prediction_report ranks by integrity minus load stress, collapse_step collapses the next body with debris. fracture_repair/destruction_reset/destruction_repair_pass restore with before/after numbers; destruction_audit/destruction_gate compose the judgement. Breakage judged with numbers.
- Environment & world building (v6 slice 2): terrain_generate builds a real heightfield mesh from declared seed/feature/amplitude/roughness (hills/ridge/valley/crater/plateau/dunes); terrain_measure/terrain_slope_report/terrain_elevation_report measure relief, slope distribution and walkable fraction, terrain_erosion_report names thermal-erosion susceptibility past talus, terrain_water_report runs D8 flow accumulation (sinks named); terrain_erode/terrain_smooth/terrain_flatten_area/terrain_raise_area reshape with before/after numbers. scatter_apply places real species instances (pine/oak/palm/bush/grass/rock/cactus/dead_tree) under declared rules — max slope, height band, moisture proxy band, min spacing, clustering — and never forces a violation to reach count; scatter_conformance_report/scatter_density_report/scatter_spacing_report grade the live geometry against the rules with violators named, scatter_repair moves or removes them, scatter_thin removes the most crowded first. biome_consistency_report grades species, palette distance and density against a declared biome (alpine/desert/forest/coast/tundra/swamp), biome_palette_report shows the declaration, biome_repair removes wrong species and recolours off-palette materials. path_lay runs A* over the terrain under a grade limit and builds a real ribbon, path_grade_report measures grade on the built geometry, path_grade_repair grade-limits the centreline and reports cut/fill deviation, path_connectivity_report unions path endpoints and landmarks. landmark_place/landmark_remove, world_composition_report/world_sightline_report/world_scale_report measure focal hierarchy, balance, occlusion and scale variance; world_preset_apply builds terrain+scatter+landmark+path from a biome preset, world_audit/world_gate/world_repair_pass compose the whole judgement. A world judged by rules, not vibes.
- Animation depth (v6 slice 1): motion_quality_report scores a clip from sampled world motion (spacing evenness, loop seam, jerk, arc — findings named); motion_arc_report/motion_spacing_report/motion_velocity_report/motion_acceleration_report/motion_energy_report measure path shape, step spacing (even_spacing_robotic = metronome timing), speed and jerk; motion_anticipation_report/motion_followthrough_report measure counter-move and overshoot ratios, motion_anticipation_add/motion_followthrough_add author them; foot_slide_report/foot_contact_report name contact intervals and world-space slide, foot_slide_repair pins contact x/z and re-measures; loop_quality_report/loop_seam_report grade loop closure in position and velocity, loop_repair blends the delta out over the last frames; timing_chart_report/timing_retime/motion_hold_report/motion_hold_add judge and edit timing; retarget_fidelity_report scores a retarget against its source, motion_retarget_apply renames/scales tracks into a new clip with fidelity measured; motion_symmetry_report finds L/R phase lag; motion_smooth_repair/motion_arc_repair/motion_spacing_repair/motion_ease_apply/motion_key_reduce/motion_bake_sampled/motion_mirror_clip/motion_compare/motion_audit/motion_gate/motion_repair_pass complete the family. Motion quality measured, not vibes.
- Rigging domain (v7 slice 5, audit-domain): constraint_offset_report measures target-vs-source calibration error on driven channels; constraint_stack_report/repair name and remove dangling/duplicate constraints (conflicts named, not removed); pose_delta_report measures pose vs rest, pose_commit_rest bakes pose into rest with world-drift proof and inv-bind recompute; ik_reach_report/ik_chain_audit measure two-bone reachability, bend and near-straight singularity; bone_path_report/compare measure sampled world paths; breakdown_pose_synthesize keys an interpolated breakdown pose between bracketing keys; bone_coverage_report organizes bones by measured use; constraint_transfer/pose_snapshot_compare/pose_transfer move constraints and poses with measured deltas; bone_stretch_report measures live/rest segment ratios; rig_domain_audit/repair_pass compose the judgement. Rigging round 2 (v8 slice 5): constraint_residual_report runs the real evaluator on a copy and measures driven-channel error before/after; constraint_influence_report measures each constraint alone (inert named); constraint_dependency_audit names feedback/mutual/cycle dependencies; constraint_bake_pass bakes onto pose then removes with drift proof; rest_bind_audit/repair measure and fix inverse-bind staleness vs rest; ik_solve_verify runs the real IK solver on a copy (tip error, segment preservation); bone_axis_report/bone_hierarchy_report measure roll alignment and tree shape; pose_symmetry_report/repair measure and mirror .L/.R pose asymmetry; bone_motion_census and pose_range_report sample every bone over a clip; control_rig_audit names orphan/offset CTRL_ controls; bone_stretch_repair clears over-limit stretch; rig_round2_audit composes. The domain, not Blender's tools. Physics/cache domain (v7 slice 6): sim_cache_bake captures hash-chained solver state (water steps; debris/cloth pre/post one-shot); sim_cache_integrity_report/staleness_report/replay_verify measure corruption, source drift and live replay drift; sim_cache_frame_report/compare diff frames; sim_cache_repair truncates corruption or re-bakes staleness; sim_budget_report/prune govern cache memory; mass_property_report measures volume/centroid from the real mesh times declared density; momentum_energy_report and solver_state_audit/physics_domain_audit/repair_pass judge the solvers. Cache CRUD is not offered; trust is measured. Mesh domain (v7 slice 7): mesh_attribute_declare creates named measured layers (curvature/valence/height/face_area/values) on vertex/face/corner domains; mesh_attribute_convert_domain converts with measured roundtrip loss; mesh_attribute_report/repair measure and fix staleness and non-finite values; mesh_topology_census reports Euler characteristic, components, boundary/nonmanifold/winding and genus only when honestly computable; mesh_valence/face_quality/edge_length/island/symmetry/dihedral/normal_deviation reports measure structure; mesh_quad_pairing_report + mesh_quad_reconstruct merge only convex pairs above a quality gate; mesh_sharp_edge_split duplicates vertices only across measured sharp edges; mesh_domain_audit/repair_pass compose the judgement. Primitives and modal edit verbs are not offered; structure is measured. Curves domain (v7 slice 8): curve_curvature/continuity/self_intersection/parameterization reports measure cusps, knot tangent jumps, crossings and step uniformity on dense samples; curve_tube_audit checks tube radius against measured radius of curvature; curve_resample/curve_fair/curve_endpoint_join produce or repair curves with measured deviation/gap and refuse bad joins; text_layout_report/text_fit_report probe real font layout without adding a node; metaball_topology/blend reports measure components and saddle bridging, metaball_threshold_solve bisects threshold to a declared volume; cloud_mass_report integrates extinction; curve_domain_audit/repair_pass compose the judgement. Drawing gestures and selection verbs are not offered; shape is measured. Curves round 2 (v8 slice 7): curve_torsion_report (discrete torsion/planarity), curve_proximity_report (two-curve min/Hausdorff distance), curve_frame_report (parallel-transport holonomy, declared-twist closure mismatch, Frenet flips), text_wrap_report (greedy wrap measured per line), text_depth_solve (depth for a declared volume, verified by rebuild), metaball_surface_report (gradient-corrected area/sphericity), metaball_carve_report (negative-ball carved volume/components), cloud_transmittance_report (ray optical depth, exp(-tau)), curve_split_solve/curve_simplify_solve/curve_close_solve (declared-parameter edits, deviation measured, bad closes refused), metaball_centroid_solve, curve_round2_audit/repair_pass. Loft repair + tube-sweep (v8 slice 4, #579/#580): nurbs_circle centres are honoured on every axis (measured_center/center_error reported) and loft reports profile_centers/max_off_axis_offset/max_twist_deg/max_profile_deviation measured; loft_audit_report measures deviation through declared (offset) profiles, correspondence twist, orientation and tessellation self-intersection with defects named; loft_repair_pass repairs twisted/reversed correspondence by geometry-preserving cyclic shift/reversal (measured before/after) and builds surface+solid; tube_sweep_solve sweeps a capped constant/tapered tube along a curve at arc-length stations with parallel-transport frames, measured radius/frame twist and volume/area vs analytic, refusing radius >= min radius of curvature unless allowed. Objects domain (v7 slice 9): transform_health_report/hierarchy_report measure zero/negative/non-uniform scale, world shear, mirroring, parent cycles (parent accepts them; world composition here is cycle-safe), dangling refs and duplicate names; world_bounds_report/object_overlap_report/placement_audit measure real-vertex world AABBs, overlap/IoU/gap and floating/sunk/out-of-bounds placement against declared ground/bounds; origin_offset_report/instance_sharing_report/transform_distance_report/subtree_mass_report/naming_audit measure pivot offset, shared-mesh hazards and exact-duplicate geometry, inter-object distance/rotation, volume mass/centroid/area and name hygiene; reparent_preserve_world keeps the world matrix (shear refused by residual), transform_mirror_normalize bakes negative scale into geometry with world-invariance proof, object_ground_snap/object_align_bounds/object_distribute place by measured bounds, mesh_unshare ends sharing, object_domain_audit/repair_pass compose the judgement. Collection toggles and modal transform gestures are not offered; placement is measured. Objects round 2 (v8 slice 6): object_type_census_report, transform_inheritance_report (inherited mirror/shear source named), object_dependency_report (dangling/orphan refs), pivot_orientation_report (PCA axis vs pivot), object_proximity_report, object_alignment_audit, export_manifest_report, light_probe_coverage_report (stated falloff), instance_realize_solve, object_scale_bake_solve, transform_reset_solve (dry-run), object_grid_snap_solve, object_copy_transform_solve, object_round2_audit/repair_pass. Node-graph domain (v7 slice 10): graph_topology_report/shader_topology_report measure reachability from the output, dead nodes, depth, fan-out and cycles as named paths; graph_socket_audit/shader_socket_audit predict evaluation failures (dangling links, type mismatches, unset mesh inputs, unknown types); graph_parameter_audit/graph_group_dependency_report audit exposed-parameter bindings and the group instantiation tree with recursion named; graph_cost_report measures per-node evaluated geometry and work amplification, graph_param_sweep evaluates a graph across declared parameter values and measures output movement (scene untouched); shader_value_range_report names out-of-range material values before apply; graph_dead_node_prune/shader_dead_node_prune/graph_link_repair/shader_link_repair/graph_domain_audit/graph_domain_repair_pass repair with before/after counts. Editor gestures, zone placement and clipboard verbs are not offered; graphs are audited. Node graphs round 2 (v8 slice 8): graph_output_sensitivity_report perturbs exposed numeric params +/-delta and measures output volume/bounds/centroid movement (inert named); graph_equivalence_report/graph_determinism_report evaluate copies and measure geometry deviation (sampled Hausdorff, counts, volume) and run-to-run identity (geometry hash); graph_scene_reference_audit names scene_mesh/group/shader-texture references to missing targets with reachability; graph_instance_census_report censuses group usage/depth/recursion across every graph; shader_equivalence_report/shader_sensitivity_report diff evaluated materials and perturb declared literal inputs (inert named, failed sides named). Zone placement stays struck; repeated evaluation is measured, not modal state. Animation-depth domain (v7 slice 11): clip_census_report/track_key_audit/clip_timing_report measure stored clip structure, key defects and timing coverage; clip_extrapolation_report proves clamped-hold behaviour by sampling outside the key range; driver_graph_audit/nla_stack_audit/clip_coverage_report judge drivers (cycles, clamp saturation), strips (fades, overlaps, missing clips) and channel coverage; clip_key_clean repairs structure (sort/dedupe/merge duplicate tracks), clip_track_transfer/clip_merge move tracks with conflicts named, clip_envelope_key keys a declared numeric envelope (no audio decoded), nla_strip_repair/driver_repair/anim_domain_audit/anim_domain_repair_pass compose the judgement. Clipboard, selection and editor verbs are not offered; animation data is audited. Animation round 2 (v8 slice 8): clip_bake_deviation_report measures uniform-step linear reconstruction error per track, clip_adaptive_bake_solve bakes a new clip to a declared tolerance with measured deviation vs uniform; clip_reference_audit/clip_reference_replace_solve judge and swap clip users (NLA strips, active clip) with counts; track_overshoot_report names bezier/ease segments whose sampled range exceeds the key range; nla_blend_sample_report samples per-frame strip influences and blended channel values; driver_sensitivity_report measures driver gain by central difference with clamp saturation and dead drivers named; clip_time_reverse_solve mirrors a clip (tangents swapped/negated, eases reversed, step holds inserted) with deviation measured. Sound-to-samples, channel-ungroup, f-modifier copy and actionclip-add verbs stay struck; bake/reference/expression territories are measured. Tracking/masking domain (v7 slice 12): track_record_list/track_quality_report/track_coverage_report/track_outlier_report judge stored track records (weak tracks, frames below declared minimum, outlier steps named); stabilization_report measures median common-mode translation and residual jitter; bundle_cloud_report measures declared reconstructed points; mask_coverage_report measures declared polygon masks (feather declared, not rendered); track_clean/track_gap_fill/track_smooth/track_average_synthesize repair records with before/after numbers; mask_declare/mask_transform refuse self-intersection and leaving the frame; tracking_domain_audit/repair_pass compose the judgement. Marker gestures, membership toggles and clipboard verbs are not offered; tracks are audited. Tracking/masking round 2 (v8 slice 10): track_velocity_report/track_gap_report/track_drift_report/track_pair_report measure speed/acceleration peaks, gap runs, constant-velocity fit residuals vs declared tol, and two-track distance/approach; mask_overlap_report measures pairwise IoU by declared grid sampling, mask_point_report signed edge distance; stabilization_solve applies cumulative common-mode correction into a new record (jitter before/after), mask_simplify_solve Douglas-Peucker simplifies with area deviation measured. Materials/textures/rendering domain (v7 slice 13): material_census_report/material_compare_report/texture_census_report judge the stored material and texture stores (users, duplicates by fingerprint/hash, unreferenced named); texture_sample_report/texture_histogram_report/texture_tileability_report measure decoded PNG texels at declared UVs, channel/luminance distribution and opposite-edge seam diff (JPEG named undecodable, never guessed); material_energy_report states its reflectance approximation; render_readiness_report checks structural readiness without rendering; material_transfer/material_variant_synthesize copy and vary materials with measured deltas (no clipboard); texture_resize_solve area-average downscales to a declared budget, texture_tile_repair crossfades edges with seam before/after, reference_plane_declare builds a UV plane at the texture real aspect; material_domain_audit/repair_pass clamp, clear dangling slots and dedupe exact duplicates with users remapped. Clipboard, file-dialog and editor verbs are not offered; stores are audited. Materials/rendering round 2 (v8 slice 10): material_palette_report (nearest colour pairs, duplicates-by-colour), material_slot_report (per-slot usage, dangling named), texture_mipmap_report (box-filter mip chain, mean colour/energy drift), texture_contrast_report (percentiles, RMS/Michelson contrast, dynamic-range stops, entropy), render_cost_report (stated-model cost, drivers named); texture_blur_solve/texture_levels_solve write new named textures with contrast/seam/histogram before/after, material_blend_synthesize blends two materials at declared t with parameters measured. Sequencer/grease-pencil domains (v7 slice 14): seq_retiming_report/seq_retiming_solve measure and solve piecewise scene-strip retiming with a linear speed-ramp transition (renderer honours segments); seq_transition_report/solve judge alpha/gain profiles over overlaps; seq_mask_attach attaches a declared polygon mask to a strip (binary compositing, feather declared not rendered); seq_strip_transform_solve sets scale/offset sampled in compositing; seq_render_plan_report plans aspect/letterbox/audio-grid/dangling refs without rendering; seq_group_shift_solve declares meta groups and shifts them refusing new same-channel overlaps; seq_domain_audit/repair_pass compose the judgement. Declared stroke records (stroke_declare) are measured by stroke_census_report/stroke_geometry_report (length, spacing, curvature, self-intersection, cap/fill area), breakdowns synthesized by stroke_interpolate_synthesize (arc-length correspondence), simplified by stroke_simplify_solve (Douglas-Peucker, deviation measured), repaired by stroke_repair_pass. Clipboard, playhead, mode-toggle and drawing-gesture verbs are not offered; edits and strokes are audited. Final domains (v7 slice 15, closing the domain run): sculpt_mask_cavity_declare declares cavity/convex masks from measured signed mean curvature, sculpt_mask_extract/filter_solve extract and filter them, sculpt_filter_solve runs masked Taubin/Laplacian filtering with volume change measured, sculpt_pivot_solve solves centroid/bounds/mask/declared pivots, sculpt_accel_audit verifies a fresh BVH ray-by-ray against brute force; paint_layer_declare declares a 3-component vertex paint layer (no vertex colors in Kilnz, storage stated), paint_coverage_report audits it, paint_stencil_solve/paint_stroke_solve project declared stencils/strokes onto it; script_audit names unknown DSL verbs by line, script_normalize_solve normalizes whitespace with idempotence proved; capability_manifest_audit/repair check declared ops/permissions/semver against the live surface (no storefront, nothing installed); attribute_table_query queries attribute layers with declared filter/sort/limit; final_domain_audit composes layer health. Gesture, clipboard, editor-CRUD and storefront verbs are not offered; the domain run closes at +177 own-design ops of the honest ~188 candidates. Remainder domains (v8 slice 12): uv_projection_deviation_report measures corner UVs against a stated ideal planar/cylinder/sphere/cube projection, uv_region_fit_solve remaps the measured UV bbox into a declared region; sculpt_base_drift_report measures displacement/volume/area vs a declared base (no persistent base stored), sculpt_symmetry_report/solve measure and average mutual mirrored pairs; paint_palette_report/paint_quantize_solve/paint_layer_blend_solve measure palette entropy/nearest pair and solve quantization/blends with colour error; attribute_column_stats_report/attribute_outlier_report/attribute_clamp_solve are spreadsheet column census, Tukey/z-score outliers and declared-range clamp; script_dependency_report censuses DSL verbs without executing, capability_manifest_diff_report diffs declared manifests with permission escalation named, asset_tag_audit audits declared tags against live names, audio_frame_cache_report bins a declared track onto the frame grid, remainder_domain_audit censuses UV/layers/tracks/textures. Package/tag/unpack/persistent-base verbs stay struck; declared inputs are measured.
- Cloth & soft-body quality (v5 slice 15): cloth_preset_apply (cotton_garment/silk_drape/denim/soft_tissue/inflated_balloon/wing_membrane/ear_membrane) and cloth_body_create bind a declared cloth/soft/membrane body to a mesh with its rest shape snapshotted; cloth_quality_report/cloth_stretch_report/cloth_shear_report/cloth_wrinkle_report measure stretch/shear/wrinkle wavelength against rest; cloth_drape_run runs PBD on the real mesh over a named collider and reports iterations/residual, refusing by name on non-convergence (mesh unchanged, no fake settle), cloth_drape_report reads the record; soft_body_volume/soft_body_report score volume preservation (open meshes refuse, no fake volume), soft_squash/soft_inflate deform with before/after ratios; collision_clearance names interpenetrating vertices and max penetration, collision_repair pushes them clear; membrane_tension/membrane_flutter_report score wing/ear membranes and flutter risk vs wind; cloth_pin_set/cloth_relax/cloth_body_set/cloth_copy/cloth_repair_pass/cloth_body_list/cloth_body_inspect/cloth_compare/cloth_audit/cloth_gate complete the family. Deformation with physics honesty.
- Hair, fur & grooming (v5 slice 14): groom_preset_apply (short_coat/long_coat/mane/crest/feather_fringe/undercoat) and groom_field_create bind hair direction/length/density fields to parts; groom_coverage_report/groom_flow_report/groom_density_report/groom_bald_report/groom_direction_break_report measure coverage, contour alignment, density variance, bald spots and direction breaks by name; groom_state_apply sets matted/wet/wind as measured parameters (groom_state_report); fur_shell_bake/fur_fin_bake bake shell/fin geometry with alpha falloff, groom_silhouette_report/groom_shell_report measure softness gain vs the smooth control and shell bbox expansion; groom_flow_align/groom_density_equalize/groom_bald_repair/groom_length_set/groom_blend/groom_copy/groom_repair_pass repair with before/after numbers; groom_field_list/groom_field_inspect/groom_compare/groom_audit/groom_gate complete measurement. A coat is a measured field, not a texture guess. Strand-node instruments (v8 slice 11) census real strand nodes by name prefix (strand_census_report), audit identical-parameter duplicate materials and share one material across strands (strand_material_audit/strand_material_share_solve), judge alpha hair-card readiness under stated criteria and solve a shared alpha-mask double-sided card material without inventing a texture (hair_card_readiness_report/hair_card_material_solve), measure root spacing/density (strand_density_report) and batch-detach strands from emitter parents world-preserved with shear refused (strand_detach_solve). Hair cards (v9 slice 1): hair_card_generate_solve turns declared guide strands (JSON points root to tip, width/taper/facing) into flat tapered strips in ONE mesh node with u-across/v-root-to-tip UVs and the shared alpha-mask material (assign an alpha texture with set_texture; texture_create colors accept RGBA); hair_card_uv_report measures v-flow alignment and seam phase; hair_card_render_verify counts alpha coverage and transparent gaps in isolated software renders against the forced-opaque footprint. Cards are flat, no billboarding or per-strand shadow; blend sorting is scene order, mask discard is sorting-free. Strand density cost (v9 slice 2): strand_batch_solve merges strand nodes into ONE mesh node (world transforms baked, geometry equivalence measured: vertices/triangles/area/volume/bbox before vs after; per-strand colour kept as the strand_color vertex attribute layer — stored data, the shared material shades, Kilnz has no vertex colours; strand_index names the source ordinal; non-albedo material divergence refuses by name unless a shared material is named; remove_sources deletes the strand nodes, orphaned meshes/materials stay); strand_cost_report times node traversal vs geometry traversal separately and projects a labelled linear curve (batching kills the node term and draw-call proxy, not the geometry term) with materials vs budget; strand_lod_solve keeps a declared-distance fraction (keep = clamp((reference/distance)^2, min_keep, 1) unless keep_fraction declared) as one batch node, silhouette deviation named as measured bbox/footprint change plus dropped-root gap (geometric proxy, not a render). Per-strand edit after batching is a re-batch.
- Neural depth (v5 slice 13): neural_brief_create stores a structured brief (palette/pattern/detail_scale_px/contrast/saturation/tileable/subject/style); neural_prompt_compile/neural_seed_plan derive prompt and seeds deterministically; neural_texture_direct generates through the real CPU backend from the brief and measures conformance (palette/pattern/detail/tileability scored, failures named), neural_variation_set generates N seeds ranked by score, neural_variation_rank/compare/select judge any candidates; neural_conformance_report/neural_palette_report/neural_pattern_report/neural_detail_scale_report/neural_defect_report/neural_style_score measure any PNG; neural_style_transfer_measured (statistical labelled, or neural regeneration), neural_inpaint_repair (classical labelled; neural mode refuses — backend is text-to-image only), neural_texture_grade/neural_seam_repair/neural_repair_pass repair with before/after numbers; generation_provenance/neural_repro_check/neural_provenance_record/neural_audit prove model/seed/prompt/hash; neural_gate/neural_gate_record refuse failing assets by name and quarantine them. No fake generation: backend refusals propagate unchanged.
- Surface detail fields (v5 slice 7): detail_field_create/detail_preset_apply (elephant_wrinkle/giraffe_spots/fish_scales/feather_coat/fur_coat/zebra_stripes) bind procedural wrinkle/scale/feather/spot/fur/stripe patterns to parts with a declared world feature size; pattern_scale_check/detail_density_report measure pattern world-scale variance across parts (spots must not shrink on the neck); detail_flow_report scores detail direction against surface contour (wrinkle must follow the bend); detail_scale_equalize/detail_flow_align/detail_wear_blend/detail_repair_pass repair with before/after numbers; detail_coverage_report/detail_probe/detail_seam_report/detail_kind_report/surface_relief_measure/detail_wear_report/detail_field_list/detail_field_inspect/detail_compare/detail_audit/detail_gate complete measurement; detail_field_remove/detail_field_set/detail_target_set/detail_scale_set/detail_copy/detail_blend author fields; surface_relief_bake/detail_texture_bake bake relief normal maps and pattern textures. Detail is a field bound to contour, not a flat texture.
- Agent protocol depth (v5 slice 3): session_handoff/session_resume/session_digest hand a session between agents with a verifiable state digest; txn_begin/txn_apply/txn_commit/txn_rollback open transaction groups built across calls; idem_apply/idem_receipt give conflict-detecting idempotency with a receipt chain; cap_negotiate turns declared needs into a proceed/degraded/blocked verdict; work_submit/work_run/work_status queue plan steps with per-step verdicts; presence_heartbeat/touch_conflicts warn before two agents touch the same object. Per-domain verification triads verify_rig_*/verify_anim_*/verify_material_*/verify_physics_*/verify_seq_* (check/gate/repair) measure defects, gate on thresholds, and apply named bounded repairs.

Y is up. A cube of size 1 sitting on the ground has translation [0,0.5,0].
To extrude a side: select_faces with a region, then extrude. Prefer few ops. Name objects clearly.)";

std::string shell_quote(const std::string& s) {
    std::string o = "'";
    for (char c : s) {
        if (c == '\'') o += "'\\''";
        else o += c;
    }
    o += "'";
    return o;
}

std::string run_curl(const std::string& cmd) {
    FILE* p = popen(cmd.c_str(), "r");
    if (!p) return {};
    std::string out;
    char buf[4096];
    while (fgets(buf, sizeof(buf), p)) out += buf;
    pclose(p);
    return out;
}

/// Recover the complete ops from a response that was cut off mid-array.
///
/// A model that runs out of tokens part-way through a list has still produced
/// valid ops before the cut. Requiring a closing bracket discarded all of them,
/// turning a mostly-good answer into a total failure. Walk the text with a brace
/// stack and keep every object that parses and carries an "op" key; half an op
/// is not an op, so an unterminated one is dropped rather than guessed at.
bool salvage_truncated_ops(const std::string& s, nlohmann::json& out) {
    nlohmann::json kept = nlohmann::json::array();
    std::vector<std::size_t> open;
    bool in_string = false;
    bool escaped = false;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (in_string) {
            if (escaped) {
                escaped = false;
            } else if (c == '\\') {
                escaped = true;
            } else if (c == '"') {
                in_string = false;
            }
            continue;
        }
        if (c == '"') {
            in_string = true;
            continue;
        }
        if (c == '{') {
            open.push_back(i);
            continue;
        }
        if (c == '}' && !open.empty()) {
            const std::size_t start = open.back();
            open.pop_back();
            try {
                nlohmann::json one = nlohmann::json::parse(s.substr(start, i - start + 1));
                if (one.is_object() && one.contains("op")) kept.push_back(std::move(one));
            } catch (...) {
            }
        }
    }
    if (kept.empty()) return false;
    out = kept;
    return true;
}

bool extract_json_array(const std::string& s, nlohmann::json& out) {
    auto a = s.find('[');
    auto b = s.rfind(']');
    if (a != std::string::npos && b != std::string::npos && b > a) {
        try {
            out = nlohmann::json::parse(s.substr(a, b - a + 1));
            if (out.is_array()) return true;
        } catch (...) {
        }
    }
    return salvage_truncated_ops(s, out);
}

AgentReply apply_and_reply(Document& doc, const nlohmann::json& ops) {
    AgentReply r;
    r.ops = ops.is_array() ? ops : nlohmann::json::array({ops});
    OpResult orr = apply_ops(doc, ops);
    r.ok = orr.ok;
    r.text = orr.message;
    return r;
}

// Generic DSL passthrough for dispatched ops that have no hand-written verb.
//
// The DSL is a convenience surface over the same dispatcher, so an op with no
// verb is still reachable over JSON-RPC — but not from the DSL, which is the
// surface an agent actually types. Rather than hand-write 40-odd near-identical
// branches, any verb that is a dispatched op name is accepted here and its
// tokens are turned into the op JSON:
//
//     <op> [subject] [k=v ...]        e.g.  set_translation Box y=2
//     <op> {json}                     e.g.  set_material {"target":"Box","roughness":0.4}
//
// The subject is the first bare token. Which key it lands under depends on the
// op family, because the op signatures disagree: `name` for clip_* and
// graph_create, `graph` for the other graph_*, `target` for everything else
// (resolve_node reads `target`). A single rule made every graph_* call fail
// with "no graph named ''", which is why the family split is explicit.
//
// Values are typed by shape: `[a,b,c]` -> array, `true`/`false` -> bool,
// a number -> number, anything else -> string. That is enough for every op in
// the gap list; an op needing a nested object takes the `{json}` form.
bool dsl_passthrough(const std::string& c, const std::vector<std::string>& t,
                     nlohmann::json& ops) {
    static const std::set<std::string> kOps = [] {
        std::set<std::string> s;
        for (const auto& n : rpc::op_names()) s.insert(n);
        return s;
    }();
    if (!kOps.count(c)) return false;

    nlohmann::json op = {{"op", c}};
    size_t i = 1;
    if (i < t.size() && t[i].size() > 1 && t[i][0] == '{') {
        std::string blob = t[i];
        for (size_t j = i + 1; j < t.size(); ++j) blob += " " + t[j];
        try {
            nlohmann::json body = nlohmann::json::parse(blob);
            if (body.is_object())
                for (auto it = body.begin(); it != body.end(); ++it) op[it.key()] = it.value();
        } catch (const std::exception&) {
            return false;  // not JSON after all; let the intent layer try
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (i < t.size() && t[i].find('=') == std::string::npos) {
        const std::string& subj = t[i];
        if (c.rfind("clip_", 0) == 0 || c == "graph_create")
            op["name"] = subj;
        else if (c.rfind("graph_", 0) == 0)
            op["graph"] = subj;
        else
            op["target"] = subj;
        ++i;
    }
    for (; i < t.size(); ++i) {
        const std::string& tok = t[i];
        const size_t eq = tok.find('=');
        if (eq == std::string::npos || eq == 0) continue;
        const std::string key = tok.substr(0, eq);
        const std::string val = tok.substr(eq + 1);
        if (val.size() >= 2 && val.front() == '[' && val.back() == ']') {
            nlohmann::json arr = nlohmann::json::array();
            std::stringstream ss(val.substr(1, val.size() - 2));
            std::string item;
            while (std::getline(ss, item, ',')) {
                try {
                    arr.push_back(std::stod(item));
                } catch (const std::exception&) {
                    arr.push_back(item);
                }
            }
            op[key] = arr;
        } else if (val == "true" || val == "false") {
            op[key] = (val == "true");
        } else {
            try {
                size_t used = 0;
                const double d = std::stod(val, &used);
                if (used == val.size())
                    op[key] = d;
                else
                    op[key] = val;
            } catch (const std::exception&) {
                op[key] = val;
            }
        }
    }
    ops = nlohmann::json::array({op});
    return true;
}

// The dispatched ops that have no hand-written verb, listed explicitly so the
// op-sync gate can see each one is supported. The parsing lives in
// dsl_passthrough; this is only the registry, and it is consulted AFTER the
// intent layer so it cannot shadow a phrase the intent layer owns.
bool dsl_passthrough_verb(const std::string& c, const std::vector<std::string>& t,
                          nlohmann::json& ops) {
    if (c == "boolean") return dsl_passthrough(c, t, ops);
    if (c == "clip_create") return dsl_passthrough(c, t, ops);
    if (c == "clip_delete") return dsl_passthrough(c, t, ops);
    if (c == "clip_list") return dsl_passthrough(c, t, ops);
    if (c == "clip_set") return dsl_passthrough(c, t, ops);
    if (c == "delete_faces") return dsl_passthrough(c, t, ops);
    if (c == "displace") return dsl_passthrough(c, t, ops);
    if (c == "duplicate_faces") return dsl_passthrough(c, t, ops);
    if (c == "flip_normals") return dsl_passthrough(c, t, ops);
    if (c == "graph_create") return dsl_passthrough(c, t, ops);
    if (c == "graph_delete") return dsl_passthrough(c, t, ops);
    if (c == "graph_delete_node") return dsl_passthrough(c, t, ops);
    if (c == "graph_evaluate") return dsl_passthrough(c, t, ops);
    if (c == "graph_info") return dsl_passthrough(c, t, ops);
    if (c == "graph_link") return dsl_passthrough(c, t, ops);
    if (c == "graph_node") return dsl_passthrough(c, t, ops);
    if (c == "graph_set") return dsl_passthrough(c, t, ops);
    if (c == "graph_types") return dsl_passthrough(c, t, ops);
    if (c == "graph_unlink") return dsl_passthrough(c, t, ops);
    if (c == "import_fbx") return dsl_passthrough(c, t, ops);
    if (c == "key") return dsl_passthrough(c, t, ops);
    if (c == "loop_cut") return dsl_passthrough(c, t, ops);
    if (c == "remesh") return dsl_passthrough(c, t, ops);
    if (c == "retarget") return dsl_passthrough(c, t, ops);
    if (c == "select_edge_loop") return dsl_passthrough(c, t, ops);
    if (c == "select_edge_ring") return dsl_passthrough(c, t, ops);
    if (c == "select_edges") return dsl_passthrough(c, t, ops);
    if (c == "select_faces") return dsl_passthrough(c, t, ops);
    if (c == "select_more") return dsl_passthrough(c, t, ops);
    if (c == "select_vertices") return dsl_passthrough(c, t, ops);
    if (c == "select_verts") return dsl_passthrough(c, t, ops);
    if (c == "set_camera") return dsl_passthrough(c, t, ops);
    if (c == "set_material") return dsl_passthrough(c, t, ops);
    if (c == "set_rotation") return dsl_passthrough(c, t, ops);
    if (c == "set_scale") return dsl_passthrough(c, t, ops);
    if (c == "set_translation") return dsl_passthrough(c, t, ops);
    if (c == "shade_flat") return dsl_passthrough(c, t, ops);
    if (c == "shade_smooth") return dsl_passthrough(c, t, ops);
    if (c == "skin") return dsl_passthrough(c, t, ops);
    if (c == "to_ground") return dsl_passthrough(c, t, ops);
    if (c == "to_sphere") return dsl_passthrough(c, t, ops);
    if (c == "weld_distance") return dsl_passthrough(c, t, ops);
    return false;
}

bool dsl_command(const std::string& line, nlohmann::json& ops) {
    auto t = split_ws(line);
    if (t.empty()) return false;
    std::string c = lower_copy(t[0]);
    auto rest_name = [&](size_t i) -> std::string {
        if (i >= t.size()) return {};
        return t[i];
    };

    if (c == "help" || c == "list" || c == "info" || c == "preview" || c == "export" || c == "quit" ||
        c == "exit" || c == "save" || c == "open" || c == "load")
        return false;

    if (c == "new" || c == "reset" || c == "clear") {
        ops = nlohmann::json::array({{{"op", "new"}}});
        return true;
    }
    if (c == "undo") {
        ops = nlohmann::json::array({{{"op", "undo"}}});
        return true;
    }
    if (c == "redo") {
        ops = nlohmann::json::array({{{"op", "redo"}}});
        return true;
    }
    if (c == "import_obj") {
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "import_obj"}, {"path", t[1]}};
        for (size_t i = 2; i < t.size(); ++i)
            if (lower_copy(t[i]) == "replace") op["replace"] = true;
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "export_obj") {
        if (t.size() < 2) return false;
        ops = nlohmann::json::array({{{"op", "export_obj"}, {"path", t[1]}}});
        return true;
    }
    if (c == "export_fbx") {
        if (t.size() < 2) return false;
        ops = nlohmann::json::array({{{"op", "export_fbx"}, {"path", t[1]}}});
        return true;
    }
    // P3 (v4.0) — STL / PLY verbs. Forms: `interop_stl out.stl`,
    // `interop_stl out.stl ascii`, `interop_stl in.stl read`,
    // `interop_ply out.ply`, `interop_ply in.ply read`.
    if (c == "interop_stl" || c == "interop_ply") {
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", c}, {"path", t[1]}};
        for (size_t i = 2; i < t.size(); ++i) {
            const std::string a = lower_copy(t[i]);
            if (a == "read") op["action"] = "read";
            else if (a == "write") op["action"] = "write";
            else if (a == "ascii") op["format"] = "stl_ascii";
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "export_lods") {
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "export_lods"}, {"path", t[1]}};
        if (t.size() >= 3) {
            const std::string f = lower_copy(t[2]);
            if (f == "glb" || f == "fbx" || f == "obj") op["format"] = f;
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    // Solid verbs (v2.0 P7 slice 1). Forms: `solid_create cube Box`,
    // `solid_create sphere Ball size 1 1 1 segments 32`,
    // `solid_create cube B translation 0.5 0 0`,
    // `solid_boolean union A B Result`, `solid_volume Box`,
    // `solid_check Box`, `solid_tessellate Box MeshName`,
    // `solid_from_mesh Ball SolidName`.
    if (c == "solid_create") {
        nlohmann::json op = {{"op", "solid_create"}};
        size_t i = 1;
        if (i < t.size()) {
            op["primitive"] = lower_copy(t[i]);
            ++i;
        }
        if (i < t.size() && !is_number(t[i])) {
            op["name"] = t[i];
            ++i;
        }
        while (i < t.size()) {
            const std::string k = lower_copy(t[i]);
            if (k == "size" && i + 3 < t.size()) {
                Vec3 v;
                if (parse_vec3_tokens(t, i + 1, v)) op["size"] = vecj(v);
                i += 4;
            } else if (k == "translation" && i + 3 < t.size()) {
                Vec3 v;
                if (parse_vec3_tokens(t, i + 1, v)) op["translation"] = vecj(v);
                i += 4;
            } else if (k == "segments" && i + 1 < t.size() && is_number(t[i + 1])) {
                op["segments"] = to_f(t[i + 1]);
                i += 2;
            } else {
                ++i;
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "solid_boolean") {
        if (t.size() < 4) return false;
        nlohmann::json op = {{"op", "solid_boolean"}, {"mode", lower_copy(t[1])},
                             {"a", t[2]}, {"b", t[3]}};
        if (t.size() >= 5) op["name"] = t[4];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "solid_volume" || c == "solid_check") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["solid"] = t[1];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "solid_tessellate") {
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "solid_tessellate"}, {"solid", t[1]}};
        if (t.size() >= 3) op["target"] = t[2];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "solid_from_mesh") {
        nlohmann::json op = {{"op", "solid_from_mesh"}};
        if (t.size() >= 2) op["target"] = t[1];
        if (t.size() >= 3) op["name"] = t[2];
        ops = nlohmann::json::array({op});
        return true;
    }
    // Fillet verb (v2.0 P7 slice 3). Forms: `solid_fillet Box 0.1`,
    // `solid_fillet Box 0.1 all segments 16`,
    // `solid_fillet Box 0.1 edge 0 1`, `solid_fillet Box 0.1 all
    // result RoundBox`.
    if (c == "solid_fillet") {
        if (t.size() < 3 || !is_number(t[2])) return false;
        nlohmann::json op = {{"op", "solid_fillet"}, {"solid", t[1]}, {"radius", to_f(t[2])}};
        size_t i = 3;
        while (i < t.size()) {
            const std::string k = lower_copy(t[i]);
            if (k == "all") {
                op["edges"] = "all";
                ++i;
            } else if (k == "edge" && i + 2 < t.size() && is_number(t[i + 1]) &&
                       is_number(t[i + 2])) {
                op["edges"] = "edge";
                op["edge"] = nlohmann::json::array(
                    {static_cast<int>(to_f(t[i + 1])), static_cast<int>(to_f(t[i + 2]))});
                i += 3;
            } else if (k == "segments" && i + 1 < t.size() && is_number(t[i + 1])) {
                op["segments"] = to_f(t[i + 1]);
                i += 2;
            } else if (k == "result" && i + 1 < t.size()) {
                op["result"] = t[i + 1];
                i += 2;
            } else {
                ++i;
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    // Manufacture check verb (v4.0 slice 12). Forms:
    // `solid_manufacture_check Part`, `solid_manufacture_check Part
    // min_wall 0.002 max_overhang 0.1 overhang_angle 45 allow_voids`.
    if (c == "solid_manufacture_check") {
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "solid_manufacture_check"}, {"solid", t[1]}};
        size_t i = 2;
        while (i < t.size()) {
            const std::string k = lower_copy(t[i]);
            if (k == "min_wall" && i + 1 < t.size() && is_number(t[i + 1])) {
                op["min_wall"] = to_f(t[i + 1]);
                i += 2;
            } else if (k == "max_overhang" && i + 1 < t.size() &&
                       is_number(t[i + 1])) {
                op["max_overhang_fraction"] = to_f(t[i + 1]);
                i += 2;
            } else if (k == "overhang_angle" && i + 1 < t.size() &&
                       is_number(t[i + 1])) {
                op["overhang_angle"] = to_f(t[i + 1]);
                i += 2;
            } else if (k == "allow_voids") {
                op["allow_voids"] = true;
                ++i;
            } else {
                ++i;
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    // NURBS verbs (v2.0 P7 slice 2). Forms: `nurbs_curve C degree 3
    // points 0 0 0 1 0 0 1 1 0 0 1 0`, `nurbs_circle Ring radius 1
    // center 0 0 0 axis z`, `nurbs_surface S rows 2 cols 4 points ...`
    // (row-major triples), `nurbs_eval C u 0.5`, `nurbs_eval S u 0.5
    // v 0.25`, `loft Loft P1 P2 [nu 64 nv 32]`, `sweep Pipe Prof Path
    // stations 16`, `revolve Vase Prof [nu 64 nv 64]`.
    if (c == "nurbs_curve") {
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "nurbs_curve"}, {"name", t[1]}};
        size_t i = 2;
        while (i < t.size()) {
            const std::string k = lower_copy(t[i]);
            if (k == "degree" && i + 1 < t.size() && is_number(t[i + 1])) {
                op["degree"] = to_f(t[i + 1]);
                i += 2;
            } else if (k == "points") {
                nlohmann::json pts = nlohmann::json::array();
                ++i;
                while (i + 2 < t.size() && is_number(t[i]) && is_number(t[i + 1]) &&
                       is_number(t[i + 2])) {
                    pts.push_back({to_f(t[i]), to_f(t[i + 1]), to_f(t[i + 2])});
                    i += 3;
                }
                op["points"] = std::move(pts);
            } else {
                ++i;
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "nurbs_circle") {
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "nurbs_circle"}, {"name", t[1]}};
        size_t i = 2;
        while (i < t.size()) {
            const std::string k = lower_copy(t[i]);
            if (k == "radius" && i + 1 < t.size() && is_number(t[i + 1])) {
                op["radius"] = to_f(t[i + 1]);
                i += 2;
            } else if (k == "center" && i + 3 < t.size()) {
                Vec3 v;
                if (parse_vec3_tokens(t, i + 1, v)) op["center"] = vecj(v);
                i += 4;
            } else if (k == "axis" && i + 1 < t.size()) {
                op["axis"] = lower_copy(t[i + 1]);
                i += 2;
            } else {
                ++i;
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "nurbs_surface") {
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "nurbs_surface"}, {"name", t[1]}};
        int rows = 0, cols = 0;
        size_t i = 2;
        while (i < t.size()) {
            const std::string k = lower_copy(t[i]);
            if (k == "rows" && i + 1 < t.size() && is_number(t[i + 1])) {
                rows = static_cast<int>(to_f(t[i + 1]));
                i += 2;
            } else if (k == "cols" && i + 1 < t.size() && is_number(t[i + 1])) {
                cols = static_cast<int>(to_f(t[i + 1]));
                i += 2;
            } else if (k == "degree_u" && i + 1 < t.size() && is_number(t[i + 1])) {
                op["degree_u"] = to_f(t[i + 1]);
                i += 2;
            } else if (k == "degree_v" && i + 1 < t.size() && is_number(t[i + 1])) {
                op["degree_v"] = to_f(t[i + 1]);
                i += 2;
            } else if (k == "points") {
                nlohmann::json flat = nlohmann::json::array();
                ++i;
                while (i + 2 < t.size() && is_number(t[i]) && is_number(t[i + 1]) &&
                       is_number(t[i + 2])) {
                    flat.push_back({to_f(t[i]), to_f(t[i + 1]), to_f(t[i + 2])});
                    i += 3;
                }
                if (rows > 0 && cols > 0 && static_cast<int>(flat.size()) == rows * cols) {
                    nlohmann::json grid = nlohmann::json::array();
                    for (int r = 0; r < rows; ++r) {
                        nlohmann::json row = nlohmann::json::array();
                        for (int cc = 0; cc < cols; ++cc)
                            row.push_back(flat[static_cast<size_t>(r * cols + cc)]);
                        grid.push_back(std::move(row));
                    }
                    op["points"] = std::move(grid);
                } else {
                    op["points"] = std::move(flat);
                }
            } else {
                ++i;
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "nurbs_eval") {
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "nurbs_eval"}, {"target", t[1]}};
        size_t i = 2;
        while (i < t.size()) {
            const std::string k = lower_copy(t[i]);
            if ((k == "u" || k == "v") && i + 1 < t.size() && is_number(t[i + 1])) {
                op[k] = to_f(t[i + 1]);
                i += 2;
            } else {
                ++i;
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "loft") {
        if (t.size() < 4) return false;
        nlohmann::json op = {{"op", "loft"}, {"name", t[1]}};
        nlohmann::json profiles = nlohmann::json::array();
        size_t i = 2;
        while (i < t.size()) {
            const std::string k = lower_copy(t[i]);
            if ((k == "nu" || k == "nv") && i + 1 < t.size() && is_number(t[i + 1])) {
                op[k] = to_f(t[i + 1]);
                i += 2;
            } else if (k == "target" && i + 1 < t.size()) {
                op["target"] = t[i + 1];
                i += 2;
            } else {
                profiles.push_back(t[i]);
                ++i;
            }
        }
        op["profiles"] = std::move(profiles);
        ops = nlohmann::json::array({op});
        return true;
    }
    // v8 slice 4 loft/tube verbs: `loft_audit_report P1 P2 ...`,
    // `loft_repair_pass Name P1 P2 ...`, `tube_sweep_solve Name
    // Path radius 0.1 [radius_end 0.05 sides 24 stations 64]`.
    if (c == "loft_audit_report" || c == "loft_repair_pass") {
        const size_t first = (c == "loft_repair_pass") ? 2 : 1;
        if (t.size() < first + 2) return false;
        nlohmann::json op = {{"op", c}};
        if (c == "loft_repair_pass") op["name"] = t[1];
        nlohmann::json profiles = nlohmann::json::array();
        size_t i = first;
        while (i < t.size()) {
            const std::string k = lower_copy(t[i]);
            if ((k == "nu" || k == "nv" || k == "samples" ||
                 k == "twist_tol_deg") &&
                i + 1 < t.size() && is_number(t[i + 1])) {
                op[k] = to_f(t[i + 1]);
                i += 2;
            } else {
                profiles.push_back(t[i]);
                ++i;
            }
        }
        op["profiles"] = std::move(profiles);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "tube_sweep_solve") {
        if (t.size() < 3) return false;
        nlohmann::json op = {{"op", c}, {"name", t[1]}, {"curve", t[2]}};
        size_t i = 3;
        while (i < t.size()) {
            const std::string k = lower_copy(t[i]);
            if ((k == "radius" || k == "radius_end" || k == "sides" ||
                 k == "stations") &&
                i + 1 < t.size() && is_number(t[i + 1])) {
                op[k] = to_f(t[i + 1]);
                i += 2;
            } else if (k == "allow_self_intersection") {
                op[k] = true;
                ++i;
            } else {
                ++i;
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "sweep") {
        if (t.size() < 4) return false;
        nlohmann::json op = {{"op", "sweep"},
                             {"name", t[1]},
                             {"profile", t[2]},
                             {"path_curve", t[3]}};
        size_t i = 4;
        while (i < t.size()) {
            const std::string k = lower_copy(t[i]);
            if ((k == "stations" || k == "nu" || k == "nv") && i + 1 < t.size() &&
                is_number(t[i + 1])) {
                op[k] = to_f(t[i + 1]);
                i += 2;
            } else if (k == "target" && i + 1 < t.size()) {
                op["target"] = t[i + 1];
                i += 2;
            } else {
                ++i;
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "revolve") {
        if (t.size() < 3) return false;
        nlohmann::json op = {{"op", "revolve"}, {"name", t[1]}, {"profile", t[2]}};
        size_t i = 3;
        while (i < t.size()) {
            const std::string k = lower_copy(t[i]);
            if ((k == "nu" || k == "nv") && i + 1 < t.size() && is_number(t[i + 1])) {
                op[k] = to_f(t[i + 1]);
                i += 2;
            } else if (k == "target" && i + 1 < t.size()) {
                op["target"] = t[i + 1];
                i += 2;
            } else {
                ++i;
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    // Sketch verbs (v2.0 P7 slice 4). Forms: `sketch_create S`,
    // `sketch_add S line 0 0 2 0`, `sketch_add S point 1 2`,
    // `sketch_add S circle 0 0 1`, `sketch_add S arc 0 0 1 0 90`,
    // `sketch_constrain S coincident 0 end 1 start`,
    // `sketch_constrain S horizontal 0`,
    // `sketch_constrain S parallel 0 1`,
    // `sketch_constrain S distance 0 end 1 start 2.0`,
    // `sketch_constrain S distance 0 2.0` (line length),
    // `sketch_constrain S fixed 0 start 1 2`,
    // `sketch_solve S`, `sketch_report S`,
    // `sketch_extrude S 3`, `sketch_extrude S 3 result Box`.
    if (c == "sketch_create") {
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "sketch_create"}, {"name", t[1]}};
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "sketch_add") {
        if (t.size() < 3) return false;
        const std::string kind = lower_copy(t[2]);
        nlohmann::json op = {{"op", "sketch_add"}, {"sketch", t[1]}, {"kind", kind}};
        if (kind == "point") {
            if (t.size() < 5 || !is_number(t[3]) || !is_number(t[4])) return false;
            op["point"] = {to_f(t[3]), to_f(t[4])};
        } else if (kind == "line") {
            if (t.size() < 7) return false;
            for (size_t i = 3; i < 7; ++i)
                if (!is_number(t[i])) return false;
            op["points"] = {{to_f(t[3]), to_f(t[4])}, {to_f(t[5]), to_f(t[6])}};
        } else if (kind == "circle") {
            if (t.size() < 6) return false;
            for (size_t i = 3; i < 6; ++i)
                if (!is_number(t[i])) return false;
            op["center"] = {to_f(t[3]), to_f(t[4])};
            op["radius"] = to_f(t[5]);
        } else if (kind == "arc") {
            if (t.size() < 8) return false;
            for (size_t i = 3; i < 8; ++i)
                if (!is_number(t[i])) return false;
            op["center"] = {to_f(t[3]), to_f(t[4])};
            op["radius"] = to_f(t[5]);
            op["a0"] = to_f(t[6]);
            op["a1"] = to_f(t[7]);
        } else {
            return false;
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "sketch_constrain") {
        if (t.size() < 4) return false;
        const std::string type = lower_copy(t[2]);
        nlohmann::json op = {{"op", "sketch_constrain"}, {"sketch", t[1]}, {"type", type}};
        auto ref = [&](size_t i) {
            nlohmann::json r = nlohmann::json::array({static_cast<int>(to_f(t[i]))});
            if (i + 1 < t.size() && !is_number(t[i + 1])) {
                r.push_back(lower_copy(t[i + 1]));
            }
            return r;
        };
        auto is_part = [&](const std::string& s) {
            const std::string k = lower_copy(s);
            return k == "start" || k == "end" || k == "center" || k == "point";
        };
        if (type == "coincident") {
            if (t.size() < 7 || !is_number(t[3]) || !is_part(t[4]) || !is_number(t[5]) ||
                !is_part(t[6]))
                return false;
            op["a"] = ref(3);
            op["b"] = ref(5);
        } else if (type == "horizontal" || type == "vertical") {
            if (!is_number(t[3])) return false;
            op["a"] = ref(3);
        } else if (type == "parallel" || type == "perpendicular" || type == "equal") {
            if (t.size() < 5 || !is_number(t[3]) || !is_number(t[4])) return false;
            op["a"] = ref(3);
            op["b"] = ref(4);
        } else if (type == "distance") {
            // Two forms: `distance A-ref B-ref value` or
            // `distance line value` (a line's length).
            if (t.size() < 5 || !is_number(t[3])) return false;
            if (t.size() >= 6 && is_part(t[4]) && is_number(t[5])) {
                if (t.size() < 8 || !is_part(t[6]) || !is_number(t[7])) return false;
                op["a"] = ref(3);
                op["b"] = ref(5);
                op["value"] = to_f(t[7]);
            } else if (is_number(t[4])) {
                op["a"] = ref(3);
                op["value"] = to_f(t[4]);
            } else {
                return false;
            }
        } else if (type == "fixed") {
            if (t.size() < 7 || !is_number(t[3]) || !is_part(t[4]) || !is_number(t[5]) ||
                !is_number(t[6]))
                return false;
            op["a"] = ref(3);
            op["at"] = {to_f(t[5]), to_f(t[6])};
        } else {
            return false;
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "sketch_solve" || c == "sketch_report") {
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", c}, {"sketch", t[1]}};
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "sketch_extrude") {
        if (t.size() < 3 || !is_number(t[2])) return false;
        nlohmann::json op = {{"op", "sketch_extrude"}, {"sketch", t[1]}, {"depth", to_f(t[2])}};
        size_t i = 3;
        while (i < t.size()) {
            const std::string k = lower_copy(t[i]);
            if (k == "result" && i + 1 < t.size()) {
                op["result"] = t[i + 1];
                i += 2;
            } else {
                ++i;
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    // Modifier stack verbs (v2.0 P9 slice 1). Forms:
    // `modifier_add Box mirror [axis z] [name M]`,
    // `modifier_add Box array count 4 offset 1.2 0 0`,
    // `modifier_add Box array count 4 axis x spacing 1.2`,
    // `modifier_add Box bevel amount 0.12 [edges all | edges 0 1 1 2]`,
    // `modifier_remove Box Mirror` / `modifier_remove Box 0`,
    // `modifier_set Box Array count 5` / `modifier_set Box Mirror enabled false`,
    // `modifier_move Box Array 0`, `modifier_eval Box`,
    // `modifier_apply Box` / `modifier_apply Box Array`.
    if (c == "modifier_add") {
        if (t.size() < 3) return false;
        nlohmann::json op = {{"op", "modifier_add"}, {"target", t[1]}, {"type", lower_copy(t[2])}};
        size_t i = 3;
        while (i < t.size()) {
            const std::string k = lower_copy(t[i]);
            if (k == "axis" && i + 1 < t.size()) {
                op["axis"] = t[i + 1];
                i += 2;
            } else if (k == "count" && i + 1 < t.size() && is_number(t[i + 1])) {
                op["count"] = to_f(t[i + 1]);
                i += 2;
            } else if (k == "spacing" && i + 1 < t.size() && is_number(t[i + 1])) {
                op["spacing"] = to_f(t[i + 1]);
                i += 2;
            } else if (k == "amount" && i + 1 < t.size() && is_number(t[i + 1])) {
                op["amount"] = to_f(t[i + 1]);
                i += 2;
            } else if (k == "offset") {
                nlohmann::json off = nlohmann::json::array();
                ++i;
                while (i < t.size() && is_number(t[i]) && off.size() < 3) {
                    off.push_back(to_f(t[i]));
                    ++i;
                }
                if (off.size() == 3) op["offset"] = std::move(off);
            } else if (k == "edges") {
                ++i;
                if (i < t.size() && lower_copy(t[i]) == "all") {
                    op["edges"] = "all";
                    ++i;
                } else {
                    nlohmann::json arr = nlohmann::json::array();
                    while (i + 1 < t.size() && is_number(t[i]) && is_number(t[i + 1])) {
                        arr.push_back(nlohmann::json::array(
                            {static_cast<int>(to_f(t[i])), static_cast<int>(to_f(t[i + 1]))}));
                        i += 2;
                    }
                    if (!arr.empty()) op["edges"] = std::move(arr);
                }
            } else if (k == "name" && i + 1 < t.size()) {
                op["name"] = t[i + 1];
                i += 2;
            } else if (k == "enabled" && i + 1 < t.size()) {
                const std::string v = lower_copy(t[i + 1]);
                if (v == "false" || v == "off" || v == "0") op["enabled"] = false;
                else if (v == "true" || v == "on" || v == "1") op["enabled"] = true;
                i += 2;
            } else {
                ++i;
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "modifier_remove" || c == "modifier_apply") {
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", c}, {"target", t[1]}};
        if (t.size() >= 3) {
            if (is_number(t[2])) op["index"] = static_cast<int>(to_f(t[2]));
            else op["name"] = t[2];
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "modifier_set") {
        if (t.size() < 3) return false;
        nlohmann::json op = {{"op", "modifier_set"}, {"target", t[1]}};
        if (is_number(t[2])) op["index"] = static_cast<int>(to_f(t[2]));
        else op["name"] = t[2];
        size_t i = 3;
        while (i < t.size()) {
            const std::string k = lower_copy(t[i]);
            if (k == "axis" && i + 1 < t.size()) {
                op["axis"] = t[i + 1];
                i += 2;
            } else if (k == "count" && i + 1 < t.size() && is_number(t[i + 1])) {
                op["count"] = to_f(t[i + 1]);
                i += 2;
            } else if (k == "amount" && i + 1 < t.size() && is_number(t[i + 1])) {
                op["amount"] = to_f(t[i + 1]);
                i += 2;
            } else if (k == "offset") {
                nlohmann::json off = nlohmann::json::array();
                ++i;
                while (i < t.size() && is_number(t[i]) && off.size() < 3) {
                    off.push_back(to_f(t[i]));
                    ++i;
                }
                if (off.size() == 3) op["offset"] = std::move(off);
            } else if (k == "edges") {
                ++i;
                if (i < t.size() && lower_copy(t[i]) == "all") {
                    op["edges"] = "all";
                    ++i;
                } else {
                    nlohmann::json arr = nlohmann::json::array();
                    while (i + 1 < t.size() && is_number(t[i]) && is_number(t[i + 1])) {
                        arr.push_back(nlohmann::json::array(
                            {static_cast<int>(to_f(t[i])), static_cast<int>(to_f(t[i + 1]))}));
                        i += 2;
                    }
                    if (!arr.empty()) op["edges"] = std::move(arr);
                }
            } else if (k == "enabled" && i + 1 < t.size()) {
                const std::string v = lower_copy(t[i + 1]);
                if (v == "false" || v == "off" || v == "0") op["enabled"] = false;
                else if (v == "true" || v == "on" || v == "1") op["enabled"] = true;
                i += 2;
            } else {
                ++i;
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "modifier_move") {
        if (t.size() < 4 || !is_number(t[3])) return false;
        nlohmann::json op = {{"op", "modifier_move"}, {"target", t[1]}, {"to", to_f(t[3])}};
        if (is_number(t[2])) op["index"] = static_cast<int>(to_f(t[2]));
        else op["name"] = t[2];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "modifier_eval") {
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "modifier_eval"}, {"target", t[1]}};
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "graph_param") {
        // graph_param <graph> <name> <node> <socket> [value...]
        // The parameter's type comes from the socket it drives, so it is
        // not spelled out here. The value is one number, three numbers for
        // a vec3, or the remaining tokens joined as a string.
        if (t.size() < 5) return false;
        nlohmann::json op = {{"op", "graph_param"},
                             {"graph", t[1]},
                             {"name", t[2]},
                             {"node", t[3]},
                             {"socket", t[4]}};
        if (t.size() > 5) {
            bool all_num = true;
            for (size_t i = 5; i < t.size(); ++i)
                if (!is_number(t[i])) all_num = false;
            if (all_num && t.size() == 6) {
                op["value"] = to_f(t[5]);
            } else if (all_num && t.size() == 8) {
                op["value"] = nlohmann::json::array({to_f(t[5]), to_f(t[6]), to_f(t[7])});
            } else if (all_num) {
                return false;
            } else {
                std::string joined;
                for (size_t i = 5; i < t.size(); ++i) {
                    if (!joined.empty()) joined += " ";
                    joined += t[i];
                }
                op["value"] = joined;
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    // Material shader graphs + PBR compliance (v4.0 P5). One verb per op,
    // so the V1 no-verb count stays at its pinned 42.
    if (c == "shader_create") {
        if (t.size() < 2) return false;
        ops = nlohmann::json::array(
            {nlohmann::json::object({{"op", "shader_create"}, {"name", t[1]}})});
        return true;
    }
    if (c == "shader_node") {
        // shader_node <graph> <type> [name] [x y]
        if (t.size() < 3) return false;
        nlohmann::json op = {{"op", "shader_node"}, {"graph", t[1]}, {"type", t[2]}};
        if (t.size() >= 4) op["name"] = t[3];
        if (t.size() >= 6 && is_number(t[4]) && is_number(t[5])) {
            op["x"] = to_f(t[4]);
            op["y"] = to_f(t[5]);
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "shader_set") {
        // shader_set <graph> <node> <socket> <value...>: one number, three
        // numbers for a vec3, or the remaining tokens joined as a string.
        if (t.size() < 5) return false;
        nlohmann::json op = {{"op", "shader_set"},
                             {"graph", t[1]},
                             {"node", t[2]},
                             {"socket", t[3]}};
        bool all_num = true;
        for (size_t i = 4; i < t.size(); ++i)
            if (!is_number(t[i])) all_num = false;
        if (all_num && t.size() == 5) {
            op["value"] = to_f(t[4]);
        } else if (all_num && t.size() == 7) {
            op["value"] = nlohmann::json::array({to_f(t[4]), to_f(t[5]), to_f(t[6])});
        } else if (all_num) {
            return false;
        } else {
            std::string joined;
            for (size_t i = 4; i < t.size(); ++i) {
                if (!joined.empty()) joined += " ";
                joined += t[i];
            }
            op["value"] = joined;
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "shader_link") {
        // shader_link <graph> <to-node> <socket> <from-node>
        if (t.size() < 5) return false;
        ops = nlohmann::json::array({nlohmann::json::object(
            {{"op", "shader_link"},
             {"graph", t[1]},
             {"node", t[2]},
             {"socket", t[3]},
             {"from", t[4]}})});
        return true;
    }
    if (c == "shader_unlink") {
        if (t.size() < 4) return false;
        ops = nlohmann::json::array({nlohmann::json::object(
            {{"op", "shader_unlink"},
             {"graph", t[1]},
             {"node", t[2]},
             {"socket", t[3]}})});
        return true;
    }
    if (c == "shader_delete_node") {
        if (t.size() < 3) return false;
        ops = nlohmann::json::array({nlohmann::json::object(
            {{"op", "shader_delete_node"}, {"graph", t[1]}, {"node", t[2]}})});
        return true;
    }
    if (c == "shader_delete") {
        if (t.size() < 2) return false;
        ops = nlohmann::json::array(
            {nlohmann::json::object({{"op", "shader_delete"}, {"graph", t[1]}})});
        return true;
    }
    if (c == "shader_report") {
        nlohmann::json op = {{"op", "shader_report"}};
        if (t.size() >= 2) op["graph"] = t[1];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "shader_eval") {
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "shader_eval"}, {"graph", t[1]}};
        if (t.size() >= 3) op["target"] = t[2];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "shader_apply") {
        if (t.size() < 3) return false;
        ops = nlohmann::json::array({nlohmann::json::object(
            {{"op", "shader_apply"}, {"graph", t[1]}, {"target", t[2]}})});
        return true;
    }
    if (c == "pbr_check") {
        nlohmann::json op = {{"op", "pbr_check"}};
        if (t.size() >= 2) op["target"] = t[1];
        ops = nlohmann::json::array({op});
        return true;
    }
    // Animation, all of it (v4.0 P6). One verb per op, so the V1
    // no-verb count stays at its pinned 42.
    if (c == "ease_eval") {
        nlohmann::json op = {{"op", "ease_eval"}};
        if (t.size() >= 2) op["ease"] = t[1];
        if (t.size() >= 3 && is_number(t[2])) op["u"] = to_f(t[2]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "curve_report") {
        nlohmann::json op = {{"op", "curve_report"}};
        if (t.size() >= 2) op["clip"] = t[1];
        if (t.size() >= 3) op["target"] = t[2];
        if (t.size() >= 4 && is_number(t[3])) op["frame"] = static_cast<int>(to_f(t[3]));
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "curve_edit") {
        // curve_edit <action> <target> <channel> <frame> [to_frame|ease|interp]
        if (t.size() < 5 || !is_number(t[4])) return false;
        nlohmann::json op = {{"op", "curve_edit"},
                             {"action", t[1]},
                             {"target", t[2]},
                             {"channel", t[3]},
                             {"frame", static_cast<int>(to_f(t[4]))}};
        if (t.size() >= 6) {
            if (t[1] == "move" && is_number(t[5]))
                op["to_frame"] = static_cast<int>(to_f(t[5]));
            else if (t[1] == "set_ease") op["ease"] = t[5];
            else if (t[1] == "set_interp") op["interp"] = t[5];
            else if (t[1] == "scale_time" && is_number(t[5]))
                op["factor"] = to_f(t[5]);
            else if (t[1] == "offset_time" && is_number(t[5]))
                op["offset"] = static_cast<int>(to_f(t[5]));
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "driver_add") {
        // driver_add <name> <source> <target> [mode] [scale] [offset]
        // (location.x -> location.x; use the JSON op for other axes)
        if (t.size() < 4) return false;
        nlohmann::json op = {{"op", "driver_add"},
                             {"name", t[1]},
                             {"source", t[2]},
                             {"target", t[3]}};
        if (t.size() >= 5) op["mode"] = t[4];
        if (t.size() >= 6 && is_number(t[5])) op["scale"] = to_f(t[5]);
        if (t.size() >= 7 && is_number(t[6])) op["offset"] = to_f(t[6]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "driver_remove") {
        if (t.size() < 2) return false;
        ops = nlohmann::json::array({nlohmann::json::object(
            {{"op", "driver_remove"}, {"name", t[1]}})});
        return true;
    }
    if (c == "driver_report") {
        ops = nlohmann::json::array({nlohmann::json::object({{"op", "driver_report"}})});
        return true;
    }
    if (c == "driver_eval") {
        ops = nlohmann::json::array({nlohmann::json::object({{"op", "driver_eval"}})});
        return true;
    }
    if (c == "nla_add") {
        // nla_add <name> <clip> [start] [weight] [blend]
        if (t.size() < 3) return false;
        nlohmann::json op = {{"op", "nla_add"}, {"name", t[1]}, {"clip", t[2]}};
        if (t.size() >= 4 && is_number(t[3])) op["start"] = static_cast<int>(to_f(t[3]));
        if (t.size() >= 5 && is_number(t[4])) op["weight"] = to_f(t[4]);
        if (t.size() >= 6) op["blend"] = t[5];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "nla_remove") {
        if (t.size() < 2) return false;
        ops = nlohmann::json::array({nlohmann::json::object(
            {{"op", "nla_remove"}, {"name", t[1]}})});
        return true;
    }
    if (c == "nla_set") {
        // nla_set <name> <weight>
        if (t.size() < 3 || !is_number(t[2])) return false;
        ops = nlohmann::json::array({nlohmann::json::object(
            {{"op", "nla_set"}, {"name", t[1]}, {"weight", to_f(t[2])}})});
        return true;
    }
    if (c == "nla_report") {
        nlohmann::json op = {{"op", "nla_report"}};
        if (t.size() >= 2 && is_number(t[1]))
            op["frame"] = static_cast<int>(to_f(t[1]));
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "anim_bake") {
        // anim_bake <name> [stack|clip]
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "anim_bake"}, {"name", t[1]}};
        if (t.size() >= 3) op["source"] = t[2];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "motion_path") {
        // motion_path <target> <name> <frames> <x y z> [<x y z> ...]
        if (t.size() < 10 || !is_number(t[3]) || (t.size() - 4) % 3 != 0)
            return false;
        nlohmann::json op = {{"op", "motion_path"},
                             {"target", t[1]},
                             {"name", t[2]},
                             {"frames", static_cast<int>(to_f(t[3]))}};
        nlohmann::json wps = nlohmann::json::array();
        for (size_t i = 4; i + 2 < t.size(); i += 3) {
            if (!is_number(t[i]) || !is_number(t[i + 1]) || !is_number(t[i + 2]))
                return false;
            wps.push_back(nlohmann::json::array(
                {to_f(t[i]), to_f(t[i + 1]), to_f(t[i + 2])}));
        }
        op["waypoints"] = wps;
        ops = nlohmann::json::array({op});
        return true;
    }
    // Curves, text, metaballs, volumes, clouds (v4.0 P8). One verb
    // per op, so the V1 no-verb count stays at its pinned 42.
    if (c == "text_create") {
        // text_create <name> <size> <depth> <text...>
        if (t.size() < 5 || !is_number(t[2]) || !is_number(t[3]))
            return false;
        std::string text = t[4];
        for (size_t i = 5; i < t.size(); ++i) text += " " + t[i];
        ops = nlohmann::json::array({nlohmann::json::object(
            {{"op", "text_create"},
             {"name", t[1]},
             {"size", to_f(t[2])},
             {"depth", to_f(t[3])},
             {"text", text}})});
        return true;
    }
    if (c == "metaball_create") {
        // metaball_create <name> [threshold]
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "metaball_create"}, {"name", t[1]}};
        if (t.size() >= 3 && is_number(t[2])) op["threshold"] = to_f(t[2]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "metaball_add") {
        // metaball_add <set> <x y z> [radius] [strength]
        if (t.size() < 5 || !is_number(t[2]) || !is_number(t[3]) ||
            !is_number(t[4]))
            return false;
        nlohmann::json op = {{"op", "metaball_add"},
                             {"set", t[1]},
                             {"center", nlohmann::json::array(
                                            {to_f(t[2]), to_f(t[3]),
                                             to_f(t[4])})}};
        if (t.size() >= 6 && is_number(t[5])) op["radius"] = to_f(t[5]);
        if (t.size() >= 7 && is_number(t[6])) op["strength"] = to_f(t[6]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "metaball_field") {
        // metaball_field <set> <x y z>
        if (t.size() < 5 || !is_number(t[2]) || !is_number(t[3]) ||
            !is_number(t[4]))
            return false;
        ops = nlohmann::json::array({nlohmann::json::object(
            {{"op", "metaball_field"},
             {"set", t[1]},
             {"point",
              nlohmann::json::array({to_f(t[2]), to_f(t[3]), to_f(t[4])})}})});
        return true;
    }
    if (c == "metaball_polygonize") {
        // metaball_polygonize <set> [name] [resolution]
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "metaball_polygonize"}, {"set", t[1]}};
        if (t.size() >= 3) op["name"] = t[2];
        if (t.size() >= 4 && is_number(t[3]))
            op["resolution"] = static_cast<int>(to_f(t[3]));
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "cloud_create") {
        // cloud_create <name> [density] [noise]
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "cloud_create"}, {"name", t[1]}};
        if (t.size() >= 3 && is_number(t[2])) op["density"] = to_f(t[2]);
        if (t.size() >= 4 && is_number(t[3])) op["noise"] = to_f(t[3]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "cloud_density") {
        // cloud_density <cloud> <x y z>
        if (t.size() < 5 || !is_number(t[2]) || !is_number(t[3]) ||
            !is_number(t[4]))
            return false;
        ops = nlohmann::json::array({nlohmann::json::object(
            {{"op", "cloud_density"},
             {"cloud", t[1]},
             {"point",
              nlohmann::json::array({to_f(t[2]), to_f(t[3]), to_f(t[4])})}})});
        return true;
    }
    if (c == "cloud_report") {
        if (t.size() < 2) return false;
        ops = nlohmann::json::array({nlohmann::json::object(
            {{"op", "cloud_report"}, {"cloud", t[1]}})});
        return true;
    }
    if (c == "curve_measure") {
        if (t.size() < 2) return false;
        ops = nlohmann::json::array({nlohmann::json::object(
            {{"op", "curve_measure"}, {"curve", t[1]}})});
        return true;
    }
    if (c == "curve_mesh") {
        // curve_mesh <curve> [name] [radius] [sides] [stations]
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "curve_mesh"}, {"curve", t[1]}};
        if (t.size() >= 3) op["name"] = t[2];
        if (t.size() >= 4 && is_number(t[3])) op["radius"] = to_f(t[3]);
        if (t.size() >= 5 && is_number(t[4]))
            op["sides"] = static_cast<int>(to_f(t[4]));
        if (t.size() >= 6 && is_number(t[5]))
            op["stations"] = static_cast<int>(to_f(t[5]));
        ops = nlohmann::json::array({op});
        return true;
    }
    // Physics (v4.0 P12). One verb per op, so the V1 no-verb
    // count stays at its pinned 42. The verbs run the documented
    // default specs; full specs go through JSON.
    if (c == "physics_field") {
        // physics_field <kind> <x y z> [strength]
        if (t.size() < 5 || !is_number(t[2]) || !is_number(t[3]) ||
            !is_number(t[4]))
            return false;
        nlohmann::json op = {{"op", "physics_field"},
                             {"kind", lower_copy(t[1])},
                             {"point", nlohmann::json::array(
                                           {to_f(t[2]), to_f(t[3]),
                                            to_f(t[4])})}};
        if (t.size() >= 6 && is_number(t[5])) op["strength"] = to_f(t[5]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "physics_rigid") {
        // physics_rigid [steps] [bake_clip]
        nlohmann::json op = {{"op", "physics_rigid"}};
        if (t.size() >= 2 && is_number(t[1]))
            op["steps"] = static_cast<int>(to_f(t[1]));
        if (t.size() >= 3) op["bake_clip"] = t[2];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "physics_cloth") {
        // physics_cloth [nx] [ny] [steps] [node]
        nlohmann::json op = {{"op", "physics_cloth"},
                             {"pin_edge", "top"}};
        if (t.size() >= 2 && is_number(t[1]))
            op["nx"] = static_cast<int>(to_f(t[1]));
        if (t.size() >= 3 && is_number(t[2]))
            op["ny"] = static_cast<int>(to_f(t[2]));
        if (t.size() >= 4 && is_number(t[3]))
            op["steps"] = static_cast<int>(to_f(t[3]));
        if (t.size() >= 5) op["node"] = t[4];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "physics_soft") {
        // physics_soft [steps] [node]
        nlohmann::json op = {{"op", "physics_soft"}};
        if (t.size() >= 2 && is_number(t[1]))
            op["steps"] = static_cast<int>(to_f(t[1]));
        if (t.size() >= 3) op["node"] = t[2];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "physics_particles") {
        // physics_particles [burst] [steps] [seed]
        nlohmann::json op = {{"op", "physics_particles"}};
        if (t.size() >= 2 && is_number(t[1]))
            op["burst"] = static_cast<int>(to_f(t[1]));
        if (t.size() >= 3 && is_number(t[2]))
            op["steps"] = static_cast<int>(to_f(t[2]));
        if (t.size() >= 4 && is_number(t[3]))
            op["seed"] = static_cast<int>(to_f(t[3]));
        ops = nlohmann::json::array({op});
        return true;
    }
    // Sequencer + motion tracking (v4.0 P14). One verb per op, so
    // the V1 no-verb count stays at its pinned 42. The verbs run
    // the documented default specs; full specs go through JSON.
    if (c == "seq_config") {
        // seq_config [fps] [width] [height]
        nlohmann::json op = {{"op", "seq_config"}};
        if (t.size() >= 2 && is_number(t[1]))
            op["fps"] = static_cast<int>(to_f(t[1]));
        if (t.size() >= 3 && is_number(t[2]))
            op["width"] = static_cast<int>(to_f(t[2]));
        if (t.size() >= 4 && is_number(t[3]))
            op["height"] = static_cast<int>(to_f(t[3]));
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "seq_add") {
        // seq_add <name> [kind] [start] [duration] [channel] [path]
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "seq_add"}, {"name", t[1]}};
        if (t.size() >= 3) op["kind"] = lower_copy(t[2]);
        if (t.size() >= 4 && is_number(t[3]))
            op["start"] = static_cast<int>(to_f(t[3]));
        if (t.size() >= 5 && is_number(t[4]))
            op["duration"] = static_cast<int>(to_f(t[4]));
        if (t.size() >= 6 && is_number(t[5]))
            op["channel"] = static_cast<int>(to_f(t[5]));
        if (t.size() >= 7) op["path"] = t[6];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "seq_remove") {
        // seq_remove <name>
        if (t.size() < 2) return false;
        ops = nlohmann::json::array(
            {{{"op", "seq_remove"}, {"name", t[1]}}});
        return true;
    }
    if (c == "seq_report") {
        ops = nlohmann::json::array({{{"op", "seq_report"}}});
        return true;
    }
    if (c == "seq_render") {
        // seq_render <path.avi> [start_frame] [end_frame]
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "seq_render"}, {"path", t[1]}};
        if (t.size() >= 3 && is_number(t[2]))
            op["start_frame"] = static_cast<int>(to_f(t[2]));
        if (t.size() >= 4 && is_number(t[3]))
            op["end_frame"] = static_cast<int>(to_f(t[3]));
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "track_points") {
        // track_points <name> <x> <y> [frame_end] [store]
        if (t.size() < 4 || !is_number(t[2]) || !is_number(t[3]))
            return false;
        nlohmann::json op = {
            {"op", "track_points"},
            {"seeds", nlohmann::json::array({{{"name", t[1]},
                                              {"x", to_f(t[2])},
                                              {"y", to_f(t[3])}}})}};
        if (t.size() >= 5 && is_number(t[4]))
            op["frame_end"] = static_cast<int>(to_f(t[4]));
        if (t.size() >= 6) op["store"] = t[5];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "track_camera") {
        // track_camera <stored_track> <eye_x> <eye_y> <eye_z>
        // (points3d and bake go through JSON; the verb names the
        // stored record and the initial eye)
        if (t.size() < 5 || !is_number(t[2]) || !is_number(t[3]) ||
            !is_number(t[4]))
            return false;
        nlohmann::json op = {
            {"op", "track_camera"},
            {"track", t[1]},
            {"init_eye", nlohmann::json::array(
                             {to_f(t[2]), to_f(t[3]), to_f(t[4])})}};
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "track_validate") {
        // track_validate [frames] (points3d goes through JSON)
        nlohmann::json op = {{"op", "track_validate"}};
        if (t.size() >= 2 && is_number(t[1]))
            op["frames"] = static_cast<int>(to_f(t[1]));
        ops = nlohmann::json::array({op});
        return true;
    }

    // FreeCAD tail (v4.0 P15). One verb per op, so the V1
    // no-verb count stays at its pinned 42. The verbs run the
    // documented default specs; full specs go through JSON.
    if (c == "draft_create") {
        // draft_create <name> [plane]
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "draft_create"}, {"name", t[1]}};
        if (t.size() >= 3) op["plane"] = lower_copy(t[2]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "draft_add") {
        // draft_add <draft> line x1 y1 x2 y2 |
        // draft_add <draft> rectangle x y w h |
        // draft_add <draft> circle cx cy r
        if (t.size() < 3) return false;
        const std::string kind = lower_copy(t[2]);
        nlohmann::json op = {{"op", "draft_add"},
                             {"draft", t[1]},
                             {"kind", kind}};
        auto num = [&](size_t i) {
            return i < t.size() && is_number(t[i]);
        };
        if (kind == "line") {
            if (!num(3) || !num(4) || !num(5) || !num(6)) return false;
            op["points"] = nlohmann::json::array(
                {nlohmann::json::array({to_f(t[3]), to_f(t[4])}),
                 nlohmann::json::array({to_f(t[5]), to_f(t[6])})});
        } else if (kind == "rectangle") {
            if (!num(3) || !num(4) || !num(5) || !num(6)) return false;
            op["corner"] = nlohmann::json::array({to_f(t[3]), to_f(t[4])});
            op["size"] = nlohmann::json::array({to_f(t[5]), to_f(t[6])});
        } else if (kind == "circle") {
            if (!num(3) || !num(4) || !num(5)) return false;
            op["center"] = nlohmann::json::array({to_f(t[3]), to_f(t[4])});
            op["radius"] = to_f(t[5]);
        } else {
            return false;
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "draft_report") {
        if (t.size() < 2) return false;
        ops = nlohmann::json::array(
            {{{"op", "draft_report"}, {"draft", t[1]}}});
        return true;
    }
    if (c == "draft_export") {
        // draft_export <draft> <path> [svg|dxf]
        if (t.size() < 3) return false;
        nlohmann::json op = {{"op", "draft_export"},
                             {"draft", t[1]},
                             {"path", t[2]}};
        if (t.size() >= 4) op["format"] = lower_copy(t[3]);
        else if (t[2].size() > 4 &&
                 lower_copy(t[2].substr(t[2].size() - 4)) == ".dxf")
            op["format"] = "dxf";
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "cam_toolpath") {
        // cam_toolpath <profile|pocket|drill> <rectangle|circle>
        // (documented default spec; full spec goes through JSON)
        nlohmann::json op = {{"op", "cam_toolpath"},
                             {"mode", t.size() >= 2 ? lower_copy(t[1])
                                                    : "pocket"},
                             {"shape", t.size() >= 3 ? lower_copy(t[2])
                                                     : "rectangle"},
                             {"size", nlohmann::json::array({0.2, 0.1})},
                             {"radius", 0.05},
                             {"tool_diameter", 0.01},
                             {"depth", 0.03},
                             {"stepdown", 0.01},
                             {"feed", 800},
                             {"spindle", 12000}};
        if (op["mode"] == "drill")
            op["points"] = nlohmann::json::array(
                {nlohmann::json::array({0.0, 0.0})});
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "robot_create") {
        // robot_create <name> <len1> <len2> ... (z-axis joints)
        if (t.size() < 3) return false;
        nlohmann::json joints = nlohmann::json::array();
        for (size_t i = 2; i < t.size(); ++i) {
            if (!is_number(t[i])) return false;
            joints.push_back({{"axis", "z"}, {"length", to_f(t[i])}});
        }
        ops = nlohmann::json::array({{{"op", "robot_create"},
                                      {"name", t[1]},
                                      {"joints", joints}}});
        return true;
    }
    if (c == "robot_fk") {
        // robot_fk <robot> <deg...>
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "robot_fk"}, {"robot", t[1]}};
        if (t.size() >= 3) {
            nlohmann::json angles = nlohmann::json::array();
            for (size_t i = 2; i < t.size(); ++i) {
                if (!is_number(t[i])) return false;
                angles.push_back(to_f(t[i]));
            }
            op["angles_deg"] = angles;
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "robot_ik") {
        // robot_ik <robot> <x> <y> <z>
        if (t.size() < 5 || !is_number(t[2]) || !is_number(t[3]) ||
            !is_number(t[4]))
            return false;
        ops = nlohmann::json::array(
            {{{"op", "robot_ik"},
              {"robot", t[1]},
              {"target", nlohmann::json::array(
                             {to_f(t[2]), to_f(t[3]), to_f(t[4])})}}});
        return true;
    }
    if (c == "bim_element") {
        // bim_element <name> <kind> <length> <height> <thickness>
        if (t.size() < 6 || !is_number(t[3]) || !is_number(t[4]) ||
            !is_number(t[5]))
            return false;
        const std::string kind = lower_copy(t[2]);
        nlohmann::json op = {{"op", "bim_element"},
                             {"name", t[1]},
                             {"kind", kind},
                             {"length", to_f(t[3])},
                             {"height", to_f(t[4])},
                             {"thickness", to_f(t[5])},
                             {"width", to_f(t[5])}};
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "bim_report") {
        ops = nlohmann::json::array({{{"op", "bim_report"}}});
        return true;
    }
    if (c == "inspect_deviation") {
        // inspect_deviation <mesh> <reference> [tolerance]
        if (t.size() < 3) return false;
        nlohmann::json op = {{"op", "inspect_deviation"},
                             {"mesh", t[1]},
                             {"reference", t[2]}};
        if (t.size() >= 4 && is_number(t[3])) op["tolerance"] = to_f(t[3]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "measure_query") {
        // measure_query distance x1 y1 z1 x2 y2 z2 |
        // measure_query angle x1 y1 z1 x2 y2 z2 x3 y3 z3 |
        // measure_query area|volume <mesh>
        if (t.size() < 2) return false;
        const std::string kind = lower_copy(t[1]);
        nlohmann::json op = {{"op", "measure_query"}, {"kind", kind}};
        if (kind == "area" || kind == "volume") {
            if (t.size() < 3) return false;
            op["mesh"] = t[2];
        } else if (kind == "distance" || kind == "angle" ||
                   kind == "length") {
            if ((t.size() - 2) % 3 != 0 || t.size() < 8) return false;
            nlohmann::json pts = nlohmann::json::array();
            for (size_t i = 2; i + 2 < t.size(); i += 3) {
                if (!is_number(t[i]) || !is_number(t[i + 1]) ||
                    !is_number(t[i + 2]))
                    return false;
                pts.push_back(nlohmann::json::array(
                    {to_f(t[i]), to_f(t[i + 1]), to_f(t[i + 2])}));
            }
            op["points"] = pts;
        } else {
            return false;
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    // Collaborative agent modelling (beyond v3.0). One verb per
    // op, so the V1 no-verb count stays at its pinned 42.
    // collab_submit needs a structured op batch: the verb carries
    // actor + base and fails at the op level naming the missing
    // batch, like proto_transaction's bare verb — full batches go
    // through JSON.
    if (c == "collab_join" || c == "collab_leave") {
        // collab_join <actor> / collab_leave <actor>
        if (t.size() < 2) return false;
        ops = nlohmann::json::array({{{"op", c}, {"actor", t[1]}}});
        return true;
    }
    if (c == "collab_presence" || c == "collab_replay") {
        ops = nlohmann::json::array({{{"op", c}}});
        return true;
    }
    if (c == "collab_submit") {
        // collab_submit <actor> <base> (batch via JSON)
        nlohmann::json op = {{"op", "collab_submit"}};
        if (t.size() >= 2) op["actor"] = t[1];
        if (t.size() >= 3 && is_number(t[2]))
            op["base"] = static_cast<int>(to_f(t[2]));
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "collab_undo") {
        // collab_undo <actor> [submission]
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "collab_undo"}, {"actor", t[1]}};
        if (t.size() >= 3 && is_number(t[2]))
            op["submission"] = static_cast<int>(to_f(t[2]));
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "collab_log") {
        // collab_log [since] [limit]
        nlohmann::json op = {{"op", "collab_log"}};
        if (t.size() >= 2 && is_number(t[1]))
            op["since"] = static_cast<int>(to_f(t[1]));
        if (t.size() >= 3 && is_number(t[2]))
            op["limit"] = static_cast<int>(to_f(t[2]));
        ops = nlohmann::json::array({op});
        return true;
    }
    // Public asset marketplace (beyond v3.0). One verb per op, so
    // the V1 no-verb count stays at its pinned 42.
    if (c == "market_list") {
        // market_list <seller> <target> <price> [title words...]
        if (t.size() < 4 || !is_number(t[3])) return false;
        std::string title = t[2];
        if (t.size() >= 5) {
            title = t[4];
            for (size_t i = 5; i < t.size(); ++i) title += " " + t[i];
        }
        ops = nlohmann::json::array(
            {{{"op", "market_list"},
              {"seller", t[1]},
              {"target", t[2]},
              {"price", to_f(t[3])},
              {"title", title}}});
        return true;
    }
    if (c == "market_search") {
        // market_search [query words...]
        nlohmann::json op = {{"op", "market_search"}};
        if (t.size() >= 2) {
            std::string q = t[1];
            for (size_t i = 2; i < t.size(); ++i) q += " " + t[i];
            op["query"] = q;
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "market_listing" || c == "market_verify") {
        // market_listing <id> / market_verify <id> [path]
        if (t.size() < 2 || !is_number(t[1])) return false;
        nlohmann::json op = {{"op", c},
                             {"listing", static_cast<int>(to_f(t[1]))}};
        if (c == "market_verify" && t.size() >= 3) op["path"] = t[2];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "market_acquire") {
        // market_acquire <id> <buyer> [path]
        if (t.size() < 3 || !is_number(t[1])) return false;
        nlohmann::json op = {{"op", "market_acquire"},
                             {"listing", static_cast<int>(to_f(t[1]))},
                             {"buyer", t[2]}};
        if (t.size() >= 4) op["path"] = t[3];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "market_delist") {
        // market_delist <id> <seller>
        if (t.size() < 3 || !is_number(t[1])) return false;
        ops = nlohmann::json::array(
            {{{"op", "market_delist"},
              {"listing", static_cast<int>(to_f(t[1]))},
              {"seller", t[2]}}});
        return true;
    }
    if (c == "market_ledger") {
        // market_ledger [actor]
        nlohmann::json op = {{"op", "market_ledger"}};
        if (t.size() >= 2) op["actor"] = t[1];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "texture_import") {
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "texture_import"}, {"path", t[1]}};
        for (size_t i = 2; i < t.size(); ++i) {
            const std::string k = lower_copy(t[i]);
            if (k == "base_color" || k == "metallic_roughness" || k == "normal" ||
                k == "occlusion" || k == "emissive")
                op["slot"] = k;
            else if (k == "hero" || k == "normal" || k == "modular" || k == "small")
                op["role"] = k;
            else if (!op.contains("target"))
                op["target"] = t[i];
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "texture_create") {
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "texture_create"}, {"name", t[1]}};
        if (t.size() >= 3) op["kind"] = lower_copy(t[2]);
        if (t.size() >= 4 && is_number(t[3])) op["size"] = int(to_f(t[3]));
        if (t.size() >= 5 && is_number(t[4])) op["cells"] = int(to_f(t[4]));
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "set_texture") {
        if (t.size() < 4) return false;
        ops = nlohmann::json::array(
            {{{"op", "set_texture"}, {"target", t[1]}, {"slot", lower_copy(t[2])},
              {"texture", t[3]}}});
        return true;
    }
    // Kernel material repairs (v4.5). Forms:
    // `normal_strength Box 0.5` (absolute scale),
    // `normal_strength Box mean 23.5` (solve from the map),
    // `material_merge Hero HeroAlt`, `slot_clear Box emissive`.
    // A leading `material` token addresses a material by name
    // instead of a node: `slot_clear material Hero emissive`.
    if (c == "normal_strength") {
        if (t.size() < 3) return false;
        nlohmann::json op = {{"op", "normal_strength"}};
        size_t i = 1;
        if (lower_copy(t[i]) == "material") {
            if (t.size() < 4) return false;
            op["material"] = t[2];
            i = 3;
        } else {
            op["target"] = t[1];
            i = 2;
        }
        if (lower_copy(t[i]) == "mean") {
            if (i + 1 >= t.size() || !is_number(t[i + 1])) return false;
            op["target_mean_deg"] = to_f(t[i + 1]);
        } else if (is_number(t[i])) {
            op["scale"] = to_f(t[i]);
        } else {
            return false;
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "material_merge") {
        if (t.size() < 3) return false;
        ops = nlohmann::json::array(
            {{{"op", "material_merge"}, {"into", t[1]}, {"from", t[2]}}});
        return true;
    }
    if (c == "slot_clear") {
        if (t.size() < 3) return false;
        nlohmann::json op = {{"op", "slot_clear"}};
        if (lower_copy(t[1]) == "material") {
            if (t.size() < 4) return false;
            op["material"] = t[2];
            op["slot"] = lower_copy(t[3]);
        } else {
            op["target"] = t[1];
            op["slot"] = lower_copy(t[2]);
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    // Lighting verbs (v1.5 Pillar 4). Forms: `light_add spot Key`
    // `light_add point Lamp intensity 2`, `light_set Sun intensity 2`,
    // `light_report`. A bare `light_add` adds a Sun.
    if (c == "light_add") {
        nlohmann::json op = {{"op", "light_add"}};
        size_t i = 1;
        if (i < t.size()) {
            const std::string k = lower_copy(t[i]);
            if (k == "sun" || k == "point" || k == "spot") {
                op["type"] = k;
                ++i;
            }
        }
        if (i < t.size() && !is_number(t[i])) {
            op["name"] = t[i];
            ++i;
        }
        while (i < t.size()) {
            const std::string k = lower_copy(t[i]);
            if ((k == "intensity" || k == "range" || k == "angle") && i + 1 < t.size() &&
                is_number(t[i + 1])) {
                op[k] = to_f(t[i + 1]);
                i += 2;
            } else if (k == "color" && i + 3 < t.size()) {
                Vec3 v;
                if (parse_vec3_tokens(t, i + 1, v)) op["color"] = vecj(v);
                i += 4;
            } else {
                ++i;
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "light_set") {
        if (t.size() < 4) return false;
        nlohmann::json op = {{"op", "light_set"}, {"target", t[1]}};
        const std::string k = lower_copy(t[2]);
        if (k == "intensity" || k == "range" || k == "angle") {
            if (!is_number(t[3])) return false;
            op[k] = to_f(t[3]);
        } else if (k == "color") {
            Vec3 v;
            if (!parse_vec3_tokens(t, 3, v)) return false;
            op["color"] = vecj(v);
        } else if (k == "type") {
            op["type"] = lower_copy(t[3]);
        } else {
            return false;
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "light_report") {
        ops = nlohmann::json::array({nlohmann::json::object({{"op", "light_report"}})});
        return true;
    }
    if (c == "uv_box") {
        nlohmann::json op = {{"op", "uv_box"}};
        if (t.size() >= 2) op["target"] = t[1];
        if (t.size() >= 3 && is_number(t[2])) op["scale"] = to_f(t[2]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "uv_planar") {
        nlohmann::json op = {{"op", "uv_planar"}};
        for (size_t i = 1; i < t.size(); ++i) {
            const std::string k = lower_copy(t[i]);
            if (k == "x" || k == "y" || k == "z") op["axis"] = k;
            else if (is_number(t[i])) op["scale"] = to_f(t[i]);
            else if (!op.contains("target")) op["target"] = t[i];
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "uv_unwrap") {
        // uv_unwrap Ball [seams auto|none] [padding 0.02] — explicit seam
        // lists are JSON-only; the DSL takes a mode or nothing (auto).
        nlohmann::json op = {{"op", "uv_unwrap"}};
        for (size_t i = 1; i < t.size(); ++i) {
            const std::string k = lower_copy(t[i]);
            if (k == "auto" || k == "none") op["seams"] = k;
            else if ((k == "padding" || k == "pad") && i + 1 < t.size())
                op["padding"] = to_f(t[++i]);
            else if (!op.contains("target")) op["target"] = t[i];
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "uv_report") {
        nlohmann::json op = {{"op", "uv_report"}};
        if (t.size() >= 2) op["target"] = t[1];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "texture_bake") {
        // texture_bake Ball [size 256] [source Other] [name T_Baked]
        // [filter nearest|bilinear] [slot base_color]
        nlohmann::json op = {{"op", "texture_bake"}};
        for (size_t i = 1; i < t.size(); ++i) {
            const std::string k = lower_copy(t[i]);
            if (k == "size" && i + 1 < t.size()) op["size"] = to_f(t[++i]);
            else if (k == "source" && i + 1 < t.size()) op["source"] = t[++i];
            else if (k == "name" && i + 1 < t.size()) op["name"] = t[++i];
            else if (k == "filter" && i + 1 < t.size()) op["filter"] = t[++i];
            else if (k == "slot" && i + 1 < t.size()) op["slot"] = t[++i];
            else if (is_number(t[i])) op["size"] = to_f(t[i]);
            else if (!op.contains("target")) op["target"] = t[i];
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "subsurf" || c == "subdivide_surface" || c == "catmull_clark") {
        nlohmann::json op = {{"op", "subsurf"}};
        for (size_t i = 1; i < t.size(); ++i) {
            std::string k = lower_copy(t[i]);
            if ((k == "levels" || k == "level") && i + 1 < t.size())
                op["levels"] = int(to_f(t[++i]));
            else if (is_number(t[i])) op["levels"] = int(to_f(t[i]));
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "wireframe") {
        nlohmann::json op = {{"op", "wireframe"}};
        for (size_t i = 1; i < t.size(); ++i) {
            std::string k = lower_copy(t[i]);
            if ((k == "thickness" || k == "amount") && i + 1 < t.size())
                op["thickness"] = to_f(t[++i]);
            else if (is_number(t[i])) op["thickness"] = to_f(t[i]);
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "shrinkwrap") {
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "shrinkwrap"}, {"target", t[1]}};
        for (size_t i = 2; i < t.size(); ++i) {
            std::string k = lower_copy(t[i]);
            if ((k == "weight" || k == "amount") && i + 1 < t.size())
                op["weight"] = to_f(t[++i]);
            else if (is_number(t[i])) op["weight"] = to_f(t[i]);
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "symmetrize" || c == "mirror_symmetry") {
        std::string ax = "x";
        for (size_t i = 1; i < t.size(); ++i) {
            std::string k = lower_copy(t[i]);
            if (k == "axis" && i + 1 < t.size()) {
                ax = lower_copy(t[++i]);
                break;
            }
            if (k == "x" || k == "y" || k == "z") {
                ax = k;
                break;
            }
        }
        if (ax != "x" && ax != "y" && ax != "z") return false;
        ops = nlohmann::json::array({{{"op", "symmetrize"}, {"axis", ax}}});
        return true;
    }
    if (c == "boundary") {
        ops = nlohmann::json::array({{{"op", "boundary"}}});
        return true;
    }
    if (c == "extrude_individual") {
        nlohmann::json op = {{"op", "extrude_individual"}};
        for (size_t i = 1; i < t.size(); ++i) {
            std::string k = lower_copy(t[i]);
            if ((k == "amount" || k == "distance") && i + 1 < t.size())
                op["amount"] = to_f(t[++i]);
            else if (is_number(t[i])) op["amount"] = to_f(t[i]);
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "rotate_verts" || c == "scale_verts") {
        std::vector<float> vals;
        for (size_t i = 1; i < t.size(); ++i)
            if (is_number(t[i])) vals.push_back(to_f(t[i]));
        if (vals.empty()) return false;
        float a = vals[0];
        float b = vals.size() > 1 ? vals[1] : vals[0];
        float g = vals.size() > 2 ? vals[2] : vals[0];
        nlohmann::json op = {{"op", c}};
        if (c == "scale_verts") op["scale"] = nlohmann::json::array({a, b, g});
        else op["rotation"] = nlohmann::json::array({a, b, g});
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "shear_verts") {
        if (t.size() < 3) return false;
        std::string ax = lower_copy(t[1]);
        if (ax != "x" && ax != "y" && ax != "z") return false;
        nlohmann::json op = {{"op", "shear_verts"}, {"axis", ax}};
        for (size_t i = 2; i < t.size(); ++i) {
            std::string k = lower_copy(t[i]);
            if ((k == "factor" || k == "amount") && i + 1 < t.size())
                op["factor"] = to_f(t[++i]);
            else if (is_number(t[i])) op["factor"] = to_f(t[i]);
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "frame_at" || c == "set_frame") {
        nlohmann::json op = {{"op", "frame_at"}};
        for (size_t i = 1; i < t.size(); ++i) {
            std::string k = lower_copy(t[i]);
            if ((k == "frame" || k == "at") && i + 1 < t.size())
                op["frame"] = int(to_f(t[++i]));
            else if (is_number(t[i])) op["frame"] = int(to_f(t[i]));
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "ik" || c == "ik_two_bone") {
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "ik"}, {"target", t[1]}};
        std::vector<float> vals;
        for (size_t i = 2; i < t.size(); ++i)
            if (is_number(t[i])) vals.push_back(to_f(t[i]));
        if (vals.size() >= 3)
            op["at"] = nlohmann::json::array({vals[0], vals[1], vals[2]});
        else
            return false;
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "decimate") {
        nlohmann::json op = {{"op", "decimate"}};
        for (size_t i = 1; i < t.size(); ++i) {
            std::string k = lower_copy(t[i]);
            if (k == "ratio" && i + 1 < t.size()) op["ratio"] = to_f(t[++i]);
            else if (is_number(t[i])) op["ratio"] = to_f(t[i]);
        }
        if (!op.contains("ratio")) return false;
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "retopo") {
        // retopo Ball [count 500] — rebuild at a target triangle count,
        // with triangle pairing and surface-projected relaxation. The
        // count rides on "count", not "target", because "target" names
        // the mesh when it is a string.
        nlohmann::json op = {{"op", "retopo"}};
        for (size_t i = 1; i < t.size(); ++i) {
            std::string k = lower_copy(t[i]);
            if ((k == "count" || k == "target") && i + 1 < t.size())
                op["count"] = to_f(t[++i]);
            else if (is_number(t[i])) op["count"] = to_f(t[i]);
            else if (!op.contains("target")) op["target"] = t[i];
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "sculpt") {
        // sculpt Ball grab [center 0 0 0] [radius 0.5] [strength 0.1]
        // [direction 0 0 1] — brush is grab, smooth or inflate; a bare
        // number is the strength, a triple after "center" is the centre.
        nlohmann::json op = {{"op", "sculpt"}};
        for (size_t i = 1; i < t.size(); ++i) {
            std::string k = lower_copy(t[i]);
            if (k == "grab" || k == "smooth" || k == "inflate") op["brush"] = k;
            else if (k == "center" && i + 3 < t.size()) {
                Vec3 v;
                if (parse_vec3_tokens(t, i + 1, v)) {
                    op["center"] = vecj(v);
                    i += 3;
                }
            } else if (k == "radius" && i + 1 < t.size()) op["radius"] = to_f(t[++i]);
            else if (k == "strength" && i + 1 < t.size()) op["strength"] = to_f(t[++i]);
            else if (k == "direction" && i + 3 < t.size()) {
                Vec3 v;
                if (parse_vec3_tokens(t, i + 1, v)) {
                    op["direction"] = vecj(v);
                    i += 3;
                }
            } else if (k == "iterations" && i + 1 < t.size())
                op["iterations"] = int(to_f(t[++i]));
            else if (is_number(t[i])) op["strength"] = to_f(t[i]);
            else if (!op.contains("target")) op["target"] = t[i];
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "render_pathtrace") {
        // render_pathtrace out.png [width 320] [height 180] [samples 16]
        // [bounces 4] [seed 0] [exposure 1] [passes diffuse,specular]
        // [depth_far 10] — the path tracer (v2.0 P11 slice 1, passes
        // slice 2). The first bare token is the output path; bare
        // numbers after a key are that key's value.
        nlohmann::json op = {{"op", "render_pathtrace"}};
        for (size_t i = 1; i < t.size(); ++i) {
            std::string k = lower_copy(t[i]);
            if ((k == "width" || k == "height" || k == "samples" || k == "bounces") &&
                i + 1 < t.size())
                op[k] = int(to_f(t[++i]));
            else if (k == "seed" && i + 1 < t.size()) op["seed"] = to_f(t[++i]);
            else if (k == "exposure" && i + 1 < t.size()) op["exposure"] = to_f(t[++i]);
            else if (k == "depth_far" && i + 1 < t.size()) op["depth_far"] = to_f(t[++i]);
            else if (k == "passes" && i + 1 < t.size()) op["passes"] = t[++i];
            else if (!op.contains("path")) op["path"] = t[i];
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    // Render environment + fog (v2.0 P11 slice 2). Forms:
    // `env_set sky [zenith R G B] [horizon R G B] [ground R G B]
    // [intensity 1]`, `env_set texture T [intensity 1]`,
    // `env_set none`, `fog_set density 0.1 [albedo R G B] [g 0]`.
    // A bare `fog_set` with no density clears the fog.
    if (c == "env_set") {
        nlohmann::json op = {{"op", "env_set"}};
        size_t i = 1;
        if (i < t.size()) {
            const std::string m = lower_copy(t[i]);
            if (m == "sky" || m == "texture" || m == "none") {
                op["mode"] = m;
                ++i;
            }
        }
        while (i < t.size()) {
            const std::string k = lower_copy(t[i]);
            if (k == "intensity" && i + 1 < t.size() && is_number(t[i + 1])) {
                op[k] = to_f(t[i + 1]);
                i += 2;
            } else if ((k == "zenith" || k == "horizon" || k == "ground") && i + 3 < t.size()) {
                Vec3 v;
                if (parse_vec3_tokens(t, i + 1, v)) op[k] = vecj(v);
                i += 4;
            } else if (!op.contains("texture") && !is_number(t[i])) {
                op["texture"] = t[i];
                ++i;
            } else {
                ++i;
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "fog_set") {
        nlohmann::json op = {{"op", "fog_set"}};
        for (size_t i = 1; i < t.size(); ++i) {
            const std::string k = lower_copy(t[i]);
            if ((k == "density" || k == "g") && i + 1 < t.size() && is_number(t[i + 1])) {
                op[k] = to_f(t[i + 1]);
                i += 1;
            } else if (k == "albedo" && i + 3 < t.size()) {
                Vec3 v;
                if (parse_vec3_tokens(t, i + 1, v)) op[k] = vecj(v);
                i += 3;
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    // render_compose / render_denoise / light_bake (v2.0 P11 slice 2).
    // Forms: `render_compose out.png diffuse d.png specular s.png`,
    // `render_denoise in.png [out.png] [radius 2]`, `light_bake Ball
    // [size 256] [name T_LightBaked] [path bake.png]`.
    if (c == "render_compose") {
        nlohmann::json op = {{"op", "render_compose"}};
        for (size_t i = 1; i < t.size(); ++i) {
            const std::string k = lower_copy(t[i]);
            if ((k == "diffuse" || k == "specular" || k == "emission") && i + 1 < t.size()) {
                op[k] = t[i + 1];
                i += 1;
            } else if (!op.contains("path")) {
                op["path"] = t[i];
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "render_denoise") {
        nlohmann::json op = {{"op", "render_denoise"}};
        for (size_t i = 1; i < t.size(); ++i) {
            const std::string k = lower_copy(t[i]);
            if ((k == "radius" || k == "sigma_space" || k == "sigma_color") && i + 1 < t.size() &&
                is_number(t[i + 1])) {
                op[k] = to_f(t[i + 1]);
                i += 1;
            } else if (!op.contains("path")) {
                op["path"] = t[i];
            } else if (!op.contains("out")) {
                op["out"] = t[i];
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "light_bake") {
        nlohmann::json op = {{"op", "light_bake"}};
        for (size_t i = 1; i < t.size(); ++i) {
            const std::string k = lower_copy(t[i]);
            if (k == "size" && i + 1 < t.size() && is_number(t[i + 1])) {
                op[k] = to_f(t[i + 1]);
                i += 1;
            } else if ((k == "name" || k == "path") && i + 1 < t.size()) {
                op[k] = t[i + 1];
                i += 1;
            } else if (!op.contains("target")) {
                op["target"] = t[i];
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "recalc_normals" || c == "recalc" || c == "fix_normals") {
        ops = nlohmann::json::array({{{"op", "recalc_normals"}}});
        return true;
    }
    if (c == "separate_parts" || c == "separate_loose") {
        ops = nlohmann::json::array({{{"op", "separate_parts"}}});
        return true;
    }
    if (c == "import" || c == "import_gltf" || c == "open_gltf") {
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "import"}, {"path", t[1]}};
        for (size_t i = 2; i < t.size(); ++i)
            if (lower_copy(t[i]) == "replace") op["replace"] = true;
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "create" || c == "add" || c == "mk") {
        if (t.size() < 2) return false;
        std::string primtok = lower_copy(t[1]);
        PrimType dummy;
        if (!parse_prim(primtok, dummy) && primtok != "camera" && primtok != "light" &&
            primtok != "sun" && primtok != "point" && primtok != "spot" && primtok != "empty")
            return false;
        nlohmann::json op = {{"op", "create"}, {"primitive", primtok}};
        size_t i = 2;
        if (i < t.size() && !is_number(t[i]) && lower_copy(t[i]) != "size") {
            op["name"] = t[i];
            ++i;
        }
        Vec3 v;
        while (i < t.size()) {
            std::string k = lower_copy(t[i]);
            if ((k == "at" || k == "pos" || k == "position") && parse_vec3_tokens(t, i + 1, v)) {
                op["translation"] = vecj(v);
                i += 4;
            } else if (k == "size" && parse_vec3_tokens(t, i + 1, v)) {
                op["size"] = vecj(v);
                i += 4;
            } else if ((k == "rot" || k == "rotation") && parse_vec3_tokens(t, i + 1, v)) {
                op["rotation"] = vecj(v);
                i += 4;
            } else if (k == "color" || k == "albedo") {
                Vec3 col;
                if (i + 1 < t.size() && named_color(t[i + 1], col)) {
                    op["albedo"] = vecj(col);
                    i += 2;
                } else if (parse_vec3_tokens(t, i + 1, col)) {
                    op["albedo"] = vecj(col);
                    i += 4;
                } else
                    ++i;
            } else if (parse_vec3_tokens(t, i, v) && !op.contains("translation")) {
                op["translation"] = vecj(v);
                i += 3;
            } else
                ++i;
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if ((c == "delete" || c == "rm" || c == "remove") && t.size() >= 2 &&
        (lower_copy(t[1]) == "faces" || lower_copy(t[1]) == "face")) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "delete_faces";
        if (t.size() >= 3) op["region"] = lower_copy(t[2]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "delete" || c == "rm" || c == "remove") {
        ops = nlohmann::json::array({{{"op", "delete"}, {"target", rest_name(1)}}});
        return t.size() >= 2;
    }
    if (c == "mode" && t.size() >= 2) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "mode";
        op["mode"] = lower_copy(t[1]);
        ops = nlohmann::json::array({op});
        return true;
    }
    auto is_region = [](const std::string& r) {
        return r == "top" || r == "bottom" || r == "left" || r == "right" || r == "front" ||
               r == "back" || r == "up" || r == "down" || r == "all" || r == "+x" || r == "-x" ||
               r == "+y" || r == "-y" || r == "+z" || r == "-z";
    };
    if (c == "extrude") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "extrude";
        for (size_t i = 1; i < t.size(); ++i) {
            std::string k = lower_copy(t[i]);
            if (is_region(k)) op["region"] = k;
            else if (is_number(t[i])) op["amount"] = to_f(t[i]);
            else if (k != "by" && k != "the" && k != "of" && k != "face" && k != "faces") return false;
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "inset") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "inset";
        for (size_t i = 1; i < t.size(); ++i) {
            std::string k = lower_copy(t[i]);
            if (is_region(k)) op["region"] = k;
            else if (is_number(t[i])) op["amount"] = to_f(t[i]);
            else if (k != "by" && k != "the" && k != "of" && k != "face" && k != "faces") return false;
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if ((c == "duplicate" || c == "dup") && t.size() >= 2 &&
        (lower_copy(t[1]) == "faces" || lower_copy(t[1]) == "face")) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "duplicate_faces";
        for (size_t i = 2; i < t.size(); ++i) {
            if (is_number(t[i])) op["amount"] = to_f(t[i]);
            else if (is_region(lower_copy(t[i]))) op["region"] = lower_copy(t[i]);
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "duplicate" || c == "dup" || c == "copy") {
        ops = nlohmann::json::array({{{"op", "duplicate"}, {"target", rest_name(1)}}});
        return t.size() >= 2;
    }
    if (c == "rename") {
        if (t.size() < 3) return false;
        ops = nlohmann::json::array({{{"op", "rename"}, {"target", t[1]}, {"to", t[2]}}});
        return true;
    }
    if (c == "loopcut" || c == "loop-cut" || (c == "loop" && t.size() >= 2 && lower_copy(t[1]) == "cut")) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "loop_cut";
        size_t i = (c == "loop") ? 2 : 1;
        for (; i < t.size(); ++i) {
            std::string k = lower_copy(t[i]);
            if (k == "x" || k == "y" || k == "z" || k == "vertical" || k == "horizontal") op["axis"] = k;
            else if (is_region(k)) op["region"] = k;
            else if (is_number(t[i])) op["cuts"] = int(to_f(t[i]));
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "bevel") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "bevel";
        for (size_t i = 1; i < t.size(); ++i) {
            std::string k = lower_copy(t[i]);
            if (is_region(k)) op["region"] = k;
            else if (is_number(t[i])) op["amount"] = to_f(t[i]);
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "subdivide" || c == "subdiv") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "subdivide";
        for (size_t i = 1; i < t.size(); ++i) {
            std::string k = lower_copy(t[i]);
            if (is_region(k)) op["region"] = k;
            else if (is_number(t[i])) op["cuts"] = int(to_f(t[i]));
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "merge") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "merge";
        for (size_t i = 1; i < t.size(); ++i) {
            std::string k = lower_copy(t[i]);
            if (is_region(k)) op["region"] = k;
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "fill") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "fill";
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "mirror") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "mirror";
        for (size_t i = 1; i < t.size(); ++i) {
            std::string k = lower_copy(t[i]);
            if (k == "x" || k == "y" || k == "z" || k == "+x" || k == "+y" || k == "+z") op["axis"] = k;
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "solidify" || c == "thicken" || c == "shell") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "solidify";
        for (size_t i = 1; i < t.size(); ++i)
            if (is_number(t[i])) op["thickness"] = to_f(t[i]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "array") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "array";
        Vec3 off;
        for (size_t i = 1; i < t.size(); ++i) {
            std::string k = lower_copy(t[i]);
            if (k == "x" || k == "y" || k == "z") op["axis"] = k;
            else if (parse_vec3_tokens(t, i, off)) {
                op["offset"] = vecj(off);
                i += 2;
            } else if (is_number(t[i])) {
                if (!op.contains("count")) op["count"] = int(to_f(t[i]));
                else op["spacing"] = to_f(t[i]);
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "spin") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "spin";
        for (size_t i = 1; i < t.size(); ++i) {
            std::string k = lower_copy(t[i]);
            if (k == "x" || k == "y" || k == "z") op["axis"] = k;
            else if (is_number(t[i])) {
                if (!op.contains("steps")) op["steps"] = int(to_f(t[i]));
                else op["angle"] = to_f(t[i]);
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "bridge") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "bridge";
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "join") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "join";
        if (t.size() >= 3) {
            op["target"] = t[1];
            op["other"] = t[2];
        } else if (t.size() >= 2)
            op["other"] = t[1];
        ops = nlohmann::json::array({op});
        return t.size() >= 2;
    }
    if (c == "ground" || (c == "to" && t.size() >= 2 && lower_copy(t[1]) == "ground")) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "ground";
        if (c == "ground" && t.size() >= 2 && !is_number(t[1])) op["target"] = t[1];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "origin") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "origin";
        if (t.size() >= 2 && lower_copy(t[1]) != "to" && lower_copy(t[1]) != "geometry")
            op["target"] = t[1];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "triangulate" || c == "tris") {
        ops = nlohmann::json::array({nlohmann::json::object({{"op", "triangulate"}})});
        return true;
    }
    if (c == "poke") {
        ops = nlohmann::json::array({nlohmann::json::object({{"op", "poke"}})});
        return true;
    }
    if (c == "flip") {
        ops = nlohmann::json::array({nlohmann::json::object({{"op", "flip"}})});
        return true;
    }
    if (c == "dissolve") {
        ops = nlohmann::json::array({nlohmann::json::object({{"op", "dissolve"}})});
        return true;
    }
    if (c == "separate") {
        ops = nlohmann::json::array({nlohmann::json::object({{"op", "separate"}})});
        return true;
    }
    if (c == "weld") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "weld";
        for (size_t i = 1; i < t.size(); ++i)
            if (is_number(t[i])) op["distance"] = to_f(t[i]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "smooth") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "smooth";
        for (size_t i = 1; i < t.size(); ++i)
            if (is_number(t[i])) {
                if (!op.contains("factor")) op["factor"] = to_f(t[i]);
                else op["iters"] = int(to_f(t[i]));
            }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "push") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "push";
        for (size_t i = 1; i < t.size(); ++i)
            if (is_number(t[i])) op["amount"] = to_f(t[i]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "sphere" || (c == "to" && t.size() >= 2 && lower_copy(t[1]) == "sphere")) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "sphere";
        for (size_t i = 1; i < t.size(); ++i)
            if (is_number(t[i])) op["factor"] = to_f(t[i]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "flatten") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "flatten";
        for (size_t i = 1; i < t.size(); ++i) {
            std::string k = lower_copy(t[i]);
            if (k == "x" || k == "y" || k == "z") op["axis"] = k;
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "randomize") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "randomize";
        for (size_t i = 1; i < t.size(); ++i)
            if (is_number(t[i])) op["amount"] = to_f(t[i]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "apply") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "apply";
        if (t.size() >= 2) op["target"] = t[1];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "bisect") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "bisect";
        for (size_t i = 1; i < t.size(); ++i) {
            std::string k = lower_copy(t[i]);
            if (k == "x" || k == "y" || k == "z") op["axis"] = k;
            else if (is_number(t[i])) op["distance"] = to_f(t[i]);
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "snap") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "snap";
        for (size_t i = 1; i < t.size(); ++i)
            if (is_number(t[i])) op["grid"] = to_f(t[i]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "split") {
        ops = nlohmann::json::array({nlohmann::json::object({{"op", "split"}})});
        return true;
    }
    if (c == "connect") {
        ops = nlohmann::json::array({nlohmann::json::object({{"op", "connect"}})});
        return true;
    }
    if (c == "grow") {
        ops = nlohmann::json::array({nlohmann::json::object({{"op", "grow"}})});
        return true;
    }
    if (c == "invert") {
        ops = nlohmann::json::array({nlohmann::json::object({{"op", "invert"}})});
        return true;
    }
    if (c == "linked") {
        ops = nlohmann::json::array({nlohmann::json::object({{"op", "linked"}})});
        return true;
    }
    if (c == "rig") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "rig";
        op["kind"] = t.size() >= 2 ? lower_copy(t[1]) : "biped";
        if (t.size() >= 3) op["pose"] = lower_copy(t[2]);
        if (t.size() >= 2 && (lower_copy(t[1]) == "tpose" || lower_copy(t[1]) == "apose")) {
            op["kind"] = "biped";
            op["pose"] = lower_copy(t[1]);
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "bind") {
        ops = nlohmann::json::array({nlohmann::json::object({{"op", "bind"}})});
        return true;
    }
    if (c == "control_rig") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "control_rig";
        if (t.size() >= 2) op["mode"] = lower_copy(t[1]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "control_drive") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "control_drive";
        size_t i = 1;
        if (t.size() >= 2 && !is_number(t[1])) {
            op["control"] = t[1];
            i = 2;
        }
        Vec3 v;
        if (parse_vec3_tokens(t, i, v)) op["translation"] = vecj(v);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "constraint_add") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "constraint_add";
        if (t.size() >= 2) op["type"] = lower_copy(t[1]);
        if (t.size() >= 3) op["target"] = t[2];
        if (t.size() >= 4) op["source"] = t[3];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "constraint_apply") {
        ops = nlohmann::json::array({nlohmann::json::object({{"op", "constraint_apply"}})});
        return true;
    }
    if (c == "foot_plant") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "foot_plant";
        if (t.size() >= 2 && !is_number(t[1])) op["target"] = t[1];
        for (size_t i = 1; i < t.size(); ++i)
            if (is_number(t[i])) op["ground"] = to_f(t[i]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "weight_cleanup") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "weight_cleanup";
        if (t.size() >= 2 && !is_number(t[1])) op["mode"] = lower_copy(t[1]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "mocap_import") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "mocap_import";
        if (t.size() >= 2) op["path"] = t[1];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "rig_check") {
        ops = nlohmann::json::array({nlohmann::json::object({{"op", "rig_check"}})});
        return true;
    }
    if (c == "pose") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "pose";
        Vec3 v;
        if (t.size() >= 2 && !is_number(t[1])) op["target"] = t[1];
        size_t i = op.contains("target") ? 2 : 1;
        if (parse_vec3_tokens(t, i, v)) op["rotation"] = vecj(v);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "rest") {
        ops = nlohmann::json::array({nlohmann::json::object({{"op", "rest"}})});
        return true;
    }
    if (c == "shape") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "shape";
        if (t.size() >= 2 && !is_number(t[1])) op["name"] = t[1];
        for (size_t i = 1; i < t.size(); ++i)
            if (is_number(t[i])) op["value"] = to_f(t[i]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "lod") {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "lod";
        if (t.size() >= 2 && is_number(t[1])) op["level"] = int(to_f(t[1]));
        if (t.size() >= 3 && is_number(t[2])) op["levels"] = int(to_f(t[2]));
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "describe") {
        ops = nlohmann::json::array({nlohmann::json::object({{"op", "describe"}})});
        return true;
    }
    if (c == "select" && t.size() >= 2 && lower_copy(t[1]) == "linked") {
        ops = nlohmann::json::array({nlohmann::json::object({{"op", "linked"}})});
        return true;
    }
    if (c == "select" && t.size() >= 3 && lower_copy(t[1]) == "faces" && lower_copy(t[2]) == "more") {
        ops = nlohmann::json::array({nlohmann::json::object({{"op", "grow"}})});
        return true;
    }
    if (c == "select" && t.size() >= 2 &&
        (lower_copy(t[1]) == "verts" || lower_copy(t[1]) == "vert" || lower_copy(t[1]) == "vertices" ||
         lower_copy(t[1]) == "vertex")) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "select_verts";
        if (t.size() >= 3 && !is_number(t[2])) op["region"] = lower_copy(t[2]);
        else {
            nlohmann::json vs = nlohmann::json::array();
            for (size_t i = 2; i < t.size(); ++i)
                if (is_number(t[i])) vs.push_back(int(to_f(t[i])));
            if (!vs.empty()) op["verts"] = vs;
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "select" && t.size() >= 2 &&
        (lower_copy(t[1]) == "edges" || lower_copy(t[1]) == "edge")) {
        nlohmann::json op = nlohmann::json::object();
        std::string third = t.size() >= 3 ? lower_copy(t[2]) : "";
        if (third == "loop") {
            op["op"] = "select_edge_loop";
            if (t.size() >= 4) {
                if (is_region(lower_copy(t[3]))) op["region"] = lower_copy(t[3]);
                else op["axis"] = t[3];
            }
        } else if (third == "ring") {
            op["op"] = "select_edge_ring";
            if (t.size() >= 4) op["axis"] = t[3];
        } else {
            op["op"] = "select_edges";
            if (t.size() >= 3 && is_region(third)) op["region"] = third;
            else if (t.size() >= 3) op["axis"] = third;
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "select" && t.size() >= 2 && (lower_copy(t[1]) == "faces" || lower_copy(t[1]) == "face")) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "select_faces";
        if (t.size() >= 3 && !is_number(t[2])) op["region"] = lower_copy(t[2]);
        else {
            nlohmann::json fs = nlohmann::json::array();
            for (size_t i = 2; i < t.size(); ++i)
                if (is_number(t[i])) fs.push_back(int(to_f(t[i])));
            op["faces"] = fs;
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "select") {
        ops = nlohmann::json::array({{{"op", "select"}, {"target", rest_name(1)}}});
        return t.size() >= 2;
    }
    if (c == "move" || c == "pos") {
        Vec3 v;
        if (t.size() >= 5 && parse_vec3_tokens(t, 2, v)) {
            ops = nlohmann::json::array({{{"op", "move"}, {"target", t[1]}, {"translation", vecj(v)}}});
            return true;
        }
        return false;
    }
    if (c == "translate" || c == "shift" || c == "grab") {
        Vec3 v;
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "translate";
        if (t.size() >= 5 && !is_number(t[1]) && parse_vec3_tokens(t, 2, v)) {
            op["target"] = t[1];
            op["delta"] = vecj(v);
            ops = nlohmann::json::array({op});
            return true;
        }
        size_t i = 1;
        if (i < t.size() && (lower_copy(t[i]) == "verts" || lower_copy(t[i]) == "vertices")) ++i;
        if (parse_vec3_tokens(t, i, v)) {
            op["delta"] = vecj(v);
            ops = nlohmann::json::array({op});
            return true;
        }
        return false;
    }
    if (c == "rotate") {
        Vec3 v;
        if (t.size() >= 5 && parse_vec3_tokens(t, 2, v)) {
            ops = nlohmann::json::array({{{"op", "rotate"}, {"target", t[1]}, {"rotation", vecj(v)}}});
            return true;
        }
        return false;
    }
    if (c == "scale") {
        Vec3 v;
        if (t.size() >= 5 && parse_vec3_tokens(t, 2, v)) {
            ops = nlohmann::json::array({{{"op", "scale"}, {"target", t[1]}, {"scale", vecj(v)}}});
            return true;
        }
        if (t.size() == 3 && is_number(t[2])) {
            float f = to_f(t[2]);
            ops = nlohmann::json::array({{{"op", "scale"}, {"target", t[1]}, {"scale", vecj({f, f, f})}}});
            return true;
        }
        return false;
    }
    if (c == "color" || c == "paint" || c == "material") {
        if (t.size() < 3) return false;
        nlohmann::json op = {{"op", "color"}, {"target", t[1]}};
        Vec3 col;
        if (named_color(t[2], col)) op["albedo"] = vecj(col);
        else {
            Vec3 v;
            if (!parse_vec3_tokens(t, 2, v)) return false;
            op["albedo"] = vecj(v);
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "roughness" && t.size() >= 3) {
        ops = nlohmann::json::array({{{"op", "color"}, {"target", t[1]}, {"roughness", to_f(t[2])}}});
        return true;
    }
    if (c == "metallic" && t.size() >= 3) {
        ops = nlohmann::json::array({{{"op", "color"}, {"target", t[1]}, {"metallic", to_f(t[2])}}});
        return true;
    }
    if (c == "parent" && t.size() >= 3) {
        ops = nlohmann::json::array({{{"op", "parent"}, {"target", t[1]}, {"parent", t[2]}}});
        return true;
    }
    if (c == "lookat" || c == "camera") {
        Vec3 eye, center;
        if (t.size() >= 7 && parse_vec3_tokens(t, 1, eye) && parse_vec3_tokens(t, 4, center)) {
            ops = nlohmann::json::array({{{"op", "lookat"}, {"eye", vecj(eye)}, {"center", vecj(center)}}});
            return true;
        }
        if (c == "camera" && t.size() >= 2) {
            ops = nlohmann::json::array({{{"op", "create"}, {"primitive", "camera"}, {"name", t[1]}}});
            return true;
        }
        return false;
    }
    if (c == "frame" || c == "focus") {
        // frame / frame <name> / frame <name> top
        nlohmann::json op = {{"op", "frame"}};
        if (t.size() >= 2 && t[1] != "all" && t[1] != "scene") op["target"] = t[1];
        if (t.size() >= 3) op["axis"] = t.back();
        ops = nlohmann::json::array({op});
        return true;
    }
    // Intent compilation, Family A (v3.0 P13 slice 1). Free-text verbs:
    // the remaining tokens are joined as the brief, so
    // `intent_compile a red cube next to a blue sphere` is one op.
    // The brief language is a documented grammar (shapes, sizes,
    // colours, finishes, counts, placement, styles, negatives), not
    // free-form English — words outside it become blocking questions
    // instead of guessed geometry.
    auto brief_from = [&](size_t from) {
        std::string b;
        for (size_t i = from; i < t.size(); ++i) {
            if (!b.empty()) b += " ";
            b += t[i];
        }
        return b;
    };
    auto brief_op = [&](const char* name, bool required) -> bool {
        std::string b = brief_from(1);
        if (required && b.empty()) return false;
        nlohmann::json op = {{"op", name}};
        if (!b.empty()) op["brief"] = b;
        ops = nlohmann::json::array({op});
        return true;
    };
    if (c == "intent_compile") return brief_op("intent_compile", true);
    if (c == "intent_clarify") return brief_op("intent_clarify", false);
    if (c == "intent_conformance") return brief_op("intent_conformance", false);
    if (c == "intent_deviate") return brief_op("intent_deviate", false);
    if (c == "intent_infer_params") return brief_op("intent_infer_params", true);
    if (c == "intent_negatives") return brief_op("intent_negatives", false);
    if (c == "intent_to_tests") return brief_op("intent_to_tests", false);
    if (c == "intent_from_doc") {
        std::string d = brief_from(1);
        if (d.empty()) return false;
        ops = nlohmann::json::array({{{"op", "intent_from_doc"}, {"doc", d}}});
        return true;
    }
    if (c == "intent_completeness") return brief_op("intent_completeness", false);
    if (c == "intent_assumptions") return brief_op("intent_assumptions", false);
    if (c == "intent_decompose") return brief_op("intent_decompose", false);
    if (c == "intent_ambiguity_report" || c == "intent_ambiguity")
        return brief_op("intent_ambiguity_report", false);
    if (c == "intent_multimodal") {
        // `intent_multimodal <text...> [image NAME] [mesh NAME] [sketch NAME]`
        nlohmann::json op = {{"op", "intent_multimodal"}};
        std::string text;
        for (size_t i = 1; i < t.size(); ++i) {
            const std::string k = lower_copy(t[i]);
            if ((k == "image" || k == "mesh" || k == "sketch") && i + 1 < t.size()) {
                op[k] = t[i + 1];
                ++i;
            } else {
                if (!text.empty()) text += " ";
                text += t[i];
            }
        }
        if (!text.empty()) op["text"] = text;
        if (text.empty() && !op.contains("image") && !op.contains("mesh") &&
            !op.contains("sketch"))
            return false;
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "intent_spec_diff") {
        // Two briefs separated by `|` or `::`:
        // `intent_spec_diff a red cube | a blue cube`
        size_t sep = std::string::npos;
        for (size_t i = 1; i < t.size(); ++i)
            if (t[i] == "|" || t[i] == "::") sep = i;
        if (sep == std::string::npos || sep == 1 || sep + 1 >= t.size()) return false;
        std::string a, b;
        for (size_t i = 1; i < sep; ++i) {
            if (!a.empty()) a += " ";
            a += t[i];
        }
        for (size_t i = sep + 1; i < t.size(); ++i) {
            if (!b.empty()) b += " ";
            b += t[i];
        }
        ops = nlohmann::json::array(
            {{{"op", "intent_spec_diff"}, {"brief_a", a}, {"brief_b", b}}});
        return true;
    }
    if (c == "intent_expand_set") {
        std::string theme = brief_from(1);
        if (theme.empty()) return false;
        ops = nlohmann::json::array({{{"op", "intent_expand_set"}, {"theme", theme}}});
        return true;
    }
    if (c == "intent_style_lock") {
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "intent_style_lock"}};
        const std::string second = lower_copy(t[1]);
        if (second == "medieval" || second == "modern" || second == "rustic" ||
            second == "industrial" || second == "futuristic" || second == "minimal") {
            op["style"] = second;
            ops = nlohmann::json::array({op});
            return true;
        }
        // Custom lock: `intent_style_lock palette red blue roughness 0.2 0.6
        // metallic 0 0.1 banned cylinder` — keywords take the values that
        // follow until the next keyword.
        for (size_t i = 1; i < t.size(); ++i) {
            const std::string k = lower_copy(t[i]);
            if (k == "palette" || k == "banned") {
                nlohmann::json arr = nlohmann::json::array();
                while (i + 1 < t.size()) {
                    const std::string v = lower_copy(t[i + 1]);
                    if (v == "palette" || v == "banned" || v == "roughness" ||
                        v == "metallic" || v == "name")
                        break;
                    arr.push_back(t[i + 1]);
                    ++i;
                }
                op[k] = arr;
            } else if ((k == "roughness" || k == "metallic") && i + 2 < t.size() &&
                       is_number(t[i + 1]) && is_number(t[i + 2])) {
                op[k] = nlohmann::json::array({to_f(t[i + 1]), to_f(t[i + 2])});
                i += 2;
            } else if (k == "name" && i + 1 < t.size()) {
                op["name"] = t[i + 1];
                ++i;
            } else {
                return false;
            }
        }
        if (!op.contains("palette") && !op.contains("roughness") && !op.contains("metallic") &&
            !op.contains("banned"))
            return false;
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "p13_list") {
        nlohmann::json op = {{"op", "p13_list"}};
        for (size_t i = 1; i < t.size(); ++i) {
            const std::string k = lower_copy(t[i]);
            if (k == "family" && i + 1 < t.size()) {
                op["family"] = t[i + 1];
                ++i;
            } else if (k == "status" && i + 1 < t.size()) {
                op["status"] = t[i + 1];
                ++i;
            } else if (k == "novel") {
                op["novel"] = true;
            } else if (k == "parity") {
                op["parity"] = true;
            } else {
                return false;
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "p13_status") {
        ops = nlohmann::json::array({{{"op", "p13_status"}}});
        return true;
    }
    // Self-verification, Family B (v3.0 P13 slice 2). Plain verbs; the
    // ones that need structured input take it as trailing tokens.
    auto verify_noargs = [&](const char* name) -> bool {
        ops = nlohmann::json::array({{{"op", name}}});
        return true;
    };
    if (c == "verify_render_critique") {
        nlohmann::json op = {{"op", "verify_render_critique"}};
        for (size_t i = 1; i < t.size(); ++i) {
            if (lower_copy(t[i]) == "max_rounds" && i + 1 < t.size()) {
                try {
                    op["max_rounds"] = std::stoi(t[i + 1]);
                } catch (...) {
                    return false;
                }
                ++i;
            } else {
                return false;
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "verify_silhouette") return verify_noargs("verify_silhouette");
    if (c == "verify_proportion") return verify_noargs("verify_proportion");
    if (c == "verify_conform") return verify_noargs("verify_conform");
    if (c == "verify_multi_view") return verify_noargs("verify_multi_view");
    if (c == "verify_topology_health") return verify_noargs("verify_topology_health");
    if (c == "verify_repair_plan") return verify_noargs("verify_repair_plan");
    if (c == "verify_adversarial") return verify_noargs("verify_adversarial");
    if (c == "verify_confidence") return verify_noargs("verify_confidence");
    if (c == "verify_uncertainty") return verify_noargs("verify_uncertainty");
    if (c == "verify_hallucination_guard") {
        // `verify_hallucination_guard create color` claims those ops
        // were applied; each trailing token is one claimed op name.
        if (t.size() < 2) return false;
        nlohmann::json claimed = nlohmann::json::array();
        for (size_t i = 1; i < t.size(); ++i) claimed.push_back({{"op", t[i]}});
        ops = nlohmann::json::array(
            {{{"op", "verify_hallucination_guard"}, {"claimed", std::move(claimed)}}});
        return true;
    }
    if (c == "verify_convergence") {
        // `verify_convergence 0.9 0.92 0.93` — the measured score series.
        if (t.size() < 3) return false;
        nlohmann::json scores = nlohmann::json::array();
        for (size_t i = 1; i < t.size(); ++i) {
            try {
                scores.push_back(std::stod(t[i]));
            } catch (...) {
                return false;
            }
        }
        ops = nlohmann::json::array(
            {{{"op", "verify_convergence"}, {"scores", std::move(scores)}}});
        return true;
    }
    if (c == "verify_contact_sheet") {
        if (t.size() < 2) return false;
        ops = nlohmann::json::array(
            {{{"op", "verify_contact_sheet"}, {"path", t[1]}}});
        return true;
    }
    if (c == "verify_material_critique") return verify_noargs("verify_material_critique");
    if (c == "verify_render_classify") return verify_noargs("verify_render_classify");
    if (c == "verify_oracle_synth") {
        if (t.size() < 2) return false;
        ops = nlohmann::json::array(
            {{{"op", "verify_oracle_synth"}, {"type", t[1]}}});
        return true;
    }
    if (c == "verify_evidence") {
        if (t.size() < 2) return false;
        ops = nlohmann::json::array({{{"op", "verify_evidence"}, {"dir", t[1]}}});
        return true;
    }
    if (c == "verify_self_diff") {
        if (t.size() < 2) return false;
        ops = nlohmann::json::array(
            {{{"op", "verify_self_diff"}, {"baseline", t[1]}}});
        return true;
    }
    if (c == "verify_regression_gate") {
        if (t.size() < 2) return false;
        ops = nlohmann::json::array(
            {{{"op", "verify_regression_gate"}, {"baseline", t[1]}}});
        return true;
    }
    if (c == "verify_spec_oracle_run") return verify_noargs("verify_spec_oracle_run");
    // Provenance and determinism, Family C (v3.0 P13 slice 3). Plain
    // verbs; the ones that need structured input take it as trailing
    // tokens. `prov_seed 42` sets the generation seed; bare `prov_seed`
    // reports it.
    auto prov_noargs = [&](const char* name) -> bool {
        ops = nlohmann::json::array({{{"op", name}}});
        return true;
    };
    if (c == "prov_seed") {
        if (t.size() < 2) return prov_noargs("prov_seed");
        try {
            ops = nlohmann::json::array(
                {{{"op", "prov_seed"}, {"seed", std::stoull(t[1])}}});
        } catch (...) {
            return false;
        }
        return true;
    }
    if (c == "prov_recipe") {
        if (t.size() >= 2 && lower_copy(t[1]) == "embed") {
            ops = nlohmann::json::array(
                {{{"op", "prov_recipe"}, {"embed", true}}});
            return true;
        }
        return prov_noargs("prov_recipe");
    }
    if (c == "prov_replay") {
        if (t.size() < 2) return prov_noargs("prov_replay");
        ops = nlohmann::json::array({{{"op", "prov_replay"}, {"path", t[1]}}});
        return true;
    }
    if (c == "prov_stamp") {
        if (t.size() >= 2 && lower_copy(t[1]) == "store") {
            ops = nlohmann::json::array(
                {{{"op", "prov_stamp"}, {"store", true}}});
            return true;
        }
        return prov_noargs("prov_stamp");
    }
    if (c == "prov_environment") return prov_noargs("prov_environment");
    if (c == "prov_rng_isolation") {
        if (t.size() < 2) return false;
        nlohmann::json op = {{"op", "prov_rng_isolation"}, {"stream", t[1]}};
        for (size_t i = 2; i + 1 < t.size(); i += 2) {
            try {
                if (lower_copy(t[i]) == "count") op["count"] = std::stoi(t[i + 1]);
                else if (lower_copy(t[i]) == "offset") op["offset"] = std::stoi(t[i + 1]);
            } catch (...) {
                return false;
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "prov_determinism_check") {
        if (t.size() >= 3) {
            ops = nlohmann::json::array(
                {{{"op", "prov_determinism_check"}, {"a", t[1]}, {"b", t[2]}}});
            return true;
        }
        if (t.size() >= 2 && lower_copy(t[1]) == "build") {
            ops = nlohmann::json::array(
                {{{"op", "prov_determinism_check"}, {"build", true}}});
            return true;
        }
        return false;
    }
    if (c == "prov_cross_machine") return prov_noargs("prov_cross_machine");
    if (c == "prov_vertex_lineage") return prov_noargs("prov_vertex_lineage");
    if (c == "prov_scene_graph_lineage") return prov_noargs("prov_scene_graph_lineage");
    if (c == "prov_change_journal") return prov_noargs("prov_change_journal");
    if (c == "prov_rebuild_verify") {
        if (t.size() < 2) return prov_noargs("prov_rebuild_verify");
        ops = nlohmann::json::array(
            {{{"op", "prov_rebuild_verify"}, {"path", t[1]}}});
        return true;
    }
    if (c == "prov_tamper_detect") {
        if (t.size() >= 2 && lower_copy(t[1]) == "store") {
            ops = nlohmann::json::array(
                {{{"op", "prov_tamper_detect"}, {"store", true}}});
            return true;
        }
        return prov_noargs("prov_tamper_detect");
    }
    if (c == "prov_lineage_through_edit") {
        if (t.size() < 2) return false;
        ops = nlohmann::json::array(
            {{{"op", "prov_lineage_through_edit"}, {"mesh", t[1]}}});
        return true;
    }
    if (c == "prov_semantic_diff") {
        if (t.size() >= 3) {
            try {
                ops = nlohmann::json::array(
                    {{{"op", "prov_semantic_diff"},
                      {"from", std::stoi(t[1])},
                      {"to", std::stoi(t[2])}}});
            } catch (...) {
                return false;
            }
            return true;
        }
        return prov_noargs("prov_semantic_diff");
    }
    if (c == "prov_intent_diff") return prov_noargs("prov_intent_diff");
    if (c == "prov_braid_commit") {
        if (t.size() >= 2 && lower_copy(t[1]) == "verify") {
            ops = nlohmann::json::array(
                {{{"op", "prov_braid_commit"}, {"verify", true}}});
            return true;
        }
        return prov_noargs("prov_braid_commit");
    }
    if (c == "prov_recipe_portable") return prov_noargs("prov_recipe_portable");
    if (c == "prov_recipe_minimize") return prov_noargs("prov_recipe_minimize");
    if (c == "prov_honest_origin") return prov_noargs("prov_honest_origin");
    // Agent protocol, Family D (v3.0 P13 slice 4). Plain verbs; the
    // ones that need structured input (op arrays, routes, plans) take
    // no tokens here and fail at the op level with a clear message
    // naming what is missing, so a bare verb is never a parse error.
    auto proto_noargs = [&](const char* name) -> bool {
        ops = nlohmann::json::array({{{"op", name}}});
        return true;
    };
    auto proto_action = [&](const char* name) -> bool {
        // `proto_fork fork feature` / bare `proto_fork` (list).
        nlohmann::json op = {{"op", name}};
        if (t.size() >= 2) op["action"] = t[1];
        if (t.size() >= 3) {
            if (std::string(name) == "proto_fork") op["branch"] = t[2];
            else if (std::string(name) == "proto_readonly") op["session"] = t[2];
            else if (std::string(name) == "proto_checkpoint" || std::string(name) == "proto_job" ||
                     std::string(name) == "proto_plan_apply")
                op["id"] = t[2];
        }
        ops = nlohmann::json::array({op});
        return true;
    };
    if (c == "proto_schema") {
        if (t.size() < 2) return proto_noargs("proto_schema");
        ops = nlohmann::json::array({{{"op", "proto_schema"}, {"name", t[1]}}});
        return true;
    }
    if (c == "proto_capabilities") {
        if (t.size() < 2) return proto_noargs("proto_capabilities");
        nlohmann::json requested = nlohmann::json::array();
        for (size_t i = 1; i < t.size(); ++i) requested.push_back(t[i]);
        ops = nlohmann::json::array({{{"op", "proto_capabilities"}, {"requested", requested}}});
        return true;
    }
    if (c == "proto_gap") {
        if (t.size() < 2) return proto_noargs("proto_gap");
        nlohmann::json names = nlohmann::json::array();
        for (size_t i = 1; i < t.size(); ++i) names.push_back(t[i]);
        ops = nlohmann::json::array({{{"op", "proto_gap"}, {"ops", names}}});
        return true;
    }
    if (c == "proto_transaction") return proto_noargs("proto_transaction");
    if (c == "proto_dry_run") return proto_noargs("proto_dry_run");
    if (c == "proto_idempotency") return proto_noargs("proto_idempotency");
    if (c == "proto_preconditions") return proto_noargs("proto_preconditions");
    if (c == "proto_postconditions") return proto_noargs("proto_postconditions");
    if (c == "proto_invariants") return proto_noargs("proto_invariants");
    if (c == "proto_readonly") return proto_action("proto_readonly");
    if (c == "proto_fork") return proto_action("proto_fork");
    if (c == "proto_lock") {
        nlohmann::json op = {{"op", "proto_lock"}};
        if (t.size() >= 2) op["action"] = t[1];
        if (t.size() >= 3) op["owner"] = t[2];
        if (t.size() >= 4) op["scope"] = t[3];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "proto_lease") {
        nlohmann::json op = {{"op", "proto_lease"}};
        if (t.size() >= 2) op["action"] = t[1];
        if (t.size() >= 3) op["owner"] = t[2];
        // After the owner: a number is a ttl, anything else a scope.
        for (size_t i = 3; i < t.size(); ++i) {
            try {
                size_t used = 0;
                const unsigned long long v = std::stoull(t[i], &used);
                if (used == t[i].size()) {
                    op["ttl"] = v;
                    continue;
                }
            } catch (...) {
            }
            op["scope"] = t[i];
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "proto_cost_estimate") return proto_noargs("proto_cost_estimate");
    if (c == "proto_budget_plan") {
        if (t.size() < 3) return proto_noargs("proto_budget_plan");
        try {
            ops = nlohmann::json::array({{{"op", "proto_budget_plan"},
                                          {"mesh", t[1]},
                                          {"max_tris", std::stoull(t[2])}}});
        } catch (...) {
            return false;
        }
        return true;
    }
    if (c == "proto_constraint_solve") return proto_noargs("proto_constraint_solve");
    if (c == "proto_parallel_partition") return proto_noargs("proto_parallel_partition");
    if (c == "proto_partial_failure") return proto_noargs("proto_partial_failure");
    if (c == "proto_checkpoint") return proto_action("proto_checkpoint");
    if (c == "proto_job") {
        nlohmann::json op = {{"op", "proto_job"}};
        if (t.size() >= 2) op["action"] = t[1];
        if (t.size() >= 3) op["id"] = t[2];
        if (t.size() >= 4) {
            try {
                op["count"] = std::stoi(t[3]);
            } catch (...) {
                return false;
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "proto_stream") {
        nlohmann::json op = {{"op", "proto_stream"}};
        if (t.size() >= 2) op["what"] = t[1];
        if (t.size() >= 3) {
            try {
                op["since"] = std::stoi(t[2]);
            } catch (...) {
                return false;
            }
        }
        if (t.size() >= 4) {
            try {
                op["count"] = std::stoi(t[3]);
            } catch (...) {
                return false;
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "proto_dep_resolve") return proto_noargs("proto_dep_resolve");
    if (c == "proto_error_taxonomy") {
        if (t.size() < 2) return proto_noargs("proto_error_taxonomy");
        ops = nlohmann::json::array({{{"op", "proto_error_taxonomy"}, {"message", brief_from(1)}}});
        return true;
    }
    if (c == "proto_self_describing_error") {
        if (t.size() < 2) return proto_noargs("proto_self_describing_error");
        ops = nlohmann::json::array(
            {{{"op", "proto_self_describing_error"}, {"message", brief_from(1)}}});
        return true;
    }
    if (c == "proto_status") return proto_noargs("proto_status");
    if (c == "proto_namespace") {
        nlohmann::json op = {{"op", "proto_namespace"}};
        if (t.size() >= 2) op["action"] = t[1];
        if (t.size() >= 3) op["namespace"] = t[2];
        if (t.size() >= 4) op["mesh"] = t[3];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "proto_receipt") {
        if (t.size() < 2) return proto_noargs("proto_receipt");
        try {
            ops = nlohmann::json::array({{{"op", "proto_receipt"},
                                          {"journal_index", std::stoull(t[1])}}});
        } catch (...) {
            return false;
        }
        return true;
    }
    if (c == "proto_plan_apply") {
        nlohmann::json op = {{"op", "proto_plan_apply"}};
        if (t.size() >= 2) op["action"] = t[1];
        if (t.size() >= 3) op["id"] = t[2];
        if (t.size() >= 4 && lower_copy(t[1]) == "review") {
            const std::string v = lower_copy(t[3]);
            if (v == "approve" || v == "approved" || v == "yes") op["approved"] = true;
            else if (v == "reject" || v == "rejected" || v == "no") op["approved"] = false;
            else return false;
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "proto_cost_benefit") return proto_noargs("proto_cost_benefit");
    if (c == "proto_opset_version") {
        if (t.size() < 2) return proto_noargs("proto_opset_version");
        ops = nlohmann::json::array({{{"op", "proto_opset_version"}, {"seen", t[1]}}});
        return true;
    }
    // Generation strategy, Family E (v3.0 P13 slice 5). Brief-taking
    // verbs join the remaining tokens like brief_op; the ones that
    // need structured input take positional tokens, and multi-prompt
    // verbs split the joined remainder on " | " (prompts, and the
    // brief | cause pair for retry/learn/negative).
    auto gen_noargs = [&](const char* name) -> bool {
        ops = nlohmann::json::array({{{"op", name}}});
        return true;
    };
    auto gen_brief = [&](const char* name) -> bool {
        if (t.size() < 2) return gen_noargs(name);
        ops = nlohmann::json::array({{{"op", name}, {"brief", brief_from(1)}}});
        return true;
    };
    auto gen_split_bar = [&](const std::string& rest) -> std::vector<std::string> {
        std::vector<std::string> parts;
        size_t start = 0;
        while (true) {
            size_t pos = rest.find(" | ", start);
            if (pos == std::string::npos) {
                parts.push_back(rest.substr(start));
                break;
            }
            parts.push_back(rest.substr(start, pos - start));
            start = pos + 3;
        }
        return parts;
    };
    if (c == "gen_seed_search") return gen_brief("gen_seed_search");
    if (c == "gen_population") return gen_brief("gen_population");
    if (c == "gen_budget_first") {
        if (t.size() < 2) return gen_noargs("gen_budget_first");
        nlohmann::json op = {{"op", "gen_budget_first"}};
        std::string brief = brief_from(1);
        size_t max_pos = brief.rfind(" max ");
        if (max_pos != std::string::npos) {
            try {
                op["max_tris"] = std::stoull(brief.substr(max_pos + 5));
                brief = brief.substr(0, max_pos);
            } catch (...) {
            }
        }
        op["brief"] = brief;
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "gen_novelty") {
        if (t.size() < 2) return gen_noargs("gen_novelty");
        ops = nlohmann::json::array({{{"op", "gen_novelty"}, {"population", t[1]}}});
        return true;
    }
    if (c == "gen_quarantine") {
        nlohmann::json op = {{"op", "gen_quarantine"}};
        if (t.size() >= 2) op["action"] = t[1];
        if (t.size() >= 3) op["mesh"] = t[2];
        if (t.size() >= 4) op["reason"] = brief_from(3);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "gen_family") {
        if (t.size() < 2) return gen_noargs("gen_family");
        nlohmann::json op = {{"op", "gen_family"}, {"mesh", t[1]}};
        if (t.size() >= 3) {
            try {
                op["count"] = std::stoi(t[2]);
            } catch (...) {
                return false;
            }
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "gen_style_transfer") {
        if (t.size() < 3) return gen_noargs("gen_style_transfer");
        ops = nlohmann::json::array(
            {{{"op", "gen_style_transfer"}, {"source", t[1]}, {"target", t[2]}}});
        return true;
    }
    if (c == "gen_set_coherence") {
        nlohmann::json op = {{"op", "gen_set_coherence"}};
        if (t.size() >= 2) {
            nlohmann::json meshes = nlohmann::json::array();
            for (size_t i = 1; i < t.size(); ++i) meshes.push_back(t[i]);
            op["meshes"] = meshes;
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "gen_diversity") {
        if (t.size() < 2) return gen_noargs("gen_diversity");
        ops = nlohmann::json::array({{{"op", "gen_diversity"}, {"population", t[1]}}});
        return true;
    }
    if (c == "gen_coverage") {
        if (t.size() < 2) return gen_noargs("gen_coverage");
        nlohmann::json types = nlohmann::json::array();
        for (size_t i = 1; i < t.size(); ++i) types.push_back(t[i]);
        ops = nlohmann::json::array({{{"op", "gen_coverage"}, {"types", types}}});
        return true;
    }
    if (c == "gen_gap_drive") {
        if (t.size() < 2) return gen_noargs("gen_gap_drive");
        ops = nlohmann::json::array({{{"op", "gen_gap_drive"}, {"plan", t[1]}}});
        return true;
    }
    if (c == "gen_cluster_prompts") {
        if (t.size() < 2) return gen_noargs("gen_cluster_prompts");
        nlohmann::json prompts = nlohmann::json::array();
        for (const auto& p : gen_split_bar(brief_from(1))) prompts.push_back(p);
        ops = nlohmann::json::array({{{"op", "gen_cluster_prompts"}, {"prompts", prompts}}});
        return true;
    }
    if (c == "gen_retry_strategy" || c == "gen_learn_prompt") {
        if (t.size() < 2) return gen_noargs(c.c_str());
        std::vector<std::string> parts = gen_split_bar(brief_from(1));
        nlohmann::json op = {{"op", c}};
        op["brief"] = parts[0];
        if (parts.size() >= 2) op["failure"] = parts[1];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "gen_category_templates") {
        nlohmann::json op = {{"op", "gen_category_templates"}};
        if (t.size() >= 2) op["action"] = t[1];
        if (t.size() >= 3) op["category"] = t[2];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "gen_negative_prompt") {
        if (t.size() < 2) return gen_noargs("gen_negative_prompt");
        std::vector<std::string> parts = gen_split_bar(brief_from(1));
        nlohmann::json op = {{"op", "gen_negative_prompt"}};
        op["brief"] = parts[0];
        if (parts.size() >= 2) {
            nlohmann::json negs = nlohmann::json::array();
            size_t start = 0;
            const std::string& rest = parts[1];
            while (true) {
                size_t pos = rest.find(',', start);
                std::string w = rest.substr(start, pos == std::string::npos ? pos : pos - start);
                size_t b = w.find_first_not_of(' ');
                size_t e = w.find_last_not_of(' ');
                if (b != std::string::npos) negs.push_back(w.substr(b, e - b + 1));
                if (pos == std::string::npos) break;
                start = pos + 1;
            }
            op["negatives"] = negs;
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "gen_weight_schedule") {
        nlohmann::json op = {{"op", "gen_weight_schedule"}};
        if (t.size() >= 2) op["action"] = t[1];
        if (t.size() >= 3) op["name"] = t[2];
        if (t.size() >= 4) op["preset"] = t[3];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "gen_curriculum") {
        if (t.size() < 2) return gen_noargs("gen_curriculum");
        nlohmann::json briefs = nlohmann::json::array();
        for (const auto& p : gen_split_bar(brief_from(1))) briefs.push_back(p);
        ops = nlohmann::json::array({{{"op", "gen_curriculum"}, {"briefs", briefs}}});
        return true;
    }
    if (c == "gen_reference_lock") {
        nlohmann::json op = {{"op", "gen_reference_lock"}};
        if (t.size() >= 2) op["action"] = t[1];
        if (t.size() >= 3) op["mesh"] = t[2];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "gen_batch_scoring") {
        if (t.size() < 2) return gen_noargs("gen_batch_scoring");
        ops = nlohmann::json::array({{{"op", "gen_batch_scoring"}, {"population", t[1]}}});
        return true;
    }
    // Verification as a service, Family F (v3.0 P13 slice 6). Every
    // gate op is read-only; the verbs take an optional mesh name
    // (gate_preflight / gate_import_sim take the target engine
    // instead). A bare verb runs the op on the whole scene.
    auto gate_noargs = [&](const char* name) -> bool {
        ops = nlohmann::json::array({{{"op", name}}});
        return true;
    };
    auto gate_mesh = [&](const char* name) -> bool {
        if (t.size() < 2) return gate_noargs(name);
        ops = nlohmann::json::array({{{"op", name}, {"mesh", t[1]}}});
        return true;
    };
    auto gate_target = [&](const char* name) -> bool {
        if (t.size() < 2) return gate_noargs(name);
        ops = nlohmann::json::array({{{"op", name}, {"target", t[1]}}});
        return true;
    };
    if (c == "gate_validate") return gate_mesh("gate_validate");
    if (c == "gate_budget") return gate_mesh("gate_budget");
    if (c == "gate_report") return gate_mesh("gate_report");
    if (c == "gate_preflight") return gate_target("gate_preflight");
    if (c == "gate_import_sim") return gate_target("gate_import_sim");
    if (c == "gate_perf_predict") return gate_noargs("gate_perf_predict");
    if (c == "gate_texture_budget") return gate_noargs("gate_texture_budget");
    if (c == "gate_shader_variants") return gate_noargs("gate_shader_variants");
    if (c == "gate_lod_chain") return gate_mesh("gate_lod_chain");
    if (c == "gate_collision_proxy") return gate_mesh("gate_collision_proxy");
    if (c == "gate_material_count") return gate_noargs("gate_material_count");
    if (c == "gate_uv_overlap") return gate_mesh("gate_uv_overlap");
    if (c == "gate_texel_density") return gate_mesh("gate_texel_density");
    if (c == "gate_normal_strength") return gate_mesh("gate_normal_strength");
    if (c == "gate_nonmanifold") return gate_mesh("gate_nonmanifold");
    if (c == "gate_degenerate") return gate_mesh("gate_degenerate");
    if (c == "gate_scale_consistency") return gate_mesh("gate_scale_consistency");
    if (c == "gate_naming") return gate_noargs("gate_naming");
    if (c == "gate_interpenetration") return gate_mesh("gate_interpenetration");
    if (c == "gate_fixable") return gate_mesh("gate_fixable");
    // Novel geometry intelligence, Family G (v3.0 P13 slice 7).
    // Most geo verbs take an optional mesh name; mesh_diff and
    // canonicalize take two mesh names (a/b); rig_from_image takes
    // a file path; budget_allocate takes a total triangle count.
    auto geo_mesh = [&](const char* name) -> bool {
        if (t.size() < 2) return gate_noargs(name);
        ops = nlohmann::json::array({{{"op", name}, {"mesh", t[1]}}});
        return true;
    };
    if (c == "geo_explain") return geo_mesh("geo_explain");
    if (c == "geo_defect_survey") return geo_mesh("geo_defect_survey");
    if (c == "geo_mesh_diff") {
        if (t.size() < 3) return gate_noargs("geo_mesh_diff");
        ops = nlohmann::json::array(
            {{{"op", "geo_mesh_diff"}, {"a", t[1]}, {"b", t[2]}}});
        return true;
    }
    if (c == "geo_canonicalize") {
        if (t.size() < 3) return geo_mesh("geo_canonicalize");
        ops = nlohmann::json::array(
            {{{"op", "geo_canonicalize"}, {"a", t[1]}, {"b", t[2]}}});
        return true;
    }
    if (c == "geo_curvature_budget") return geo_mesh("geo_curvature_budget");
    if (c == "geo_poly_attribution") return geo_mesh("geo_poly_attribution");
    if (c == "geo_cost_per_pixel") return geo_mesh("geo_cost_per_pixel");
    if (c == "geo_silhouette_decimate") return geo_mesh("geo_silhouette_decimate");
    if (c == "geo_lod_autorepair") return geo_mesh("geo_lod_autorepair");
    if (c == "geo_symmetry_detect") return geo_mesh("geo_symmetry_detect");
    if (c == "geo_symmetry_repair") return geo_mesh("geo_symmetry_repair");
    if (c == "geo_anomaly") return geo_mesh("geo_anomaly");
    if (c == "geo_health_score") return geo_mesh("geo_health_score");
    if (c == "geo_budget_allocate") {
        if (t.size() < 2) return gate_noargs("geo_budget_allocate");
        ops = nlohmann::json::array(
            {{{"op", "geo_budget_allocate"},
              {"total_tris", std::stoi(t[1])}}});
        return true;
    }
    if (c == "geo_detail_allocate") return geo_mesh("geo_detail_allocate");
    if (c == "geo_engine_breakage") return gate_noargs("geo_engine_breakage");
    if (c == "geo_pack_feedback") return geo_mesh("geo_pack_feedback");
    if (c == "geo_rig_from_image") {
        if (t.size() < 2) return gate_noargs("geo_rig_from_image");
        ops = nlohmann::json::array({{{"op", "geo_rig_from_image"}, {"path", t[1]}}});
        return true;
    }
    if (c == "geo_retopo_agent") return geo_mesh("geo_retopo_agent");
    if (c == "geo_complexity_map") return geo_mesh("geo_complexity_map");
    // Cross-engine interop, Family H (v3.0 P13 slice 8). Most interop
    // verbs take a format or a target engine; the file verbs take a
    // path; fbx_write takes path + format; step/usd take path +
    // action + format.
    auto interop_format = [&](const char* name) -> bool {
        if (t.size() < 2) return gate_noargs(name);
        ops = nlohmann::json::array({{{"op", name}, {"format", t[1]}}});
        return true;
    };
    auto interop_target = [&](const char* name) -> bool {
        if (t.size() < 2) return gate_noargs(name);
        ops = nlohmann::json::array({{{"op", name}, {"target", t[1]}}});
        return true;
    };
    auto interop_path = [&](const char* name) -> bool {
        if (t.size() < 2) return gate_noargs(name);
        ops = nlohmann::json::array({{{"op", name}, {"path", t[1]}}});
        return true;
    };
    if (c == "interop_intent_preserving") return interop_format("interop_intent_preserving");
    if (c == "interop_lossy_predict") return interop_format("interop_lossy_predict");
    if (c == "interop_auto_format") return interop_target("interop_auto_format");
    if (c == "interop_multi_target") return gate_noargs("interop_multi_target");
    if (c == "interop_roundtrip_gate") return gate_noargs("interop_roundtrip_gate");
    if (c == "interop_extension_aware") return interop_path("interop_extension_aware");
    if (c == "interop_unit_normalize") return gate_noargs("interop_unit_normalize");
    if (c == "interop_material_intent") return interop_format("interop_material_intent");
    if (c == "interop_rig_map_infer") return gate_noargs("interop_rig_map_infer");
    if (c == "interop_retarget_foot") return gate_noargs("interop_retarget_foot");
    if (c == "interop_axis_convert") return gate_noargs("interop_axis_convert");
    if (c == "interop_bake_transforms") return gate_noargs("interop_bake_transforms");
    if (c == "interop_fbx_write") {
        if (t.size() < 2) return gate_noargs("interop_fbx_write");
        if (t.size() < 3)
            ops = nlohmann::json::array({{{"op", "interop_fbx_write"}, {"path", t[1]}}});
        else
            ops = nlohmann::json::array(
                {{{"op", "interop_fbx_write"}, {"path", t[1]}, {"format", t[2]}}});
        return true;
    }
    if (c == "interop_fbx_read") return interop_path("interop_fbx_read");
    if (c == "interop_step") return interop_path("interop_step");
    if (c == "interop_usd") return interop_path("interop_usd");
    if (c == "interop_alembic") return interop_path("interop_alembic");
    if (c == "interop_compat_report") return interop_target("interop_compat_report");
    // Rigging and animation intelligence, Family I (v3.0 P13 slice 9).
    // All eighteen take their parameters as JSON; the verbs exist so
    // every rigi op is reachable from the DSL by its own name.
    if (c == "rig_from_proportions") return gate_noargs("rig_from_proportions");
    if (c == "rig_family") return gate_noargs("rig_family");
    if (c == "rig_digitigrade") return gate_noargs("rig_digitigrade");
    if (c == "rig_facial") return gate_noargs("rig_facial");
    if (c == "rig_control_rig") return gate_noargs("rig_control_rig");
    if (c == "rig_map_infer") return gate_noargs("rig_map_infer");
    if (c == "rig_retarget") return gate_noargs("rig_retarget");
    if (c == "rig_foot_slide") return gate_noargs("rig_foot_slide");
    if (c == "rig_ground_align") return gate_noargs("rig_ground_align");
    if (c == "rig_pole_vector") return gate_noargs("rig_pole_vector");
    if (c == "rig_fk_ik_blend") return gate_noargs("rig_fk_ik_blend");
    if (c == "rig_weight_norm") return gate_noargs("rig_weight_norm");
    if (c == "rig_mocap_import") return gate_noargs("rig_mocap_import");
    if (c == "rig_motion_blend") return gate_noargs("rig_motion_blend");
    if (c == "rig_procedural_gait") return gate_noargs("rig_procedural_gait");
    if (c == "rig_motion_plan") return gate_noargs("rig_motion_plan");
    if (c == "rig_validate") return gate_noargs("rig_validate");
    if (c == "rig_solve_report") return gate_noargs("rig_solve_report");
    // mem20 substrate integration, Family J (v3.0 P13 slice 10).
    // All twenty take their parameters as JSON; the verbs exist so
    // every mem op is reachable from the DSL by its own name.
    if (c == "mem_toolchest") return gate_noargs("mem_toolchest");
    if (c == "mem_catalog") return gate_noargs("mem_catalog");
    if (c == "mem_braid") return gate_noargs("mem_braid");
    if (c == "mem_skill_capture") return gate_noargs("mem_skill_capture");
    if (c == "mem_crew_fanout") return gate_noargs("mem_crew_fanout");
    if (c == "mem_task_split") return gate_noargs("mem_task_split");
    if (c == "mem_cross_tool") return gate_noargs("mem_cross_tool");
    if (c == "mem_fallback_label") return gate_noargs("mem_fallback_label");
    if (c == "mem_roadmap_report") return gate_noargs("mem_roadmap_report");
    if (c == "mem_confidence_handoff") return gate_noargs("mem_confidence_handoff");
    if (c == "mem_capability_advertise") return gate_noargs("mem_capability_advertise");
    if (c == "mem_failure_log") return gate_noargs("mem_failure_log");
    if (c == "mem_recipe_share") return gate_noargs("mem_recipe_share");
    if (c == "mem_dedup") return gate_noargs("mem_dedup");
    if (c == "mem_request_queue") return gate_noargs("mem_request_queue");
    if (c == "mem_request_protocol") return gate_noargs("mem_request_protocol");
    if (c == "mem_quota") return gate_noargs("mem_quota");
    if (c == "mem_lifecycle") return gate_noargs("mem_lifecycle");
    if (c == "mem_release_bundle") return gate_noargs("mem_release_bundle");
    if (c == "mem_trump") return gate_noargs("mem_trump");
    // MSPaint floor, Family K (v3.0 P13 slice 11).
    // All ten take their parameters as JSON; the verbs exist so
    // every ux op is reachable from the DSL by its own name.
    if (c == "ux_single_canvas") return gate_noargs("ux_single_canvas");
    if (c == "ux_plain_errors") return gate_noargs("ux_plain_errors");
    if (c == "ux_prompt_to_asset") return gate_noargs("ux_prompt_to_asset");
    if (c == "ux_nl_select") return gate_noargs("ux_nl_select");
    if (c == "ux_progressive") return gate_noargs("ux_progressive");
    if (c == "ux_assumption_prompt") return gate_noargs("ux_assumption_prompt");
    if (c == "ux_explain_undo") return gate_noargs("ux_explain_undo");
    if (c == "ux_canvas_markers") return gate_noargs("ux_canvas_markers");
    if (c == "ux_plain_diff") return gate_noargs("ux_plain_diff");
    if (c == "ux_plain_confidence") return gate_noargs("ux_plain_confidence");
    // Generative pipeline layer, Family L (v3.0 P13 slice 12).
    // All forty-three take their parameters as JSON; the verbs exist
    // so every genpipe op is reachable from the DSL by its own name.
    if (c == "gen_provider_registry") return gate_noargs("gen_provider_registry");
    if (c == "gen_hardware_preflight") return gate_noargs("gen_hardware_preflight");
    if (c == "gen_licence_gate") return gate_noargs("gen_licence_gate");
    if (c == "gen_checkout_provenance") return gate_noargs("gen_checkout_provenance");
    if (c == "gen_revision_pin") return gate_noargs("gen_revision_pin");
    if (c == "gen_worker_dispatch") return gate_noargs("gen_worker_dispatch");
    if (c == "gen_capability_route") return gate_noargs("gen_capability_route");
    if (c == "gen_cost_estimate") return gate_noargs("gen_cost_estimate");
    if (c == "gen_weight_prefetch") return gate_noargs("gen_weight_prefetch");
    if (c == "gen_pipeline_graph") return gate_noargs("gen_pipeline_graph");
    if (c == "gen_stage_lineage") return gate_noargs("gen_stage_lineage");
    if (c == "gen_cross_modal_verify") return gate_noargs("gen_cross_modal_verify");
    if (c == "gen_degradation_report") return gate_noargs("gen_degradation_report");
    if (c == "gen_fallback_chain") return gate_noargs("gen_fallback_chain");
    if (c == "gen_plan_dryrun") return gate_noargs("gen_plan_dryrun");
    if (c == "gen_gpu_budget") return gate_noargs("gen_gpu_budget");
    if (c == "gen_batch_shard") return gate_noargs("gen_batch_shard");
    if (c == "gen_quarantine_class") return gate_noargs("gen_quarantine_class");
    if (c == "gen_cross_host_replay") return gate_noargs("gen_cross_host_replay");
    if (c == "gen_weight_verify") return gate_noargs("gen_weight_verify");
    if (c == "gen_latent_roundtrip") return gate_noargs("gen_latent_roundtrip");
    if (c == "gen_seed_derive") return gate_noargs("gen_seed_derive");
    if (c == "gen_negative_report") return gate_noargs("gen_negative_report");
    if (c == "gen_multiview_consistency") return gate_noargs("gen_multiview_consistency");
    if (c == "gen_camera_path") return gate_noargs("gen_camera_path");
    if (c == "gen_gp_buffer") return gate_noargs("gen_gp_buffer");
    if (c == "gen_novelview_video") return gate_noargs("gen_novelview_video");
    if (c == "gen_interp_validate") return gate_noargs("gen_interp_validate");
    if (c == "gen_video_to_4d") return gate_noargs("gen_video_to_4d");
    if (c == "gen_unified_raster") return gate_noargs("gen_unified_raster");
    if (c == "gen_keyframe_sheet") return gate_noargs("gen_keyframe_sheet");
    if (c == "gen_video_gate") return gate_noargs("gen_video_gate");
    if (c == "gen_av_sync_verify") return gate_noargs("gen_av_sync_verify");
    if (c == "gen_temporal_score") return gate_noargs("gen_temporal_score");
    if (c == "gen_flicker_detect") return gate_noargs("gen_flicker_detect");
    if (c == "gen_geometry_video_roundtrip") return gate_noargs("gen_geometry_video_roundtrip");
    if (c == "gen_prompt_route") return gate_noargs("gen_prompt_route");
    if (c == "gen_auto_escalate") return gate_noargs("gen_auto_escalate");
    if (c == "gen_confidence_propagate") return gate_noargs("gen_confidence_propagate");
    if (c == "gen_prompt_cache") return gate_noargs("gen_prompt_cache");
    if (c == "gen_review_report") return gate_noargs("gen_review_report");
    if (c == "gen_stage_contract") return gate_noargs("gen_stage_contract");
    if (c == "gen_repro_bundle") return gate_noargs("gen_repro_bundle");
    // v4.5 slice 6 — real CPU neural inference. Status is a bare
    // verb; generate takes `gen_neural_generate <out.png> <seed>
    // <prompt words...>` (size/steps/guidance defaults: 256x256,
    // 4 LCM steps, guidance 8.0; full control through JSON-RPC).
    if (c == "gen_neural_status") return gate_noargs("gen_neural_status");
    if (c == "gen_neural_generate") {
        if (t.size() < 4 || !is_number(t[2])) return false;
        std::string prompt = t[3];
        for (size_t i = 4; i < t.size(); ++i) prompt += " " + t[i];
        ops = nlohmann::json::array({{{"op", "gen_neural_generate"},
                                      {"out", t[1]},
                                      {"seed", to_f(t[2])},
                                      {"prompt", prompt}}});
        return true;
    }
    // P17 slice 1 — the brief-to-catalogue factory loop. Bare verbs
    // run the op with no arguments (submit/run need their fields
    // through JSON-RPC); the verbs exist so the op surface stays
    // reachable from the DSL like every other family.
    if (c == "factory_submit") return gate_noargs("factory_submit");
    if (c == "factory_queue") return gate_noargs("factory_queue");
    if (c == "factory_run") return gate_noargs("factory_run");
    if (c == "factory_status") return gate_noargs("factory_status");
    if (c == "factory_ground") return gate_noargs("factory_ground");
    if (c == "factory_video") return gate_noargs("factory_video");
    if (c == "factory_neural") return gate_noargs("factory_neural");
    if (c == "factory_cost") return gate_noargs("factory_cost");
    if (c == "factory_cancel") return gate_noargs("factory_cancel");
    if (c == "factory_report") return gate_noargs("factory_report");
    // P17 slice 2 — placement, retry, game-test feedback, batch runs,
    // video-engine shots. Bare verbs run the op with no arguments
    // (the fields go through JSON-RPC); the verbs exist so the op
    // surface stays reachable from the DSL like every other family.
    if (c == "factory_retry") return gate_noargs("factory_retry");
    if (c == "factory_gametest") return gate_noargs("factory_gametest");
    if (c == "factory_batch") return gate_noargs("factory_batch");
    if (c == "factory_shot") return gate_noargs("factory_shot");
    // v4.5 slice 8 — beauty. critique/form take an optional target
    // node; wear takes target + optional seed; finish takes a texture
    // name; present takes a PNG path (+ optional mode); compare takes
    // two PNG paths. Full briefs go through JSON-RPC.
    if (c == "beauty_critique") return gate_target("beauty_critique");
    if (c == "beauty_form") return gate_target("beauty_form");
    if (c == "beauty_wear") {
        if (t.size() < 2) return gate_noargs("beauty_wear");
        nlohmann::json op = {{"op", "beauty_wear"}, {"target", t[1]}};
        if (t.size() >= 3 && is_number(t[2])) op["seed"] = to_f(t[2]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "beauty_finish_texture") {
        if (t.size() < 2) return gate_noargs("beauty_finish_texture");
        ops = nlohmann::json::array(
            {{{"op", "beauty_finish_texture"}, {"texture", t[1]}}});
        return true;
    }
    if (c == "beauty_present") {
        if (t.size() < 2) return gate_noargs("beauty_present");
        nlohmann::json op = {{"op", "beauty_present"}, {"path", t[1]}};
        if (t.size() >= 3) op["mode"] = t[2];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "beauty_compare") {
        if (t.size() < 3) return gate_noargs("beauty_compare");
        ops = nlohmann::json::array({{{"op", "beauty_compare"},
                                      {"a_path", t[1]},
                                      {"b_path", t[2]}}});
        return true;
    }
    // v5 slice 2 — reference library + OCR. Subject-taking verbs
    // accept the subject name; full fields go through JSON-RPC.
    if (c == "ref_subject_add") {
        if (t.size() < 2) return gate_noargs("ref_subject_add");
        ops = nlohmann::json::array(
            {{{"op", "ref_subject_add"}, {"name", t[1]}}});
        return true;
    }
    if (c == "ref_list") return gate_noargs("ref_list");
    if (c == "ref_ocr_status") return gate_noargs("ref_ocr_status");
    if (c == "ref_query" || c == "ref_brief" || c == "ref_verify" ||
        c == "ref_remove") {
        if (t.size() < 2) return gate_noargs(c.c_str());
        nlohmann::json op = {{"op", c}, {"subject", t[1]}};
        if (c == "ref_query") op["what"] = t.size() >= 3 ? t[2] : "subject";
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "ref_view_add" || c == "ref_measure_add" ||
        c == "ref_palette_set" || c == "ref_ocr_ingest")
        return gate_noargs(c.c_str());
    // v5 slice 1 — lens viewport. Bare verbs run with stored
    // viewport state; numeric/name arguments pass through where the
    // op takes one. Full parameters go through JSON-RPC.
    if (c == "view_orbit" || c == "view_spin" || c == "view_zoom" ||
        c == "view_pan" || c == "view_turntable") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2 && is_number(t[1])) {
            if (c == "view_orbit") op["d_azimuth"] = to_f(t[1]);
            else if (c == "view_spin") op["degrees"] = to_f(t[1]);
            else if (c == "view_zoom") op["factor"] = to_f(t[1]);
            else if (c == "view_pan") op["dx"] = to_f(t[1]);
            else op["t"] = to_f(t[1]);
        }
        if (t.size() >= 3 && is_number(t[2])) {
            if (c == "view_orbit") op["d_elevation"] = to_f(t[2]);
            else if (c == "view_pan") op["dy"] = to_f(t[2]);
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "view_preset" || c == "view_save" || c == "view_recall" ||
        c == "view_focus") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) {
            if (c == "view_preset") op["preset"] = t[1];
            else if (c == "view_focus") op["target"] = t[1];
            else op["name"] = t[1];
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "view_state") return gate_noargs("view_state");
    if (c == "lens_contour" || c == "lens_depth" || c == "lens_linework" ||
        c == "lens_normal" || c == "lens_uv" || c == "lens_curvature" ||
        c == "lens_thickness" || c == "pixel_measure") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["path"] = t[1];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "lens_material") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["channel"] = t[1];
        if (t.size() >= 3) op["path"] = t[2];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "lens_section") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["axis"] = t[1];
        if (t.size() >= 3 && is_number(t[2])) op["at"] = to_f(t[2]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "lens_ghost") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["reference"] = t[1];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "refine_seam_report" || c == "refine_seam_blend" ||
        c == "refine_contour_smooth" || c == "refine_fair" ||
        c == "refine_pass") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2 && is_number(t[1])) op["iterations"] = to_f(t[1]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "refine_proportions") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["target"] = t[1];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "refine_symmetry") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["axis"] = t[1];
        if (t.size() >= 3) op["mode"] = t[2];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "refine_silhouette") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["reference"] = t[1];
        ops = nlohmann::json::array({op});
        return true;
    }
    // v5 slice 5 — UV flow + texture-space intelligence. Verbs
    // take the obvious first argument (target, repeats, axis or
    // texture); full parameters go through JSON-RPC.
    if (c == "uv_density_report" || c == "uv_direction_report" ||
        c == "uv_worst_triangles" || c == "uv_island_report" ||
        c == "uv_texel_footprint" || c == "texture_surface_report" ||
        c == "uv_direction_align" || c == "uv_wrap_axis" ||
        c == "uv_sphere_field" || c == "uv_seam_hide") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["target"] = t[1];
        if (t.size() >= 3) op["axis"] = t[2];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "uv_flow_report" || c == "uv_flow_seams" ||
        c == "uv_seam_visibility" || c == "pattern_flow_check" ||
        c == "uv_seam_gate" || c == "uv_stitch_field" ||
        c == "uv_continuity_solve" || c == "uv_phase_align" ||
        c == "uv_repair_pass") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2 && is_number(t[1])) op["repeats"] = to_f(t[1]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "uv_atlas_report" || c == "uv_atlas_pack" ||
        c == "uv_density_equalize") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2 && is_number(t[1])) op["texture_size"] = to_f(t[1]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "uv_unify_field" || c == "uv_mirror_check") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["axis"] = t[1];
        if (t.size() >= 3 && is_number(t[2])) op["repeats"] = to_f(t[2]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "uv_relax_field") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2 && is_number(t[1])) op["iterations"] = to_f(t[1]);
        if (t.size() >= 3 && is_number(t[2])) op["strength"] = to_f(t[2]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "uv_density_set") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["target"] = t[1];
        if (t.size() >= 3 && is_number(t[2]))
            op["target_density"] = to_f(t[2]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "texture_probe") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["texture"] = t[1];
        if (t.size() >= 4 && is_number(t[2]) && is_number(t[3]))
            op["uvs"] = nlohmann::json::array(
                {nlohmann::json::array({to_f(t[2]), to_f(t[3])})});
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "pattern_texture_create") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["name"] = t[1];
        if (t.size() >= 3) op["kind"] = t[2];
        if (t.size() >= 4 && is_number(t[3])) op["repeats"] = to_f(t[3]);
        ops = nlohmann::json::array({op});
        return true;
    }
    // v5 slice 6 — material transmission. Verbs take the obvious
    // first argument (target, preset kind, goal); full parameters
    // go through JSON-RPC.
    if (c == "transmission_probe" || c == "translucency_score" ||
        c == "see_through_check" || c == "thickness_measure" ||
        c == "thickness_bake" || c == "membrane_make" ||
        c == "glass_make" || c == "light_through_report" ||
        c == "membrane_report" || c == "optics_trace_report" ||
        c == "optics_deviation_report" || c == "optics_focus_report") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["target"] = t[1];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "transmission_preset") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["target"] = t[1];
        if (t.size() >= 3) op["kind"] = t[2];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "transmission_set" || c == "transmission_clear" ||
        c == "attenuation_report" || c == "attenuation_curve" ||
        c == "fresnel_report" || c == "refraction_report") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["target"] = t[1];
        if (t.size() >= 3 && is_number(t[2]))
            op["transmission"] = to_f(t[2]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "transmission_tune" || c == "transmission_pass" ||
        c == "transmission_gate") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["target"] = t[1];
        if (t.size() >= 3 && is_number(t[2]))
            op[c == "transmission_gate" ? "min_score" : "goal_score"] =
                to_f(t[2]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "transmission_copy") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["from"] = t[1];
        if (t.size() >= 3) op["target"] = t[2];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "transmission_blend" || c == "transmission_compare") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["a"] = t[1];
        if (t.size() >= 3) op["b"] = t[2];
        if (t.size() >= 4 && is_number(t[3])) op["t"] = to_f(t[3]);
        if (t.size() >= 5) op["target"] = t[4];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "attenuation_fit") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["target"] = t[1];
        if (t.size() >= 3 && is_number(t[2])) op["at_depth"] = to_f(t[2]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "transmission_report" || c == "transmission_audit" ||
        c == "transmission_repair" || c == "transmission_render_check" ||
        c == "ior_sweep") {
        nlohmann::json op = {{"op", c}};
        ops = nlohmann::json::array({op});
        return true;
    }
    // v5 slice 7 — surface detail fields. Verbs take the obvious
    // first argument (field name, preset, target); full parameters
    // go through JSON-RPC.
    if (c == "detail_field_list" || c == "detail_kind_report" ||
        c == "detail_audit") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op[c == "detail_kind_report" ? "kind" : "field"] = t[1];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "detail_field_inspect" || c == "detail_density_report" ||
        c == "detail_flow_report" || c == "pattern_scale_check" ||
        c == "detail_coverage_report" || c == "surface_relief_measure" ||
        c == "detail_wear_report" || c == "detail_seam_report" ||
        c == "detail_gate" || c == "detail_field_remove" ||
        c == "detail_field_set" || c == "detail_scale_equalize" ||
        c == "detail_flow_align" || c == "detail_wear_blend" ||
        c == "surface_relief_bake" || c == "detail_texture_bake" ||
        c == "detail_repair_pass") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["field"] = t[1];
        if (t.size() >= 3 && is_number(t[2]))
            op[c == "detail_gate" ? "max_cv" : "target_scale_world"] = to_f(t[2]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "detail_field_create" || c == "detail_preset_apply") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["name"] = t[1];
        if (t.size() >= 3)
            op[c == "detail_preset_apply" ? "preset" : "kind"] = t[2];
        if (t.size() >= 4) op["targets"] = nlohmann::json::array({t[3]});
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "detail_target_set" || c == "detail_probe") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["field"] = t[1];
        if (t.size() >= 3) op["target"] = t[2];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "detail_scale_set") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["field"] = t[1];
        if (t.size() >= 3 && is_number(t[2])) op["scale_world"] = to_f(t[2]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "detail_copy") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["from"] = t[1];
        if (t.size() >= 3) op["to"] = t[2];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "detail_blend" || c == "detail_compare") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["a"] = t[1];
        if (t.size() >= 3) op["b"] = t[2];
        if (t.size() >= 4 && is_number(t[3])) op["t"] = to_f(t[3]);
        if (t.size() >= 5) op["to"] = t[4];
        ops = nlohmann::json::array({op});
        return true;
    }
    // v5 slice 8 — intent & planning. Verbs take the intent name (or
    // preset/proportion) as first argument; full declarations go
    // through JSON-RPC.
    if (c == "intent_list" || c == "style_fingerprint") {
        nlohmann::json op = {{"op", c}};
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "intent_inspect" || c == "intent_history" ||
        c == "intent_validate" || c == "intent_remove" ||
        c == "plan_build" || c == "plan_inspect" || c == "plan_next" ||
        c == "plan_coverage" || c == "intent_check" ||
        c == "intent_diff" || c == "intent_gate" ||
        c == "intent_score" || c == "proportion_report" ||
        c == "proportion_correct" || c == "style_compare" ||
        c == "style_match" || c == "style_capture" ||
        c == "intent_material_report" || c == "intent_part_report" ||
        c == "intent_quality_report" || c == "intent_repair_pass" ||
        c == "intent_audit" || c == "intent_declare" ||
        c == "intent_amend" || c == "proportion_target_set") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["intent"] = t[1];
        if ((c == "proportion_report" || c == "proportion_correct") &&
            t.size() >= 3)
            op["proportion"] = t[2];
        if (c == "intent_gate" && t.size() >= 3 && is_number(t[2]))
            op["min_score"] = to_f(t[2]);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "intent_preset_apply") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["preset"] = t[1];
        if (t.size() >= 3) op["name"] = t[2];
        ops = nlohmann::json::array({op});
        return true;
    }
    // v5 slice 9 — provenance depth + collaboration merge. Verbs
    // take a name/part as first argument; full forms go through
    // JSON-RPC.
    if (c == "provenance_query" || c == "provenance_timeline" ||
        c == "actor_report" || c == "provenance_chain" ||
        c == "snapshot_list" || c == "branch_list" ||
        c == "merge_history" || c == "merge_abort" ||
        c == "replay_verify" || c == "audit_model" ||
        c == "audit_record" || c == "history_diff") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["actor"] = t[1];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "part_history" || c == "provenance_why" ||
        c == "provenance_annotate") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["part"] = t[1];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "snapshot_create" || c == "snapshot_inspect" ||
        c == "snapshot_restore" || c == "snapshot_remove" ||
        c == "branch_scene" || c == "branch_checkout" ||
        c == "branch_delete") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["name"] = t[1];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "snapshot_rename" || c == "scene_diff" ||
        c == "snapshot_compare") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["name"] = t[1];
        if (t.size() >= 2) op["from"] = t[1];
        if (t.size() >= 3) { op["to"] = t[2]; }
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "merge_preview" || c == "merge_scenes" ||
        c == "merge_resolve") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["base"] = t[1];
        if (t.size() >= 3) op["left"] = t[2];
        if (t.size() >= 4) op["right"] = t[3];
        ops = nlohmann::json::array({op});
        return true;
    }
    // v5 slice 10 — verification round 2 + deformation quality.
    // Verbs take target/bone as first arguments; full forms via JSON-RPC.
    if (c == "verify_rig_deep" ||
        c == "verify_anim_deep" ||
        c == "verify_material_deep" ||
        c == "verify_physics_deep" ||
        c == "skin_weight_audit" ||
        c == "weight_gradient_report" ||
        c == "deform_quality_report" ||
        c == "deform_volume_report" ||
        c == "deform_stretch_map" ||
        c == "deform_twist_report" ||
        c == "deform_joint_report" ||
        c == "pose_stress_test" ||
        c == "deform_compare" ||
        c == "corrective_list" ||
        c == "deform_gate" ||
        c == "deform_audit" ||
        c == "skin_weight_repair" ||
        c == "skin_weight_smooth" ||
        c == "skin_weight_prune" ||
        c == "skin_weight_transfer" ||
        c == "weight_mirror" ||
        c == "deform_correct" ||
        c == "deform_volume_restore" ||
        c == "deform_relax" ||
        c == "corrective_apply" ||
        c == "corrective_remove" ||
        c == "pose_stress_repair" ||
        c == "deform_repair_pass") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["target"] = t[1];
        if (t.size() >= 3) op["bone"] = t[2];
        if (t.size() >= 4 && is_number(t[3])) op["angle"] = to_f(t[3]);
        ops = nlohmann::json::array({op});
        return true;
    }
    // v5 slice 11 — manufacture / CAM.
    // Verbs take target (and second part) as first arguments; full
    // forms via JSON-RPC.
    if (c == "printability_report" ||
        c == "printability_gate" ||
        c == "overhang_report" ||
        c == "wall_thickness_report" ||
        c == "void_report" ||
        c == "min_feature_report" ||
        c == "bed_fit_report" ||
        c == "print_orient_search" ||
        c == "support_plan" ||
        c == "slice_layer_report" ||
        c == "slice_preview" ||
        c == "bridge_report" ||
        c == "tolerance_fit" ||
        c == "material_estimate" ||
        c == "print_time_estimate" ||
        c == "print_compare" ||
        c == "cam_audit" ||
        c == "print_orient_apply" ||
        c == "print_lay_flat" ||
        c == "support_generate" ||
        c == "support_remove" ||
        c == "wall_thicken" ||
        c == "tolerance_repair" ||
        c == "print_split" ||
        c == "print_scale_to_fit" ||
        c == "part_nest" ||
        c == "void_drain_hole" ||
        c == "cam_repair_pass") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["target"] = t[1];
        if (t.size() >= 3) op["other"] = t[2];
        ops = nlohmann::json::array({op});
        return true;
    }
    // v5 slice 15 — cloth & soft-body. Verbs take body/target first.
    if (        c == "cloth_body_list" ||
        c == "cloth_body_inspect" ||
        c == "cloth_quality_report" ||
        c == "cloth_stretch_report" ||
        c == "cloth_shear_report" ||
        c == "cloth_wrinkle_report" ||
        c == "cloth_drape_report" ||
        c == "soft_body_volume" ||
        c == "soft_body_report" ||
        c == "collision_clearance" ||
        c == "membrane_tension" ||
        c == "membrane_flutter_report" ||
        c == "cloth_compare" ||
        c == "cloth_audit" ||
        c == "cloth_gate" ||
        c == "cloth_body_create" ||
        c == "cloth_body_remove" ||
        c == "cloth_body_set" ||
        c == "cloth_preset_apply" ||
        c == "cloth_pin_set" ||
        c == "cloth_drape_run" ||
        c == "cloth_relax" ||
        c == "soft_squash" ||
        c == "soft_inflate" ||
        c == "collision_repair" ||
        c == "membrane_tension_set" ||
        c == "cloth_copy" ||
        c == "cloth_repair_pass" ||
        c == "cloth_self_collision_report" ||
        c == "cloth_self_collision_resolve") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) { op["body"] = t[1]; op["name"] = t[1]; op["target"] = t[1]; }
        if (t.size() >= 3) { op["target"] = t[2]; }
        ops = nlohmann::json::array({op});
        return true;
    }
    // v6 slice 10 — delivery & accessibility. Verbs take
    // profile/node first, second name second.
    if (        c == "delivery_profile_list" ||
        c == "delivery_profile_inspect" ||
        c == "delivery_size_report" ||
        c == "delivery_budget_report" ||
        c == "delivery_platform_fit_report" ||
        c == "delivery_manifest_report" ||
        c == "delivery_dependency_report" ||
        c == "delivery_license_report" ||
        c == "delivery_attribution_report" ||
        c == "delivery_checksum_report" ||
        c == "delivery_readiness_report" ||
        c == "delivery_audit" ||
        c == "delivery_gate" ||
        c == "accessibility_report" ||
        c == "alt_text_coverage_report" ||
        c == "alt_text_inspect" ||
        c == "color_vision_report" ||
        c == "material_contrast_report" ||
        c == "motion_safety_report" ||
        c == "naming_convention_report" ||
        c == "name_charset_report" ||
        c == "scale_plausibility_report" ||
        c == "unit_consistency_report" ||
        c == "accessibility_gate" ||
        c == "delivery_profile_declare" ||
        c == "delivery_profile_remove" ||
        c == "delivery_profile_copy" ||
        c == "delivery_budget_set" ||
        c == "delivery_platform_set" ||
        c == "license_declare" ||
        c == "attribution_add" ||
        c == "attribution_remove" ||
        c == "alt_text_set" ||
        c == "alt_text_clear" ||
        c == "alt_text_generate" ||
        c == "alt_text_generate_all" ||
        c == "naming_repair" ||
        c == "scale_normalize" ||
        c == "color_vision_repair" ||
        c == "material_contrast_repair" ||
        c == "motion_safety_repair" ||
        c == "delivery_manifest_pin" ||
        c == "accessibility_repair_pass" ||
        c == "delivery_repair_pass") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) { op["profile"] = t[1]; op["name"] = t[1]; op["node"] = t[1]; op["target"] = t[1]; }
        if (t.size() >= 3) { op["to"] = t[2]; op["platform"] = t[2]; op["license"] = t[2]; }
        ops = nlohmann::json::array({op});
        return true;
    }
    // v6 slice 9 — quality capstone. Verbs take golden
    // first, metric/second name second.
    if (        c == "golden_list" ||
        c == "golden_inspect" ||
        c == "golden_compare_report" ||
        c == "golden_drift_report" ||
        c == "quality_score_report" ||
        c == "quality_family_rollup_report" ||
        c == "quality_trend_report" ||
        c == "quality_regression_report" ||
        c == "quality_budget_report" ||
        c == "release_readiness_report" ||
        c == "quality_coverage_report" ||
        c == "golden_staleness_report" ||
        c == "quality_waiver_report" ||
        c == "quality_outlier_report" ||
        c == "quality_consistency_report" ||
        c == "quality_evidence_report" ||
        c == "capstone_audit" ||
        c == "capstone_gate" ||
        c == "golden_declare" ||
        c == "golden_declare_from_metrics" ||
        c == "golden_remove" ||
        c == "golden_copy" ||
        c == "golden_repin" ||
        c == "golden_accept_drift" ||
        c == "golden_tolerance_set" ||
        c == "quality_budget_set" ||
        c == "quality_run_record" ||
        c == "quality_waiver_grant" ||
        c == "quality_waiver_revoke" ||
        c == "release_candidate_declare" ||
        c == "quality_name_repair" ||
        c == "quality_orphan_prune" ||
        c == "quality_material_repair" ||
        c == "capstone_repair_pass") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) { op["golden"] = t[1]; op["name"] = t[1]; op["target"] = t[1]; }
        if (t.size() >= 3) { op["metric"] = t[2]; op["to"] = t[2]; op["release"] = t[2]; }
        ops = nlohmann::json::array({op});
        return true;
    }
    // v6 slice 8 — agent collaboration round 2. Verbs take
    // task first, agent/verdict second.
    if (        c == "crew_task_list" ||
        c == "crew_task_inspect" ||
        c == "crew_plan_report" ||
        c == "crew_dependency_report" ||
        c == "crew_claim_conflict_report" ||
        c == "crew_lease_report" ||
        c == "crew_workload_report" ||
        c == "crew_review_report" ||
        c == "crew_consensus_report" ||
        c == "crew_handoff_report" ||
        c == "crew_ownership_report" ||
        c == "crew_blocked_report" ||
        c == "crew_schedule_report" ||
        c == "crew_coverage_report" ||
        c == "crew_stale_report" ||
        c == "crew_quality_report" ||
        c == "crew_audit" ||
        c == "crew_gate" ||
        c == "crew_task_declare" ||
        c == "crew_task_remove" ||
        c == "crew_task_copy" ||
        c == "crew_task_decompose" ||
        c == "crew_task_claim" ||
        c == "crew_task_release" ||
        c == "crew_task_progress" ||
        c == "crew_task_complete" ||
        c == "crew_task_block" ||
        c == "crew_review_submit" ||
        c == "crew_handoff_offer" ||
        c == "crew_handoff_accept" ||
        c == "crew_consensus_vote" ||
        c == "crew_lease_extend" ||
        c == "crew_reassign" ||
        c == "crew_repair_pass") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) { op["task"] = t[1]; op["name"] = t[1]; op["target"] = t[1]; op["topic"] = t[1]; }
        if (t.size() >= 3) { op["agent"] = t[2]; op["verdict"] = t[2]; op["choice"] = t[2]; op["to"] = t[2]; }
        ops = nlohmann::json::array({op});
        return true;
    }
    // v6 slice 7 — water & fluids surface. Verbs take water
    // body first, kind/preset second.
    if (        c == "water_body_list" ||
        c == "water_body_inspect" ||
        c == "waterline_report" ||
        c == "water_surface_report" ||
        c == "wave_spectrum_report" ||
        c == "foam_coverage_report" ||
        c == "flow_field_report" ||
        c == "current_report" ||
        c == "splash_report" ||
        c == "buoyancy_report" ||
        c == "waterline_contact_report" ||
        c == "shoreline_report" ||
        c == "water_clarity_report" ||
        c == "tide_report" ||
        c == "water_volume_report" ||
        c == "ripple_report" ||
        c == "water_sim_report" ||
        c == "water_audit" ||
        c == "water_gate" ||
        c == "water_body_declare" ||
        c == "water_body_remove" ||
        c == "water_body_copy" ||
        c == "water_surface_generate" ||
        c == "water_level_set" ||
        c == "wave_preset_apply" ||
        c == "flow_field_set" ||
        c == "foam_apply" ||
        c == "splash_emit" ||
        c == "ripple_emit" ||
        c == "tide_set" ||
        c == "waterline_repair" ||
        c == "foam_repair" ||
        c == "flow_repair" ||
        c == "water_calm" ||
        c == "water_sim_step" ||
        c == "water_repair_pass") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) { op["water"] = t[1]; op["name"] = t[1]; op["target"] = t[1]; }
        if (t.size() >= 3) { op["kind"] = t[2]; op["preset"] = t[2]; }
        ops = nlohmann::json::array({op});
        return true;
    }
    // v6 slice 6 — architecture & hard-surface. Verbs take
    // building first, style/room/opening second.
    if (        c == "building_list" ||
        c == "building_inspect" ||
        c == "building_intent_report" ||
        c == "building_proportion_report" ||
        c == "floor_plan_report" ||
        c == "room_program_report" ||
        c == "circulation_report" ||
        c == "egress_report" ||
        c == "opening_report" ||
        c == "daylight_report" ||
        c == "sky_visibility_report" ||
        c == "sun_path_report" ||
        c == "direct_sun_report" ||
        c == "ventilation_proxy_report" ||
        c == "structural_grid_report" ||
        c == "facade_rhythm_report" ||
        c == "interior_exterior_report" ||
        c == "modular_kit_report" ||
        c == "clearance_report" ||
        c == "building_audit" ||
        c == "building_gate" ||
        c == "building_declare" ||
        c == "building_remove" ||
        c == "building_copy" ||
        c == "building_generate" ||
        c == "building_intent_set" ||
        c == "room_add" ||
        c == "room_remove" ||
        c == "opening_add" ||
        c == "opening_remove" ||
        c == "modular_kit_apply" ||
        c == "proportion_repair" ||
        c == "circulation_repair" ||
        c == "opening_repair" ||
        c == "facade_rhythm_repair" ||
        c == "building_rescale" ||
        c == "building_repair_pass") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) { op["building"] = t[1]; op["name"] = t[1]; op["target"] = t[1]; }
        if (t.size() >= 3) { op["style"] = t[2]; op["room"] = t[2]; op["opening"] = t[2]; op["purpose"] = t[2]; }
        ops = nlohmann::json::array({op});
        return true;
    }
    // v6 slice 5 — vegetation & organic growth. Verbs take
    // plant first, species/season/mode second.
    if (        c == "vegetation_list" ||
        c == "vegetation_inspect" ||
        c == "growth_model_report" ||
        c == "branch_structure_report" ||
        c == "branch_angle_report" ||
        c == "phyllotaxis_report" ||
        c == "canopy_report" ||
        c == "root_structure_report" ||
        c == "seasonal_state_report" ||
        c == "plant_health_report" ||
        c == "growth_rate_report" ||
        c == "biome_fit_report" ||
        c == "vegetation_spacing_report" ||
        c == "light_competition_report" ||
        c == "pruning_need_report" ||
        c == "branch_crossing_report" ||
        c == "vegetation_audit" ||
        c == "vegetation_gate" ||
        c == "vegetation_declare" ||
        c == "vegetation_remove" ||
        c == "vegetation_copy" ||
        c == "vegetation_grow" ||
        c == "vegetation_age_advance" ||
        c == "season_set" ||
        c == "moisture_set" ||
        c == "vegetation_prune" ||
        c == "branch_angle_repair" ||
        c == "phyllotaxis_repair" ||
        c == "canopy_thin" ||
        c == "root_extend" ||
        c == "vegetation_transplant" ||
        c == "vegetation_tend" ||
        c == "vegetation_grove_plant" ||
        c == "vegetation_repair_pass" ||
        c == "vegetation_light_report" ||
        c == "vegetation_growth_step" ||
        c == "vegetation_grove_growth_step") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) { op["plant"] = t[1]; op["name"] = t[1]; op["target"] = t[1]; }
        if (t.size() >= 3) { op["species"] = t[2]; op["season"] = t[2]; op["mode"] = t[2]; op["biome"] = t[2]; }
        ops = nlohmann::json::array({op});
        return true;
    }
    // v6 slice 4 — destruction & dynamics quality. Verbs take
    // body first, support/second argument second.
    if (        c == "destruction_body_list" ||
        c == "destruction_body_inspect" ||
        c == "fracture_pattern_report" ||
        c == "shard_report" ||
        c == "damage_state_report" ||
        c == "debris_budget_report" ||
        c == "debris_coverage_report" ||
        c == "structural_integrity_report" ||
        c == "collapse_sequence_report" ||
        c == "collapse_prediction_report" ||
        c == "impact_energy_report" ||
        c == "fracture_plausibility_report" ||
        c == "debris_velocity_report" ||
        c == "damage_history_report" ||
        c == "support_load_report" ||
        c == "destruction_audit" ||
        c == "destruction_gate" ||
        c == "reset_readiness_report" ||
        c == "dynamics_stability_report" ||
        c == "destruction_body_declare" ||
        c == "destruction_body_remove" ||
        c == "destruction_body_copy" ||
        c == "fracture_generate" ||
        c == "fracture_refine" ||
        c == "damage_apply" ||
        c == "debris_spawn" ||
        c == "debris_settle" ||
        c == "debris_prune" ||
        c == "support_link_add" ||
        c == "support_link_remove" ||
        c == "collapse_sequence_set" ||
        c == "collapse_step" ||
        c == "fracture_repair" ||
        c == "destruction_reset" ||
        c == "destruction_repair_pass" ||
        c == "debris_contact_report" ||
        c == "debris_contact_resolve") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) { op["body"] = t[1]; op["name"] = t[1]; op["target"] = t[1]; }
        if (t.size() >= 3) { op["support"] = t[2]; op["material"] = t[2]; }
        ops = nlohmann::json::array({op});
        return true;
    }
    // v6 slice 3 — audio-reactive & performance. Verbs take
    // track/clip first, target second.
    if (        c == "audio_track_list" ||
        c == "audio_track_inspect" ||
        c == "audio_envelope_report" ||
        c == "audio_beat_report" ||
        c == "lip_sync_report" ||
        c == "lip_sync_offset_report" ||
        c == "viseme_coverage_report" ||
        c == "beat_alignment_report" ||
        c == "expression_report" ||
        c == "expression_asymmetry_report" ||
        c == "expression_readability_report" ||
        c == "expression_combination_report" ||
        c == "performance_timing_report" ||
        c == "dialogue_overlap_report" ||
        c == "reaction_timing_report" ||
        c == "envelope_correlation_report" ||
        c == "performance_audit" ||
        c == "performance_gate" ||
        c == "audio_track_declare" ||
        c == "audio_track_remove" ||
        c == "audio_track_copy" ||
        c == "audio_wav_analyze" ||
        c == "viseme_preset_apply" ||
        c == "lip_sync_bake" ||
        c == "lip_sync_repair" ||
        c == "beat_accent_add" ||
        c == "beat_snap_repair" ||
        c == "expression_preset_apply" ||
        c == "expression_symmetry_repair" ||
        c == "expression_blend_repair" ||
        c == "envelope_drive_bake" ||
        c == "performance_retime" ||
        c == "reaction_add" ||
        c == "performance_repair_pass") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) { op["track"] = t[1]; op["clip"] = t[1]; op["name"] = t[1]; }
        if (t.size() >= 3) { op["target"] = t[2]; op["emotion"] = t[2]; }
        ops = nlohmann::json::array({op});
        return true;
    }
    // v6 slice 2 — environment & world building. Verbs take
    // terrain/set first, species/biome/path second.
    if (        c == "terrain_measure" ||
        c == "terrain_slope_report" ||
        c == "terrain_elevation_report" ||
        c == "terrain_erosion_report" ||
        c == "terrain_water_report" ||
        c == "scatter_conformance_report" ||
        c == "scatter_density_report" ||
        c == "scatter_spacing_report" ||
        c == "biome_consistency_report" ||
        c == "biome_palette_report" ||
        c == "path_grade_report" ||
        c == "path_connectivity_report" ||
        c == "world_composition_report" ||
        c == "world_sightline_report" ||
        c == "world_scale_report" ||
        c == "world_compare" ||
        c == "world_audit" ||
        c == "world_gate" ||
        c == "terrain_generate" ||
        c == "terrain_erode" ||
        c == "terrain_smooth" ||
        c == "terrain_flatten_area" ||
        c == "terrain_raise_area" ||
        c == "scatter_apply" ||
        c == "scatter_remove" ||
        c == "scatter_repair" ||
        c == "scatter_thin" ||
        c == "biome_repair" ||
        c == "path_lay" ||
        c == "path_grade_repair" ||
        c == "landmark_place" ||
        c == "landmark_remove" ||
        c == "world_preset_apply" ||
        c == "world_repair_pass") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) { op["terrain"] = t[1]; op["set"] = t[1]; op["target"] = t[1]; op["name"] = t[1]; }
        if (t.size() >= 3) { op["species"] = t[2]; op["biome"] = t[2]; op["preset"] = t[2]; op["path"] = t[2]; op["other"] = t[2]; }
        ops = nlohmann::json::array({op});
        return true;
    }
    // v7 slice 5 — rigging domain. Verbs take target/clip first.
    if (        c == "constraint_offset_report" ||
        c == "constraint_stack_report" ||
        c == "pose_delta_report" ||
        c == "ik_reach_report" ||
        c == "ik_chain_audit" ||
        c == "bone_path_report" ||
        c == "bone_path_compare" ||
        c == "bone_coverage_report" ||
        c == "pose_snapshot_compare" ||
        c == "bone_stretch_report" ||
        c == "rig_domain_audit" ||
        c == "constraint_stack_repair" ||
        c == "pose_commit_rest" ||
        c == "breakdown_pose_synthesize" ||
        c == "constraint_transfer" ||
        c == "pose_transfer" ||
        c == "rig_domain_repair_pass") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) { op["target"] = t[1]; op["clip"] = t[1]; op["name"] = t[1]; op["from"] = t[1]; op["constraint"] = t[1]; }
        if (t.size() >= 3) { op["to"] = t[2]; op["clip_b"] = t[2]; }
        ops = nlohmann::json::array({op});
        return true;
    }
    // v8 slice 5 — rigging round 2. Verbs take target/clip first.
    if (        c == "constraint_residual_report" ||
        c == "constraint_dependency_audit" ||
        c == "constraint_influence_report" ||
        c == "rest_bind_audit" ||
        c == "ik_solve_verify" ||
        c == "bone_axis_report" ||
        c == "pose_symmetry_report" ||
        c == "bone_hierarchy_report" ||
        c == "bone_motion_census" ||
        c == "pose_range_report" ||
        c == "control_rig_audit" ||
        c == "rig_round2_audit" ||
        c == "constraint_bake_pass" ||
        c == "rest_bind_repair" ||
        c == "pose_symmetry_repair" ||
        c == "bone_stretch_repair") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) { op["target"] = t[1]; op["clip"] = t[1]; op["name"] = t[1]; op["constraint"] = t[1]; op["source"] = t[1]; }
        ops = nlohmann::json::array({op});
        return true;
    }
    // v7 slice 6 — physics & simulation caches. Verbs take cache/body first.
    if (        c == "sim_cache_list" ||
        c == "sim_cache_inspect" ||
        c == "sim_cache_integrity_report" ||
        c == "sim_cache_staleness_report" ||
        c == "sim_cache_frame_report" ||
        c == "sim_cache_compare" ||
        c == "sim_cache_replay_verify" ||
        c == "solver_state_audit" ||
        c == "mass_property_report" ||
        c == "momentum_energy_report" ||
        c == "sim_budget_report" ||
        c == "physics_domain_audit" ||
        c == "sim_cache_bake" ||
        c == "sim_cache_repair" ||
        c == "sim_cache_prune" ||
        c == "physics_domain_repair_pass" ||
        c == "sim_cache_coverage_report" ||
        c == "sim_cache_storage_estimate" ||
        c == "sim_cache_determinism_report" ||
        c == "sim_cache_temporal_report" ||
        c == "fluid_stage_audit" ||
        c == "dynamic_paint_audit" ||
        c == "physics_round2_audit" ||
        c == "rigidbody_keyframe_bake_solve") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) { op["cache"] = t[1]; op["name"] = t[1]; op["body"] = t[1]; op["target"] = t[1]; op["source"] = t[1]; op["water"] = t[1]; op["cutter"] = t[1]; }
        if (t.size() >= 3) { op["other"] = t[2]; op["kind"] = t[2]; }
        ops = nlohmann::json::array({op});
        return true;
    }
    // v7 slice 7 — mesh editing domain. Verbs take target first,
    // attribute/source second.
    if (        c == "mesh_attribute_list" ||
        c == "mesh_attribute_report" ||
        c == "mesh_topology_census" ||
        c == "mesh_valence_report" ||
        c == "mesh_face_quality_report" ||
        c == "mesh_edge_length_report" ||
        c == "mesh_island_report" ||
        c == "mesh_symmetry_report" ||
        c == "mesh_dihedral_report" ||
        c == "mesh_normal_deviation_report" ||
        c == "mesh_quad_pairing_report" ||
        c == "mesh_domain_audit" ||
        c == "mesh_attribute_declare" ||
        c == "mesh_attribute_convert_domain" ||
        c == "mesh_attribute_repair" ||
        c == "mesh_quad_reconstruct" ||
        c == "mesh_sharp_edge_split" ||
        c == "mesh_domain_repair_pass" ||
        c == "mesh_corner_colour_audit" ||
        c == "mesh_split_normal_audit" ||
        c == "mesh_knife_projection_audit" ||
        c == "mesh_rip_seam_audit" ||
        c == "mesh_duplicate_vertex_audit" ||
        c == "mesh_circularize_deviation_report" ||
        c == "mesh_round2_audit" ||
        c == "mesh_split_normal_repair_solve") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) { op["target"] = t[1]; }
        if (t.size() >= 3) { op["attribute"] = t[2]; op["source"] = t[2]; op["to"] = t[2]; op["axis"] = t[2]; op["cutter"] = t[2]; op["layer"] = t[2]; }
        ops = nlohmann::json::array({op});
        return true;
    }
    // v7 slice 8 — curves/text/metaballs domain. Verbs take the
    // curve/set/cloud first, other/name_out second.
    if (        c == "curve_curvature_report" ||
        c == "curve_continuity_report" ||
        c == "curve_self_intersection_report" ||
        c == "curve_parameterization_report" ||
        c == "curve_tube_audit" ||
        c == "text_layout_report" ||
        c == "text_fit_report" ||
        c == "metaball_topology_report" ||
        c == "metaball_blend_report" ||
        c == "cloud_mass_report" ||
        c == "curve_domain_audit" ||
        c == "curve_resample" ||
        c == "curve_fair" ||
        c == "curve_endpoint_join" ||
        c == "metaball_threshold_solve" ||
        c == "curve_domain_repair_pass" ||
        c == "curve_torsion_report" ||
        c == "curve_proximity_report" ||
        c == "curve_frame_report" ||
        c == "text_wrap_report" ||
        c == "metaball_surface_report" ||
        c == "metaball_carve_report" ||
        c == "cloud_transmittance_report" ||
        c == "curve_round2_audit" ||
        c == "text_depth_solve" ||
        c == "curve_split_solve" ||
        c == "curve_simplify_solve" ||
        c == "curve_close_solve" ||
        c == "metaball_centroid_solve" ||
        c == "curve_round2_repair_pass") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) { op["curve"] = t[1]; op["set"] = t[1]; op["cloud"] = t[1]; op["target"] = t[1]; op["text"] = t[1]; }
        if (t.size() >= 3) { op["other"] = t[2]; op["name_out"] = t[2]; }
        ops = nlohmann::json::array({op});
        return true;
    }
    // v7 slice 9 — objects & transforms domain. Verbs take target
    // first, other/reference/parent second.
    if (        c == "transform_health_report" ||
        c == "hierarchy_report" ||
        c == "world_bounds_report" ||
        c == "object_overlap_report" ||
        c == "origin_offset_report" ||
        c == "instance_sharing_report" ||
        c == "transform_distance_report" ||
        c == "placement_audit" ||
        c == "subtree_mass_report" ||
        c == "naming_audit" ||
        c == "object_domain_audit" ||
        c == "reparent_preserve_world" ||
        c == "transform_mirror_normalize" ||
        c == "object_ground_snap" ||
        c == "object_align_bounds" ||
        c == "object_distribute" ||
        c == "mesh_unshare" ||
        c == "object_domain_repair_pass" ||
        c == "object_type_census_report" ||
        c == "transform_inheritance_report" ||
        c == "object_dependency_report" ||
        c == "pivot_orientation_report" ||
        c == "object_proximity_report" ||
        c == "object_alignment_audit" ||
        c == "export_manifest_report" ||
        c == "light_probe_coverage_report" ||
        c == "object_round2_audit" ||
        c == "instance_realize_solve" ||
        c == "object_scale_bake_solve" ||
        c == "transform_reset_solve" ||
        c == "object_grid_snap_solve" ||
        c == "object_copy_transform_solve" ||
        c == "object_round2_repair_pass") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) { op["target"] = t[1]; }
        if (t.size() >= 3) { op["other"] = t[2]; op["reference"] = t[2]; op["parent"] = t[2]; op["source"] = t[2]; }
        ops = nlohmann::json::array({op});
        return true;
    }
    // v7 slice 10 — node graphs domain. Verbs take graph first,
    // param second.
    if (        c == "graph_topology_report" ||
        c == "graph_socket_audit" ||
        c == "graph_parameter_audit" ||
        c == "graph_group_dependency_report" ||
        c == "graph_cost_report" ||
        c == "graph_param_sweep" ||
        c == "shader_topology_report" ||
        c == "shader_socket_audit" ||
        c == "shader_value_range_report" ||
        c == "graph_domain_audit" ||
        c == "graph_dead_node_prune" ||
        c == "graph_link_repair" ||
        c == "shader_dead_node_prune" ||
        c == "shader_link_repair" ||
        c == "graph_domain_repair_pass" ||
        c == "graph_output_sensitivity_report" ||
        c == "graph_equivalence_report" ||
        c == "graph_determinism_report" ||
        c == "graph_scene_reference_audit" ||
        c == "graph_instance_census_report" ||
        c == "shader_equivalence_report" ||
        c == "shader_sensitivity_report") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) { op["graph"] = t[1]; }
        if (t.size() >= 3) { op["param"] = t[2]; }
        ops = nlohmann::json::array({op});
        return true;
    }
    // v7 slice 11 — animation depth domain. Verbs take clip first,
    // node second.
    if (        c == "clip_census_report" ||
        c == "track_key_audit" ||
        c == "clip_timing_report" ||
        c == "clip_extrapolation_report" ||
        c == "driver_graph_audit" ||
        c == "nla_stack_audit" ||
        c == "clip_coverage_report" ||
        c == "anim_domain_audit" ||
        c == "clip_key_clean" ||
        c == "clip_track_transfer" ||
        c == "clip_merge" ||
        c == "clip_envelope_key" ||
        c == "nla_strip_repair" ||
        c == "driver_repair" ||
        c == "anim_domain_repair_pass" ||
        c == "clip_bake_deviation_report" ||
        c == "clip_reference_audit" ||
        c == "track_overshoot_report" ||
        c == "nla_blend_sample_report" ||
        c == "driver_sensitivity_report" ||
        c == "clip_adaptive_bake_solve" ||
        c == "clip_reference_replace_solve" ||
        c == "clip_time_reverse_solve") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) { op["clip"] = t[1]; op["from"] = t[1]; }
        if (t.size() >= 3) { op["node"] = t[2]; op["to"] = t[2]; }
        ops = nlohmann::json::array({op});
        return true;
    }
    // v7 slice 12 — motion tracking & masking domain. Verbs take
    // track record first, mask/name second.
    if (        c == "track_record_list" ||
        c == "track_quality_report" ||
        c == "track_coverage_report" ||
        c == "track_outlier_report" ||
        c == "stabilization_report" ||
        c == "bundle_cloud_report" ||
        c == "mask_coverage_report" ||
        c == "tracking_domain_audit" ||
        c == "track_clean" ||
        c == "track_gap_fill" ||
        c == "track_smooth" ||
        c == "track_average_synthesize" ||
        c == "mask_declare" ||
        c == "mask_transform" ||
        c == "tracking_domain_repair_pass" ||
        c == "track_velocity_report" ||
        c == "track_gap_report" ||
        c == "track_drift_report" ||
        c == "track_pair_report" ||
        c == "mask_overlap_report" ||
        c == "mask_point_report" ||
        c == "stabilization_solve" ||
        c == "mask_simplify_solve") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) { op["track"] = t[1]; op["mask"] = t[1]; op["name"] = t[1]; }
        if (t.size() >= 3) { op["into"] = t[2]; op["a"] = t[2]; }
        if (t.size() >= 4) { op["b"] = t[3]; }
        if (c == "mask_overlap_report") {
            if (t.size() >= 2) op["a"] = t[1];
            if (t.size() >= 3) op["b"] = t[2];
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    // v7 slice 13 — materials, textures & rendering domain. Verbs
    // take material/texture first, second name second.
    if (        c == "material_census_report" ||
        c == "material_compare_report" ||
        c == "texture_census_report" ||
        c == "texture_sample_report" ||
        c == "texture_histogram_report" ||
        c == "texture_tileability_report" ||
        c == "material_energy_report" ||
        c == "render_readiness_report" ||
        c == "material_domain_audit" ||
        c == "material_transfer" ||
        c == "material_variant_synthesize" ||
        c == "texture_resize_solve" ||
        c == "texture_tile_repair" ||
        c == "reference_plane_declare" ||
        c == "material_domain_repair_pass" ||
        c == "material_palette_report" ||
        c == "material_slot_report" ||
        c == "texture_mipmap_report" ||
        c == "texture_contrast_report" ||
        c == "render_cost_report" ||
        c == "texture_blur_solve" ||
        c == "texture_levels_solve" ||
        c == "material_blend_synthesize") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) { op["material"] = t[1]; op["texture"] = t[1]; op["a"] = t[1]; op["from"] = t[1]; }
        if (t.size() >= 3) { op["b"] = t[2]; op["to"] = t[2]; op["name"] = t[2]; op["into"] = t[2]; }
        if (c == "material_blend_synthesize") { op.erase("name"); op.erase("into"); }
        ops = nlohmann::json::array({op});
        return true;
    }
    // v7 slice 14 — sequencer + grease pencil domains. Verbs take
    // strip/stroke first, second name (mask/b/group/out) second.
    if (        c == "seq_retiming_report" ||
        c == "seq_transition_report" ||
        c == "seq_render_plan_report" ||
        c == "seq_domain_audit" ||
        c == "stroke_census_report" ||
        c == "stroke_geometry_report" ||
        c == "seq_retiming_solve" ||
        c == "seq_transition_solve" ||
        c == "seq_mask_attach" ||
        c == "seq_strip_transform_solve" ||
        c == "seq_group_shift_solve" ||
        c == "seq_domain_repair_pass" ||
        c == "stroke_declare" ||
        c == "stroke_interpolate_synthesize" ||
        c == "stroke_simplify_solve" ||
        c == "stroke_repair_pass" ||
        c == "seq_frame_stack_report" ||
        c == "seq_channel_load_report" ||
        c == "seq_audio_mix_report" ||
        c == "stroke_layer_timing_report" ||
        c == "stroke_pressure_profile_report" ||
        c == "seq_gap_fill_solve" ||
        c == "seq_rendersize_solve" ||
        c == "stroke_cap_solve" ||
        c == "stroke_bake_transform_solve") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) { op["strip"] = t[1]; op["stroke"] = t[1]; op["a"] = t[1]; op["group"] = t[1]; op["name"] = t[1]; op["layer"] = t[1]; }
        if (t.size() >= 3) { op["b"] = t[2]; op["mask"] = t[2]; op["out"] = t[2]; op["cap"] = t[2]; op["into"] = t[2]; }
        ops = nlohmann::json::array({op});
        return true;
    }
    // v7 slice 15 — final domains. Verbs take target first, layer second.
    if (        c == "sculpt_accel_audit" ||
        c == "paint_coverage_report" ||
        c == "script_audit" ||
        c == "script_normalize_solve" ||
        c == "capability_manifest_audit" ||
        c == "capability_manifest_repair" ||
        c == "attribute_table_query" ||
        c == "final_domain_audit" ||
        c == "sculpt_mask_cavity_declare" ||
        c == "sculpt_mask_extract" ||
        c == "sculpt_mask_filter_solve" ||
        c == "sculpt_filter_solve" ||
        c == "sculpt_pivot_solve" ||
        c == "paint_layer_declare" ||
        c == "paint_stencil_solve" ||
        c == "paint_stroke_solve" ||
        c == "uv_projection_deviation_report" ||
        c == "sculpt_base_drift_report" ||
        c == "sculpt_symmetry_report" ||
        c == "paint_palette_report" ||
        c == "attribute_column_stats_report" ||
        c == "attribute_outlier_report" ||
        c == "script_dependency_report" ||
        c == "capability_manifest_diff_report" ||
        c == "asset_tag_audit" ||
        c == "audio_frame_cache_report" ||
        c == "remainder_domain_audit" ||
        c == "uv_region_fit_solve" ||
        c == "sculpt_symmetry_solve" ||
        c == "paint_quantize_solve" ||
        c == "paint_layer_blend_solve" ||
        c == "attribute_clamp_solve") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) { op["target"] = t[1]; op["name"] = t[1]; op["track"] = t[1]; op["attribute"] = t[1]; op["a"] = t[1]; }
        if (t.size() >= 3) { op["layer"] = t[2]; op["mask_layer"] = t[2]; op["b"] = t[2]; op["into"] = t[2]; }
        ops = nlohmann::json::array({op});
        return true;
    }
    // v6 slice 1 — animation depth. Verbs take clip first, target second.
    if (        c == "motion_quality_report" ||
        c == "motion_arc_report" ||
        c == "motion_spacing_report" ||
        c == "motion_velocity_report" ||
        c == "motion_acceleration_report" ||
        c == "motion_anticipation_report" ||
        c == "motion_followthrough_report" ||
        c == "foot_slide_report" ||
        c == "foot_contact_report" ||
        c == "loop_quality_report" ||
        c == "loop_seam_report" ||
        c == "retarget_fidelity_report" ||
        c == "timing_chart_report" ||
        c == "motion_hold_report" ||
        c == "motion_symmetry_report" ||
        c == "motion_energy_report" ||
        c == "motion_compare" ||
        c == "motion_audit" ||
        c == "motion_gate" ||
        c == "motion_smooth_repair" ||
        c == "motion_arc_repair" ||
        c == "motion_spacing_repair" ||
        c == "motion_anticipation_add" ||
        c == "motion_followthrough_add" ||
        c == "foot_slide_repair" ||
        c == "loop_repair" ||
        c == "motion_retarget_apply" ||
        c == "timing_retime" ||
        c == "motion_hold_add" ||
        c == "motion_ease_apply" ||
        c == "motion_key_reduce" ||
        c == "motion_bake_sampled" ||
        c == "motion_mirror_clip" ||
        c == "motion_repair_pass") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) { op["clip"] = t[1]; op["name"] = t[1]; }
        if (t.size() >= 3) { op["target"] = t[2]; op["other"] = t[2]; op["target_clip"] = t[2]; }
        ops = nlohmann::json::array({op});
        return true;
    }
    // v5 slice 14 — grooming. Verbs take field/target first.
    if (        c == "groom_field_list" ||
        c == "groom_field_inspect" ||
        c == "groom_coverage_report" ||
        c == "groom_flow_report" ||
        c == "groom_density_report" ||
        c == "groom_bald_report" ||
        c == "groom_direction_break_report" ||
        c == "groom_state_report" ||
        c == "groom_silhouette_report" ||
        c == "groom_shell_report" ||
        c == "groom_compare" ||
        c == "groom_audit" ||
        c == "groom_gate" ||
        c == "groom_field_create" ||
        c == "groom_field_remove" ||
        c == "groom_field_set" ||
        c == "groom_target_set" ||
        c == "groom_preset_apply" ||
        c == "groom_state_apply" ||
        c == "groom_flow_align" ||
        c == "groom_density_equalize" ||
        c == "groom_bald_repair" ||
        c == "groom_length_set" ||
        c == "groom_blend" ||
        c == "groom_copy" ||
        c == "fur_shell_bake" ||
        c == "fur_fin_bake" ||
        c == "groom_repair_pass" ||
        c == "strand_census_report" ||
        c == "strand_material_audit" ||
        c == "hair_card_readiness_report" ||
        c == "strand_density_report" ||
        c == "strand_material_share_solve" ||
        c == "hair_card_material_solve" ||
        c == "strand_detach_solve" ||
        c == "hair_card_generate_solve" ||
        c == "hair_card_uv_report" ||
        c == "hair_card_render_verify" ||
        c == "strand_batch_solve" ||
        c == "strand_cost_report" ||
        c == "strand_lod_solve") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) { op["field"] = t[1]; op["name"] = t[1]; op["target"] = t[1]; op["prefix"] = t[1]; }
        if (t.size() >= 3) { op["target"] = t[2]; op["material"] = t[2]; }
        ops = nlohmann::json::array({op});
        return true;
    }
    // v5 slice 13 — neural depth. Verbs take target/path first.
    if (        c == "neural_brief_inspect" ||
        c == "neural_brief_list" ||
        c == "neural_prompt_compile" ||
        c == "neural_seed_plan" ||
        c == "neural_conformance_report" ||
        c == "neural_palette_report" ||
        c == "neural_pattern_report" ||
        c == "neural_detail_scale_report" ||
        c == "neural_defect_report" ||
        c == "neural_style_score" ||
        c == "neural_variation_rank" ||
        c == "neural_variation_compare" ||
        c == "generation_provenance" ||
        c == "neural_repro_check" ||
        c == "neural_gate" ||
        c == "neural_audit" ||
        c == "neural_brief_create" ||
        c == "neural_brief_remove" ||
        c == "neural_texture_direct" ||
        c == "neural_style_transfer_measured" ||
        c == "neural_variation_set" ||
        c == "neural_variation_select" ||
        c == "neural_inpaint_repair" ||
        c == "neural_texture_grade" ||
        c == "neural_seam_repair" ||
        c == "neural_provenance_record" ||
        c == "neural_gate_record" ||
        c == "neural_repair_pass") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) { op["target"] = t[1]; op["image"] = t[1]; op["brief"] = t[1]; }
        ops = nlohmann::json::array({op});
        return true;
    }
    // v5 slice 12 — interop verification + scene/lighting intelligence.
    // Verbs take target as first argument; full forms via JSON-RPC.
    if (c == "interop_roundtrip" ||
        c == "interop_loss_report" ||
        c == "engine_profile_list" ||
        c == "engine_profile_check" ||
        c == "scene_composition_report" ||
        c == "focal_hierarchy_report" ||
        c == "sight_line_report" ||
        c == "scale_consistency_report" ||
        c == "lighting_coverage_report" ||
        c == "lighting_contrast_report" ||
        c == "lighting_shadow_report" ||
        c == "lighting_score" ||
        c == "camera_framing_check" ||
        c == "shot_list_check" ||
        c == "framing_suggest" ||
        c == "scene_audit" ||
        c == "scene_gate" ||
        c == "lighting_three_point" ||
        c == "lighting_design_pass" ||
        c == "lighting_balance" ||
        c == "lighting_rig_remove" ||
        c == "camera_frame_subject" ||
        c == "shot_list_apply" ||
        c == "composition_arrange" ||
        c == "focal_emphasize" ||
        c == "interop_prepare" ||
        c == "interop_bake_detail" ||
        c == "scene_repair_pass") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["target"] = t[1];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "pixel_pick") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 3 && is_number(t[1]) && is_number(t[2])) {
            op["x"] = to_f(t[1]);
            op["y"] = to_f(t[2]);
        }
        ops = nlohmann::json::array({op});
        return true;
    }
    // v5 slice 3 — agent protocol depth + domain verification.
    // Verbs take the obvious first argument (actor or id); full
    // parameters (op batches, steps, specs) go through JSON-RPC.
    if (c == "session_handoff" || c == "txn_begin" ||
        c == "presence_heartbeat" || c == "touch_conflicts") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["actor"] = t[1];
        if (c == "touch_conflicts" && t.size() >= 3)
            op["objects"] = nlohmann::json::array({t[2]});
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "session_resume" || c == "txn_apply" || c == "txn_commit" ||
        c == "txn_rollback" || c == "txn_status" || c == "work_run" ||
        c == "work_status") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["id"] = t[1];
        if (t.size() >= 3) op["actor"] = t[2];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "session_digest" || c == "cap_negotiate" ||
        c == "verify_rig_check" || c == "verify_rig_gate" ||
        c == "verify_rig_repair" || c == "verify_anim_check" ||
        c == "verify_anim_gate" || c == "verify_anim_repair" ||
        c == "verify_material_check" || c == "verify_material_gate" ||
        c == "verify_material_repair" || c == "verify_physics_check" ||
        c == "verify_physics_gate" || c == "verify_physics_repair" ||
        c == "verify_seq_check" || c == "verify_seq_gate" ||
        c == "verify_seq_repair") {
        ops = nlohmann::json::array({{{"op", c}}});
        return true;
    }
    if (c == "idem_apply" || c == "idem_receipt") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["key"] = t[1];
        ops = nlohmann::json::array({op});
        return true;
    }
    if (c == "work_submit") {
        nlohmann::json op = {{"op", c}};
        if (t.size() >= 2) op["actor"] = t[1];
        ops = nlohmann::json::array({op});
        return true;
    }
    return false;
}

struct ColorWord {
    const char* n;
    Vec3 c;
};

bool nl_intent(const std::string& line, Document& doc, nlohmann::json& ops) {
    std::string s = lower_copy(line);
    Vec3 col{0.72f, 0.73f, 0.76f};
    bool has_color = false;
    static const ColorWord kColors[] = {
        {"red", {0.82f, 0.18f, 0.14f}},     {"orange", {0.90f, 0.45f, 0.16f}},
        {"yellow", {0.93f, 0.80f, 0.22f}},  {"green", {0.28f, 0.62f, 0.32f}},
        {"blue", {0.22f, 0.42f, 0.82f}},    {"cyan", {0.22f, 0.72f, 0.78f}},
        {"purple", {0.52f, 0.28f, 0.72f}},  {"magenta", {0.78f, 0.22f, 0.58f}},
        {"pink", {0.90f, 0.48f, 0.62f}},    {"white", {0.92f, 0.92f, 0.94f}},
        {"black", {0.08f, 0.08f, 0.09f}},   {"gray", {0.55f, 0.56f, 0.58f}},
        {"grey", {0.55f, 0.56f, 0.58f}},    {"gold", {0.83f, 0.65f, 0.22f}},
        {"silver", {0.75f, 0.76f, 0.80f}},  {"brown", {0.45f, 0.28f, 0.16f}},
        {"kiln", {0.88f, 0.42f, 0.18f}},    {"ember", {0.85f, 0.28f, 0.12f}},
    };
    std::string color_word;
    for (auto& cw : kColors) {
        if (s.find(cw.n) != std::string::npos) {
            col = cw.c;
            has_color = true;
            color_word = cw.n;
            break;
        }
    }

    auto find_existing = [&]() -> std::string {
        for (const auto& n : doc.scene.nodes) {
            if (s.find(lower_copy(n.name)) != std::string::npos) return n.name;
        }
        return {};
    };

    PrimType prim;
    bool has_prim = false;
    const char* prim_words[] = {"cube", "box", "sphere", "ball", "plane", "ground", "floor",
                                "cylinder", "tube", "cone", "torus", "donut", "doughnut"};
    std::string prim_tok;
    for (const char* w : prim_words) {
        if (s.find(w) != std::string::npos) {
            parse_prim(w, prim);
            prim_tok = w;
            has_prim = true;
            break;
        }
    }

    Vec3 size{1, 1, 1};
    if (s.find("tiny") != std::string::npos) size = {0.25f, 0.25f, 0.25f};
    else if (s.find("small") != std::string::npos) size = {0.5f, 0.5f, 0.5f};
    else if (s.find("large") != std::string::npos || s.find("big") != std::string::npos) size = {2.5f, 2.5f, 2.5f};
    else if (s.find("huge") != std::string::npos) size = {6, 6, 6};

    bool create_like = s.find("add") != std::string::npos || s.find("create") != std::string::npos ||
                       s.find("make") != std::string::npos || s.find("spawn") != std::string::npos ||
                       s.find("put") != std::string::npos || s.find("place") != std::string::npos;

    if (create_like && (s.find("camera") != std::string::npos)) {
        ops = nlohmann::json::array({{{"op", "create"}, {"primitive", "camera"}}});
        return true;
    }
    if (create_like && (s.find("sun") != std::string::npos || s.find("light") != std::string::npos ||
                        s.find("spot") != std::string::npos)) {
        std::string p = s.find("spot") != std::string::npos    ? "spot"
                        : s.find("point") != std::string::npos ? "point"
                                                               : "sun";
        ops = nlohmann::json::array({{{"op", "create"}, {"primitive", p}}});
        return true;
    }

    if (has_prim && (create_like || doc.scene.nodes.empty() || s.find("a ") != std::string::npos ||
                     s.find("an ") != std::string::npos)) {
        if (prim == PrimType::Plane) {
            size = {size.x * 4, 1, size.z * 4};
            if (s.find("ground") != std::string::npos || s.find("floor") != std::string::npos) size = {12, 1, 12};
        }
        nlohmann::json op = {{"op", "create"}, {"primitive", prim_name(prim)}, {"size", vecj(size)}};
        if (has_color) op["albedo"] = vecj(col);
        if (prim != PrimType::Plane) {
            op["translation"] = vecj({0, size.y * 0.5f, 0});
        }
        ops = nlohmann::json::array({op});
        if (s.find("on a") != std::string::npos && s.find("plane") == std::string::npos &&
            s.find("ground") != std::string::npos) {
            ops.push_back({{"op", "create"},
                           {"primitive", "plane"},
                           {"name", "Ground"},
                           {"size", {12, 1, 12}},
                           {"albedo", {0.42, 0.43, 0.45}}});
        }
        return true;
    }

    std::string target = find_existing();
    if (target.empty() && doc.scene.selection >= 0 &&
        doc.scene.selection < static_cast<int>(doc.scene.nodes.size()))
        target = doc.scene.nodes[doc.scene.selection].name;

    auto region_in = [&]() -> std::string {
        const char* rs[] = {"top", "bottom", "left", "right", "front", "back"};
        for (const char* r : rs)
            if (s.find(r) != std::string::npos) return r;
        return {};
    };
    auto amount_in = [&](float d) {
        auto by = s.find(" by ");
        if (by != std::string::npos) {
            auto rest = split_ws(s.substr(by + 1));
            if (rest.size() >= 2 && is_number(rest[1])) return to_f(rest[1]);
        }
        auto toks = split_ws(s);
        for (auto it = toks.rbegin(); it != toks.rend(); ++it)
            if (is_number(*it)) return to_f(*it);
        return d;
    };

    std::string region = region_in();
    if (s.find("loop cut") != std::string::npos || s.find("loopcut") != std::string::npos ||
        s.find("cut loop") != std::string::npos) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "loop_cut";
        op["cuts"] = std::max(1, int(amount_in(1)));
        if (s.find("vertical") != std::string::npos || s.find(" y") != std::string::npos) op["axis"] = "y";
        else if (s.find("horizontal") != std::string::npos) op["axis"] = "x";
        ops = nlohmann::json::array({op});
        return true;
    }
    if (s.find("bevel") != std::string::npos || s.find("chamfer") != std::string::npos) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "bevel";
        op["amount"] = amount_in(0.12f);
        if (!region.empty()) op["region"] = region;
        ops = nlohmann::json::array({op});
        return true;
    }
    if (s.find("subdivide") != std::string::npos || s.find("subdiv") != std::string::npos) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "subdivide";
        op["cuts"] = std::max(1, int(amount_in(1)));
        if (!region.empty()) op["region"] = region;
        ops = nlohmann::json::array({op});
        return true;
    }
    if (s.find("merge") != std::string::npos) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "merge";
        if (!region.empty()) op["region"] = region;
        ops = nlohmann::json::array({op});
        return true;
    }
    if (s.find("weld") != std::string::npos) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "weld";
        op["distance"] = amount_in(0.001f);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (s.find("tpose") != std::string::npos || s.find("t-pose") != std::string::npos ||
        s.find("t pose") != std::string::npos) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "rig";
        op["kind"] = "biped";
        op["pose"] = "tpose";
        ops = nlohmann::json::array({op});
        return true;
    }
    if (s.find("apose") != std::string::npos || s.find("a-pose") != std::string::npos ||
        s.find("a pose") != std::string::npos) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "rig";
        op["kind"] = "biped";
        op["pose"] = "apose";
        ops = nlohmann::json::array({op});
        return true;
    }
    if (s.find("quadruped") != std::string::npos || s.find("animal rig") != std::string::npos) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "rig";
        op["kind"] = "quadruped";
        ops = nlohmann::json::array({op});
        return true;
    }
    if (s.find("face rig") != std::string::npos || s.find("facial") != std::string::npos) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "rig";
        op["kind"] = "face";
        ops = nlohmann::json::array({op});
        return true;
    }
    if (s.find("bind") != std::string::npos) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "bind";
        ops = nlohmann::json::array({op});
        return true;
    }
    if (s.find("fill") != std::string::npos || s.find("cap the") != std::string::npos) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "fill";
        ops = nlohmann::json::array({op});
        return true;
    }
    if (s.find("mirror") != std::string::npos) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "mirror";
        if (s.find(" y") != std::string::npos || s.find("vertical") != std::string::npos) op["axis"] = "y";
        else if (s.find(" z") != std::string::npos) op["axis"] = "z";
        else op["axis"] = "x";
        ops = nlohmann::json::array({op});
        return true;
    }
    if (s.find("solidify") != std::string::npos || s.find("thicken") != std::string::npos ||
        s.find("shell") != std::string::npos) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "solidify";
        op["thickness"] = amount_in(0.08f);
        ops = nlohmann::json::array({op});
        return true;
    }
    if (s.find("array") != std::string::npos) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "array";
        op["count"] = std::max(2, int(amount_in(3)));
        if (s.find(" y") != std::string::npos) op["axis"] = "y";
        else if (s.find(" z") != std::string::npos) op["axis"] = "z";
        else op["axis"] = "x";
        ops = nlohmann::json::array({op});
        return true;
    }
    if (s.find("spin") != std::string::npos || s.find("revolve") != std::string::npos ||
        s.find("lathe") != std::string::npos) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "spin";
        op["steps"] = std::max(2, int(amount_in(8)));
        if (s.find(" x") != std::string::npos) op["axis"] = "x";
        else if (s.find(" z") != std::string::npos) op["axis"] = "z";
        else op["axis"] = "y";
        ops = nlohmann::json::array({op});
        return true;
    }
    if (s.find("bridge") != std::string::npos) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "bridge";
        ops = nlohmann::json::array({op});
        return true;
    }
    if (s.find("join") != std::string::npos && !target.empty()) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "join";
        auto toks = split_ws(s);
        std::string other;
        for (size_t i = 0; i < toks.size(); ++i) {
            if (lower_copy(toks[i]) == "and" && i + 1 < toks.size()) other = toks[i + 1];
            if (lower_copy(toks[i]) == "join" && i + 1 < toks.size() && other.empty()) {
                int f = doc.scene.find_node(toks[i + 1]);
                if (f >= 0 && toks[i + 1] != target) other = toks[i + 1];
            }
        }
        if (other.empty()) return false;
        op["other"] = other;
        if (!target.empty()) op["target"] = target;
        ops = nlohmann::json::array({op});
        return true;
    }
    if (s.find("ground") != std::string::npos || s.find("sit on") != std::string::npos ||
        s.find("floor it") != std::string::npos) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "ground";
        if (!target.empty()) op["target"] = target;
        ops = nlohmann::json::array({op});
        return true;
    }
    if (s.find("origin") != std::string::npos) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "origin";
        if (!target.empty()) op["target"] = target;
        ops = nlohmann::json::array({op});
        return true;
    }
    if (s.find("edge loop") != std::string::npos || s.find("loop of edges") != std::string::npos) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "select_edge_loop";
        if (!region.empty()) op["region"] = region;
        ops = nlohmann::json::array({op});
        return true;
    }
    if (s.find("edge ring") != std::string::npos) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "select_edge_ring";
        ops = nlohmann::json::array({op});
        return true;
    }

    if (s.find("extrude") != std::string::npos || s.find("pull") != std::string::npos) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "extrude";
        op["amount"] = amount_in(0.4f);
        if (!region.empty()) op["region"] = region;
        ops = nlohmann::json::array({op});
        return true;
    }
    if (s.find("inset") != std::string::npos) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "inset";
        op["amount"] = amount_in(0.15f);
        if (!region.empty()) op["region"] = region;
        ops = nlohmann::json::array({op});
        return true;
    }
    if ((s.find("select") != std::string::npos) &&
        (s.find("vert") != std::string::npos || s.find("vertex") != std::string::npos)) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "select_verts";
        if (!target.empty()) op["target"] = target;
        if (!region.empty()) op["region"] = region;
        ops = nlohmann::json::array({op});
        return true;
    }
    if ((s.find("select") != std::string::npos) &&
        (s.find("face") != std::string::npos || !region.empty())) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "select_faces";
        if (!target.empty()) op["target"] = target;
        if (!region.empty()) op["region"] = region;
        ops = nlohmann::json::array({op});
        return true;
    }

    if (!target.empty() && has_color &&
        (s.find("color") != std::string::npos || s.find("paint") != std::string::npos ||
         s.find("make it") != std::string::npos || s.find("make the") != std::string::npos)) {
        ops = nlohmann::json::array({{{"op", "color"}, {"target", target}, {"albedo", vecj(col)}}});
        return true;
    }
    if ((s.find("delete") != std::string::npos || s.find("remove") != std::string::npos) &&
        s.find("face") != std::string::npos) {
        nlohmann::json op = nlohmann::json::object();
        op["op"] = "delete_faces";
        if (!region.empty()) op["region"] = region;
        ops = nlohmann::json::array({op});
        return true;
    }
    if (!target.empty() && (s.find("delete") != std::string::npos || s.find("remove") != std::string::npos)) {
        ops = nlohmann::json::array({{{"op", "delete"}, {"target", target}}});
        return true;
    }
    if (!target.empty() && (s.find("duplicate") != std::string::npos || s.find("copy") != std::string::npos)) {
        ops = nlohmann::json::array({{{"op", "duplicate"}, {"target", target}}});
        return true;
    }
    if (!target.empty() && s.find("metal") != std::string::npos) {
        ops = nlohmann::json::array(
            {{{"op", "color"}, {"target", target}, {"metallic", 1.0}, {"roughness", 0.25}}});
        return true;
    }
    if (s.find("undo") != std::string::npos) {
        ops = nlohmann::json::array({{{"op", "undo"}}});
        return true;
    }
    if (s.find("redo") != std::string::npos) {
        ops = nlohmann::json::array({{{"op", "redo"}}});
        return true;
    }
    if (s.find("new scene") != std::string::npos || s == "reset" || s == "clear scene") {
        ops = nlohmann::json::array({{{"op", "new"}}});
        return true;
    }
    return false;
}

AgentReply call_llm(const std::string& input, Document& doc, const AgentConfig& cfg) {
    AgentReply r;
    if (cfg.api_key.empty()) {
        r.ok = false;
        r.text = "I couldn't parse that. Set KILN_API_KEY for the language model, or use DSL (try `help`).";
        return r;
    }
    nlohmann::json body;
    body["model"] = cfg.model;
    body["temperature"] = 0.1;
    std::string scene_summary = "Scene '" + doc.scene.name + "' objects:";
    if (doc.scene.nodes.empty()) scene_summary += " (empty)";
    for (const auto& n : doc.scene.nodes) {
        scene_summary += " " + n.name + "(" + node_type_name(n.type) + ")";
    }
    body["messages"] = nlohmann::json::array({
        {{"role", "system"}, {"content", kSystemPrompt}},
        {{"role", "user"}, {"content", scene_summary + "\n\nRequest: " + input}}
    });
    std::string url = cfg.api_base;
    if (!url.empty() && url.back() == '/') url.pop_back();
    url += "/chat/completions";
    std::string cmd = "curl -sS --max-time 60 " + shell_quote(url) +
                      " -H 'Content-Type: application/json' -H " +
                      shell_quote(std::string("Authorization: Bearer ") + cfg.api_key) + " -d " +
                      shell_quote(body.dump());
    std::string out = run_curl(cmd);
    try {
        auto j = nlohmann::json::parse(out);
        if (j.contains("error")) {
            r.ok = false;
            r.text = "LLM error: " + j["error"].dump();
            return r;
        }
        std::string content = j["choices"][0]["message"]["content"].get<std::string>();
        nlohmann::json ops;
        if (!extract_json_array(content, ops)) {
            r.ok = false;
            r.text = "LLM did not return ops JSON.\n" + content;
            return r;
        }
        return apply_and_reply(doc, ops);
    } catch (const std::exception& e) {
        r.ok = false;
        r.text = std::string("LLM parse failed: ") + e.what() + "\n" + out.substr(0, 400);
        return r;
    }
}

}  // namespace

bool named_color(const std::string& name, Vec3& out) {
    static const std::unordered_map<std::string, Vec3> k{
        {"red", {0.82f, 0.18f, 0.14f}},    {"orange", {0.90f, 0.45f, 0.16f}},
        {"yellow", {0.93f, 0.80f, 0.22f}}, {"green", {0.28f, 0.62f, 0.32f}},
        {"blue", {0.22f, 0.42f, 0.82f}},   {"cyan", {0.22f, 0.72f, 0.78f}},
        {"purple", {0.52f, 0.28f, 0.72f}}, {"magenta", {0.78f, 0.22f, 0.58f}},
        {"pink", {0.90f, 0.48f, 0.62f}},   {"white", {0.92f, 0.92f, 0.94f}},
        {"black", {0.08f, 0.08f, 0.09f}},  {"gray", {0.55f, 0.56f, 0.58f}},
        {"grey", {0.55f, 0.56f, 0.58f}},   {"gold", {0.83f, 0.65f, 0.22f}},
        {"silver", {0.75f, 0.76f, 0.80f}}, {"brown", {0.45f, 0.28f, 0.16f}},
        {"kiln", {0.88f, 0.42f, 0.18f}},   {"ember", {0.85f, 0.28f, 0.12f}},
    };
    auto it = k.find(lower_copy(name));
    if (it == k.end()) return false;
    out = it->second;
    return true;
}

AgentConfig agent_config_from_env() {
    AgentConfig c;
    if (const char* k = std::getenv("KILN_API_KEY")) c.api_key = k;
    else if (const char* k2 = std::getenv("OPENAI_API_KEY")) c.api_key = k2;
    if (const char* b = std::getenv("KILN_API_BASE")) c.api_base = b;
    else if (const char* b2 = std::getenv("OPENAI_BASE_URL")) c.api_base = b2;
    if (const char* m = std::getenv("KILN_MODEL")) c.model = m;
    return c;
}

std::string help_text() {
    return R"(kiln — Linux AI-native 3D modeler

Speak to it, or use the ops language:

  add a red cube
  create cube Box size 1 1 1 at 0 0.5 0
  color Box kiln
  move Box 0 1 0
  rotate Box 0 45 0
  scale Box 1.5
  create plane Ground size 12 1 12
  lookat 6 4 7  0 0.5 0
  frame Box            (aim the camera at something by name)
  frame all top        (frame the whole scene from above)
  select faces top
  extrude 0.5
  inset 0.12
  delete faces bottom
  select edges top
  select edge loop
  loopcut 1
  loopcut y
  bevel 0.12
  select verts top
  grab 0 0.2 0
  subdivide 1
  merge
  fill
  mirror x
  solidify 0.08
  array 4 x 1.4
  spin 8
  bridge
  join Sphere
  ground
  origin
  triangulate / poke / flip / dissolve
  duplicate faces / separate
  weld 0.001 / smooth 0.5 / push 0.1
  sphere / flatten y / randomize 0.05
  apply / bisect y / snap 0.1
  split / connect / grow / invert / linked
  rig biped tpose
  rig biped apose
  rig quadruped
  rig face
  bind
  pose UpperArm.L 0 0 40
  rest
  shape smile 1
  lod
  lod 1
  describe
  duplicate Box
  delete Box
  export scene.gltf
  preview scene.png
  samples 4            (supersampling for previews, 1..16, default 2)
  shadow [N]           (contact shadows, 0..4, default 0 = off)
  ao [N]               (ambient occlusion, 0..4, default 0 = off)
  glbpreview on|off|WxH (bake a preview PNG into an exported GLB, off by default)
  undo / redo / new
  list / info
  help

Y is up. Without KILN_API_KEY, English is a small built-in agent.
With KILN_API_KEY (OpenAI-compatible), any modeling request becomes ops.

Machine interface: run `kiln --rpc` for JSON-RPC 2.0 on stdin/stdout, so an
external agent process can send ops and read structured results back. The same
ops the REPL accepts are reachable there, plus render/export with --samples.)";
}

AgentReply interpret(const std::string& input, Document& doc, const AgentConfig& cfg) {
    std::string line = trim(input);
    AgentReply r;
    if (line.empty()) {
        r.ok = false;
        r.text = "empty";
        return r;
    }
    if (lower_copy(line) == "help" || line == "?") {
        r.text = help_text();
        return r;
    }

    if (line[0] == '[' || line[0] == '{') {
        try {
            auto j = nlohmann::json::parse(line);
            return apply_and_reply(doc, j);
        } catch (const std::exception& e) {
            // An op list can arrive truncated, from a model or a paste. Salvage
            // the complete ops instead of discarding all of them over a missing
            // bracket, and say plainly that only part of it was applied.
            nlohmann::json salvaged;
            if (salvage_truncated_ops(line, salvaged)) {
                AgentReply sr = apply_and_reply(doc, salvaged);
                sr.partial = true;
                sr.text = std::to_string(salvaged.size()) +
                          " complete ops recovered from a truncated list (" + e.what() + ")";
                return sr;
            }
            r.ok = false;
            r.text = std::string("json: ") + e.what();
            return r;
        }
    }

    nlohmann::json ops;
    if (dsl_command(line, ops)) return apply_and_reply(doc, ops);
    if (nl_intent(line, doc, ops)) return apply_and_reply(doc, ops);
    // Last resort: a bare dispatched op name with no hand-written verb and no
    // intent match. It runs after nl_intent on purpose — the intent layer owns
    // phrases like "select_faces region top", and a first-match passthrough
    // would shadow it (measured: it broke test_mesh_edit_changes_face_count).
    {
        auto pt = split_ws(line);
        if (!pt.empty() && dsl_passthrough_verb(lower_copy(pt[0]), pt, ops))
            return apply_and_reply(doc, ops);
    }
    return call_llm(line, doc, cfg);
}

}  // namespace kiln
