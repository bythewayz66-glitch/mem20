# Kilnz changelog

## Unreleased — v9 slice 2 strand density cost (Dec 18, 2026)

Depth run slice 2 (Jesse approved v9 Dec 17, 2026): strand density cost — batching + shared geometry, deepening v8 slice 11 strand-node instruments and v9 slice 1 hair cards. Tube strands still cost one node each (350 strands, minutes per build in the Playto sculpt); this slice kills the node-count term. 3 own-design instruments: strand_batch_solve (strand nodes merged into ONE mesh node, parent/world transforms baked, geometry equivalence measured before vs after — vertices, triangles, surface area, signed volume, world bbox; per-strand colour kept as the strand_color 3-component vertex attribute layer with strand_index naming the source ordinal, one shared material, materials checked against a declared budget, remove_sources deletes the strand nodes), strand_cost_report (node-traversal and geometry-traversal cost timed separately over repeats on the live scene, per-strand terms named, curve to 1/10/50/100/350/1,000 strands batched vs unbatched with the extrapolation labelled linear, draw-call proxy, materials vs budget), strand_lod_solve (declared viewing distance -> kept density clamp((reference/distance)^2, min_keep, 1) unless keep_fraction declared, evenly spaced root stride merged into one batch node, silhouette deviation named as measured union-bbox/footprint change plus dropped-root gap). Limits stated: batch strands share the shared material's non-albedo parameters — divergence refuses by name unless a shared material is named as an explicit override; per-strand edit after batching is a re-batch; Kilnz has no vertex colours, so strand_color is stored/serialized attribute data and the shared material is what shades; cost projections beyond the measured count are stated linear extrapolation, render cost is the draw-call/triangle proxy not a timed render; LOD silhouette deviation is a geometric proxy, not a rendered silhouette; skinned/shape-key/modifier/LOD strand meshes refuse rather than silently dropping that state.
Measured: building 350 strand nodes node-by-node 35.4 s on the build host vs one strand_batch_solve over 1,000 strands 0.077 s, geometry deviation 0.0, materials 1,000 -> 1.
3 own-design ops, 1593 -> 1596, AI-only 1323 -> 1326.
No layout change — incremental deploy.

## Unreleased — v9 slice 1 hair cards (Dec 17, 2026)

Depth run slice 1 (Jesse approved v9 start slice 1 Dec 17, 2026): hair-card generation + alpha rendering. v8 slice 11 judged card readiness and solved the shared alpha-mask material, but nothing generated cards and the preview rasteriser never sampled texture alpha. 3 own-design instruments: hair_card_generate_solve (declared guide strands -> flat tapered strips in ONE mesh node, width/taper/area measured, UV u across / v root(0)->tip(1), shared alpha-mask material, no texture invented), hair_card_uv_report (v-flow alignment vs strand direction, UV bounds/area, degenerate/flipped triangles, seam positions + max UV jump), hair_card_render_verify (alpha coverage counted in isolated software renders — authored vs forced-opaque footprint vs backdrop — transparent gaps measured, deviation vs declared). The software renderer now samples texture alpha: mask fragments below cutoff are discarded (no colour/depth/gbuffer), blend fragments composite in scene order (sorting stated); texture_create checker/gradient colours accept a 4th alpha component so a card mask can be authored in-engine. Limits stated: cards are flat strips facing a declared direction, no billboarding, no per-strand shadow; path tracer does not discard on alpha yet, render verification stands on the software preview renderer, named in results.
Also: market/stage/interop scratch exports honour TMPDIR instead of hardcoded /tmp (full tmpfs truncated exports into fake format failures).
3 own-design ops, 1590 -> 1593, AI-only 1320 -> 1323.
No layout change — incremental deploy.

## Unreleased — v8 slice 13 capstone, v8 complete (Dec 16, 2026)

Capstone verification + Blender re-audit + remainder audit; no new ops (none stood beyond the existing verification instruments, and inventing one for the count would be padding). v8 complete at **1590 ops, AI-only 1320**: +135 from v7 (solvers +11, domain rounds +124), inside the planned honest yield. Full sweep green: build 0 warnings, op sync 1590, vision V1 42, doc sync 1320/1590, P16 8/8, verify_usage 836 steps 0 failures, pytest 1937 passed + 8 skipped, surface 602/147 unchanged. Blender re-audit: real gaps 645 -> 537 -> **487**, equivalent 147, partial 1078, UI-only 786 (Blender 5.2.0 enumeration reused from Dec 15, binary absent on host, stated in audit; classifier validated exactly against the v7 re-audit). Remainder: all 147 v7 candidates inspected across slices 5-12, struck recorded per slice in TODO.md; the 129 still token-flagged are inspected dry, not unexamined. A v9 would be solver depth, not another candidate pass. Master decisions still Jesse's: PyPI, Stripe timing.

## Unreleased — v8 slice 12 remainder domains (Dec 16, 2026)

Audit-domain second pass over the re-audit remainders outside v8 slices 5-11: UV, sculpting, texture/vertex painting, spreadsheet, text & scripting, extensions, asset library, audio, file/scene census, deepening v7 slice 15 final-domain instruments. Struck with reasoning in TODO.md: sculpt.optimize/set_persistent_base (no stored BVH/persistent base; sculpt_accel_audit owns BVH verification, declared-base drift measured instead), paint.add_simple_uvs (uv_box owns cube UVs), paintcurve.new (create verb; paint_stroke_solve owns declared strokes), extensions.package_* mark/show/obsolete (storefront UI state, no package store; manifest diff measured instead), text.convert_whitespace (script_normalize_solve owns whitespace), file.unpack_all/item (no packed-file store; embedded-vs-sourced texture census instead), asset.tag_add/remove and asset.assign_action (no tag store; declared-tag audit instead), sound.bake_animation/unpack (no sound decode here; declared-track frame cache instead), uv.cylinder/cube/smart_project, uv.reset, uv.custom_region_set (projection verbs; deviation vs stated ideal + region fit instead), scene.freestyle_linestyle_new (create verb, no line-style state). 16 own-design instruments: uv_projection_deviation_report, uv_region_fit_solve, sculpt_base_drift_report, sculpt_symmetry_report, sculpt_symmetry_solve, paint_palette_report, paint_quantize_solve, paint_layer_blend_solve, attribute_column_stats_report, attribute_outlier_report, attribute_clamp_solve, script_dependency_report, capability_manifest_diff_report, asset_tag_audit, audio_frame_cache_report, remainder_domain_audit.
16 own-design ops, 1574 -> 1590, AI-only 1304 -> 1320.
No layout change — incremental deploy.

## Unreleased — v8 slice 11 sequencer/grease-pencil round 2 + hair/grooming (Dec 16, 2026)

Audit-domain second pass over the re-audit's sequencer/grease-pencil and hair remainders, deepening v7 slice 14 and v5 slice 14 rather than duplicating them. Struck with reasoning in TODO.md: particle.dupliob_copy/dupliob_refresh/dupliob_remove (no particle-instance object list exists to duplicate/refresh/remove — strand nodes are scene nodes, censused by prefix), particle.edited_clear (no per-system edit-history state), particle.particle_system_remove_all (bare delete verb; groom_field_remove owns declared fields). sequencer.rendersize, grease_pencil.caps_set and grease_pencil.bake_grease_pencil_animation deepen as measured solves (the v7 report/declared-state territory), not resurrected verbs. Hair instruments stand on real strand nodes per the Dec 16 sculptor findings (material per strand, no alpha hair-card material, per-op node cost). 16 own-design instruments: seq_frame_stack_report (per-frame visual stack, composite alpha, audio gain), seq_channel_load_report (utilization, longest gap, overlap frames), seq_audio_mix_report (peak gain-sum bound, clip-risk/silent frames), seq_gap_fill_solve (extend_previous/pull_next, gap before/after), seq_rendersize_solve (config size from image strip texture, stretch distortion to exactly 1), stroke_layer_timing_report (exposure sheet: holds, missing, multi-stroke frames), stroke_pressure_profile_report (arc-weighted pressure/opacity, peak location, thirds, taper), stroke_cap_solve (cap area/stroke area delta), stroke_bake_transform_solve (declared scale/rotate/translate baked into a stroke record, length/centroid measured), strand_census_report (strand nodes/meshes/materials/tris, length stats, draw-call proxy), strand_material_audit (identical-parameter duplicates, reclaimable, alpha readiness), strand_material_share_solve (all strands to one material, distinct before/after), hair_card_readiness_report (stated ready criteria, blockers counted), hair_card_material_solve (shared alpha-mask double-sided material copied from most-used, no texture invented), strand_density_report (root nearest-neighbour spacing, footprint density, isolated named), strand_detach_solve (batch disconnect from parents, world preserved, shear refused all-or-nothing).
16 own-design ops, 1558 -> 1574, AI-only 1288 -> 1304.
No layout change — incremental deploy.

## Unreleased — v8 slice 10 tracking/masking + materials/rendering round 2 (Dec 16, 2026)

Audit-domain second pass over the re-audit's motion tracking & masking and materials/textures/rendering remainders, deepening the v7 slice 12/13 surfaces rather than duplicating them. Struck with reasoning in TODO.md: clip.bundles_to_mesh (bundle_cloud_report owns the reconstructed cloud; a vertex-cloud mesh is a create verb), mask.new/mask.primitive_square_add (mask_declare owns declared polygon/square masks, measured), clip.stabilize_2d_add/remove (membership toggles; stabilization_solve applies the measured common-mode correction to the whole record, stated), mask.delete (selection delete; track_clean removes by declared quality), clip.add_marker (placement gesture; seeds are declared in track_points), material.copy/paste/new and texture.new as bare clipboard/CRUD verbs (material_transfer/variant/blend and the censuses own the territory, measured), image.project_apply/edit (external-editor round-trip; texture_tile_repair + reference_plane_declare own image-onto-geometry, measured). 16 own-design instruments: track_velocity_report (speed/acceleration peaks named), track_gap_report (gap runs, longest named), track_drift_report (constant-velocity fit, RMS/max residual vs declared tol), track_pair_report (distance stats over common frames, closest frame, approach rate), mask_overlap_report (pairwise IoU by declared grid sampling beside exact areas), mask_point_report (in/out with signed edge distance), stabilization_solve (cumulative common-mode correction into a new stored record, jitter before/after), mask_simplify_solve (Douglas-Peucker at declared epsilon, area deviation measured), material_palette_report (nearest colour pairs, duplicates-by-colour), material_slot_report (per-slot usage, dangling/shared named), texture_mipmap_report (box-filter mip chain, mean colour/energy drift), texture_contrast_report (percentiles, RMS/Michelson contrast, dynamic-range stops, entropy), render_cost_report (stated-model cost estimate, drivers named), texture_blur_solve/texture_levels_solve (new named textures, contrast/seam/histogram before/after), material_blend_synthesize (two materials at declared t, parameters measured).
16 own-design ops, 1542 -> 1558, AI-only 1272 -> 1288.
No layout change — incremental deploy.

## Unreleased — v8 slice 9 physics/caches + mesh round 2 (Dec 16, 2026)

Audit-domain second pass over the re-audit's physics & simulation caches and mesh-editing remainders, deepening the v7 slice 6/7 surfaces rather than duplicating them. Struck with reasoning in TODO.md: dpaint.bake/output_toggle/type_toggle, ptcache.bake/bake_all/free_bake/free_bake_all/add/remove, fluid.bake_all/bake_data/bake_guides/bake_mesh/bake_noise/free_*/pause_bake (bake/free/CRUD/toggle verbs — sim_cache_bake/repair/prune own the lifecycle; fluid guides/noise and dynamic-paint output layers have no Kilnz state, absence measured), mesh.primitive_cube/cone/cylinder/torus/monkey_add (create owns primitives; monkey is a mascot), mesh.quads_convert_to_tris (triangulate), mesh.remove_doubles as a verb (weld/weld_distance; duplicates are judged before welding instead), mesh.knife_project/mesh.rip/mesh.circularize as modal gestures (crossings/seam state/deviation measured instead), mesh.colors_reverse and customdata_custom_splitnormals_add/clear as verbs (reversal deviation and split-normal add/clear measured/solved instead), mesh.tris_convert_to_quads (quad pairing/reconstruct already own it). 16 own-design instruments: sim_cache_coverage_report (declared-expectation completeness, gaps), sim_cache_storage_estimate (measured bytes/frame projection, stated delta model), sim_cache_determinism_report (two bakes on scene copies, hash identity), sim_cache_temporal_report (interval RMS/jump/energy slope/settling), fluid_stage_audit (data/mesh/guides-absent/noise-proxy/cache stages), dynamic_paint_audit (gamut/gradient/seam), physics_round2_audit (duplicate/stale/gap/jump + invalidation plan), rigidbody_keyframe_bake_solve (debris cache to per-piece location tracks, deviation measured), mesh_corner_colour_audit (reversal deviation), mesh_split_normal_audit/mesh_split_normal_repair_solve (unit/zero/split health; author/replace/clear/renormalize), mesh_knife_projection_audit, mesh_rip_seam_audit, mesh_duplicate_vertex_audit (weld safety judged), mesh_circularize_deviation_report, mesh_round2_audit.
16 own-design ops, 1526 -> 1542, AI-only 1256 -> 1272.
No layout change — incremental deploy.

## Unreleased — v8 slice 8 animation + node graphs round 2 (Dec 16, 2026)

Audit-domain second pass over the re-audit's animation (6 strong+possible left) and node-graphs (6 left) remainders, deepening the v7 slice 10/11 surfaces rather than duplicating them. Struck with reasoning in TODO.md: node.add_simulation_zone/add_repeat_zone/add_closure_zone/add_zone (zone placement is editor state; no zone state exists to audit — repeated/parameterised evaluation is measured instead), node.add_collection/read_viewlayers as verbs (scene references are audited instead), anim.channels_ungroup (no channel-group state), graph.fmodifier_copy (no f-curve modifier state; drivers are the expression layer), graph.sound_to_samples (clip_envelope_key + audio family own it), nla.actionclip_add (nla_add already places strips). 15 own-design instruments: clip_bake_deviation_report (uniform-step reconstruction error per track); clip_adaptive_bake_solve (new clip to a declared tolerance, measured deviation vs uniform); clip_reference_audit/clip_reference_replace_solve (clip users, unreferenced/dangling named, strip references swapped with counts); track_overshoot_report (sampled vs key range, overshoot segments named); nla_blend_sample_report (per-frame influences and blended values); driver_sensitivity_report (central-difference gain, clamp saturation, dead named); clip_time_reverse_solve (mirrored tangents/eases, step holds inserted, deviation measured); graph_output_sensitivity_report (exposed-param perturbation, inert named); graph_equivalence_report (sampled Hausdorff/counts/volume on evaluated copies); graph_determinism_report (geometry-hash identity across runs); graph_scene_reference_audit (missing scene_mesh/group/shader-texture targets); graph_instance_census_report (group usage/depth/recursion); shader_equivalence_report/shader_sensitivity_report (material diffs, declared-literal perturbation, inert named).
15 own-design ops, 1511 -> 1526, AI-only 1241 -> 1256.
No layout change — incremental deploy.

## Unreleased — v8 slice 7 curves/text/metaballs round 2 (Dec 16, 2026)

Audit-domain second pass over the re-audit's curves/text/metaballs domain (14 strong+possible left), deepening the v7 slice 8 surface rather than duplicating it. Struck with reasoning in TODO.md: convert_to/from_particle_system (groom family owns strands), add_bezier/pen/curve.pen (drawing gestures), spline_type_set (Kilnz curves are NURBS; continuity measured), lattice.make_regular (no lattice object; parameterization/resample own uniformity), curve.delete/curves.delete (selection CRUD), curves.sculptmode_toggle (modal UI), curve.radius_set (no per-point radius storage; tube audit/sweep measure radius safety). make_segment/tilt_clear deepen as curve_close_solve/curve_frame_report. 14 own-design instruments: curve_torsion_report (discrete torsion, total twist, planarity); curve_proximity_report (two-curve min/Hausdorff distance); curve_frame_report (parallel-transport holonomy, declared-twist closure mismatch, Frenet flips); text_wrap_report (greedy wrap, each line font-measured, over-wide word named overflow); text_depth_solve (depth for a declared volume, rebuild-verified); metaball_surface_report (gradient-corrected area, sphericity); metaball_carve_report (negative-ball carved volume/component change); cloud_transmittance_report (ray optical depth, exp(-tau)); curve_split_solve/curve_simplify_solve/curve_close_solve (declared-parameter edits, deviation measured, bad closes refused); metaball_centroid_solve; curve_round2_audit/repair_pass compose.
14 own-design ops, 1497 -> 1511, AI-only 1227 -> 1241.
No layout change — incremental deploy.

## Unreleased — v8 slice 6 objects & transforms round 2 (Dec 16, 2026)

Audit-domain second pass over the re-audit's objects & transforms domain (15 strong+possible left), deepening the v7 slice 9 surface rather than duplicating it. Struck with reasoning in TODO.md: collection exporter/importer add/remove (CRUD on collections Kilnz does not carry), ocean_bake (water domain owns ocean state), curves_empty_hair/curves_random add (add-a-thing verbs; groom/curve domains own strands), paths_update_visible (no stored path state), shaderfx add/copy/remove (Grease Pencil effect stack), subdivision_set (modifier stack owns levels), collection holdout clear (view-layer state), forcefield toggle (a toggle). 15 own-design instruments: object_type_census_report; transform_inheritance_report names inherited mirror/shear and its source ancestor; object_dependency_report names dangling mesh/material/parent refs and orphan clip/driver/constraint references; pivot_orientation_report measures PCA principal axis vs pivot axes; object_proximity_report measures nearest AABB gaps and isolation; object_alignment_audit measures collinearity/coplanarity (eigen) and spacing regularity; export_manifest_report measures the exporter territory (unique meshes/materials/textures, stated payload estimate, readiness); light_probe_coverage_report measures declared probe points under a stated inverse-square/cone falloff model; instance_realize_solve makes shared meshes single-user with bounds deviation measured; object_scale_bake_solve bakes scale into geometry (shared refused); transform_reset_solve measures reset displacement (dry-run); object_grid_snap_solve/object_copy_transform_solve place by declared intent; object_round2_audit/repair_pass compose (realize + near-grid snap + optional scale bake).
15 own-design ops, 1482 -> 1497, AI-only 1212 -> 1227.
No layout change — incremental deploy.

## Unreleased — v8 slice 5 rigging round 2 (Dec 16, 2026)

Audit-domain second pass over the re-audit's rigging domain (23 strong+possible left, largest remaining pool), deepening the v7 slice 5 surface rather than duplicating it. Struck with reasoning in TODO.md: inverse-correction set/clear (Kilnz constraints carry no offset/inverse state), IK add/clear (no IK constraint object; ik_two_bone/control_rig are the surface), motion-path calculate/update/clear (no stored path state; paths sampled on demand), stretchto/limitdistance reset (no such constraint types), constraint/pose copy-paste-clear and bone-collection CRUD (struck in v7 as rebranding, stays struck). 16 own-design instruments: constraint_residual_report runs the real evaluator on a scene copy and measures driven-channel error before/after (partial weights and later source moves leave measured residual); constraint_influence_report applies each constraint alone and names inert ones by reason; constraint_dependency_audit names self/feedback/mutual/cycle dependencies; constraint_bake_pass evaluates onto pose then removes, with bake move and removal drift measured; rest_bind_audit/repair measure inverse-bind staleness against rest (palette rest*inv_bind vs identity) and repair it — bind_mesh leaving joint_positions empty is measured and filled; ik_solve_verify runs the real two-bone solver on a copy (tip error, segment preservation, scene untouched); bone_axis_report/bone_hierarchy_report measure roll alignment and tree shape; pose_symmetry_report/repair measure and mirror .L/.R asymmetry; bone_motion_census/pose_range_report sample every bone over a clip; control_rig_audit names orphan controls and measures offset; bone_stretch_repair clears over-limit stretch; rig_round2_audit composes the judgement.
16 own-design ops, 1466 -> 1482, AI-only 1196 -> 1212.
No layout change — incremental deploy.

## Unreleased — v8 slice 4 loft repair + tube-sweep (Dec 16, 2026)

Real-solver depth, closing issues #579/#580. #579 root cause: nurbs_circle_curve rotated centre+offset into the axis plane, so the centre itself moved (declared x=pos landed at z=-pos; x/y profile lofts collapsed coplanar, only z worked) — fixed by rotating the offset then adding the centre, and nurbs_circle now reports measured_center/center_error. #580: an off-axis middle profile does bend the loft (volume is unchanged by Cavalieri, which made it look ignored); loft now reports measured profile_centers/max_off_axis_offset/max_twist_deg/max_profile_deviation. New ops: loft_audit_report measures deviation through the declared profiles, centres/off-axis offsets, correspondence twist (start-point phase + index-aligned vs best cyclic shift RMS), orientation and tessellation self-intersection with defects named; loft_repair_pass repairs twisted/reversed correspondence by geometry-preserving cyclic shift/reversal (candidates that distort the profile or break loft compatibility are rejected, deviation measured) and builds surface + solid + mesh node with before/after numbers, scene untouched on refusal; tube_sweep_solve sweeps a capped constant/tapered tube along a curve at arc-length stations with parallel-transport frames, measured ring radius and residual frame twist (closure holonomy on closed paths), mesh volume/area vs analytic (exact constant-radius Weyl formulas; straight-frustum approximation stated for tapered curved paths) and polygon-exact expectation, refusing radius >= min radius of curvature unless explicitly allowed. Self-intersection is counted on the tessellation (coplanar overlaps not counted).
3 own-design ops, 1463 -> 1466, AI-only 1193 -> 1196.
No layout change — incremental deploy.

## Unreleased — v8 slice 3 transmission optics (Dec 16, 2026)

Real-solver depth: light now travels through the whole scene, not one part. optics_trace_report traces one declared ray through every transmissive interface with a medium stack (nested/overlapping bodies enter/exit by surface facing, stack top is the current medium), Snell refraction at real triangle interfaces, exact unpolarized Fresnel loss per interface, Beer-Lambert absorption over the measured segment path in each medium, total internal reflection reflecting and continuing (bounded max_bounces), opaque/non-transmissive hits terminating named, escape to background named; segments, interfaces, deviation and lateral shift are measured and reported. optics_deviation_report sweeps declared incidence angles at a target with an analytic parallel-slab comparison where it applies (two antiparallel refract interfaces) and max measured-vs-analytic error. optics_focus_report sends a deterministic parallel grid bundle through a target and fits the escaped exit rays' least-squares focal point, focal-plane spread vs entry spread, concentration ratio and ray fates; parallel exit rays are named, no focal point invented. Geometric optics only: no dispersion, no polarization beyond unpolarized Fresnel, no roughness scatter in the trace, faceted triangles, closed meshes for the medium stack (open sheet = single thin interface).
3 own-design ops, 1460 -> 1463, AI-only 1190 -> 1193.
No layout change — incremental deploy.

## Unreleased — v8 slice 2 vegetation feedback (Dec 16, 2026)

Real-solver depth: growth responds to measured light and space. vegetation_light_report raycasts visible-sky fraction per alive terminal branch (cosine-weighted golden-spiral hemisphere against real scene triangles, own plant excluded, other plants and all scene geometry block, main blocker named) and measures crowding distance to the nearest other-plant branch segment. vegetation_growth_step/vegetation_grove_growth_step elongate terminals by species height-curve base * light_factor (measured sky vs the species' new declared shade_tolerance constant) * space_factor (measured crowding), bend growth toward the mean unblocked-ray direction (phototropism, declared strength), suppress terminals below declared shade/crowding thresholds by name and dominant reason with declared leaf loss, and recompute leaf counts from new length * measured sky; grove steps measure every plant before moving any (fair competition). Identical oak under a planted blocker box: mean sky 0.029 vs 1.0, zero extensions vs 125 over 5 steps, leaves 12,095 -> 392 vs -> 15,928. Measured occlusion, declared response — not a botanical simulation.
3 own-design ops, 1457 -> 1460, AI-only 1187 -> 1190.
No layout change — incremental deploy.

## Unreleased — v8 slice 1 cloth self-collision (Dec 15, 2026)

Real-solver depth: cloth layers now collide with themselves. cloth_self_collision_report measures nonadjacent (graph distance > 2) vertex-vertex and vertex-triangle proximity against separation = 2*thickness (declared thickness model; uniform hash-grid broad phase, sorted deterministic candidate order), naming violating pairs by kind, max penetration and the worst pair. cloth_self_collision_resolve separates layers by Gauss-Seidel position-based projection (barycentric-weighted vertex-triangle correction, pins respected, coincident layers separated along the rest offset) interleaved with edge-length, ground and collider constraints, reporting before/after penetration, moved vertices, max displacement and convergence honestly. cloth_drape_run projects self-collision inside its PBD iterations by default (self_collision=false opts out; separation overridable) and reports self penetration before/after; cloth_gate/cloth_audit gain a self_interpenetration finding, cloth_quality_report deducts for it, cloth_repair_pass resolves it. Proximity (thickness) model, not continuous collision detection: tunneling is measured by current proximity, not path — stated in every model string.
2 own-design ops, 1455 -> 1457, AI-only 1185 -> 1187.
No layout change — incremental deploy.

## Unreleased — v7 slice 15 final domains: sculpting, painting, text & scripting, extensions, spreadsheet (Dec 15, 2026)

FINAL audit-domain slice, closing slices 5–15. The audit's remaining new domains (sculpting 12 gaps, texture & vertex painting 8, text & scripting 26, extensions & add-ons 25, spreadsheet 4): 16 own-design instruments — sculpt_mask_cavity_declare (mask from measured signed mean curvature, cotan Laplacian; cavity = concave), sculpt_mask_extract (passing faces to a real new mesh, empty refused), sculpt_mask_filter_solve (smooth/sharpen/invert, before/after), sculpt_filter_solve (masked Taubin/Laplacian global filter, volume/area/displacement measured), sculpt_pivot_solve (centroid/bounds/mask/declared pivot, rotation displacement measured), sculpt_accel_audit (BVH built fresh and verified ray-by-ray against brute force); paint_layer_declare (declared 3-component vertex paint layer from height/curvature/constant ramp — Kilnz has no vertex colors, storage stated), paint_coverage_report, paint_stencil_solve (declared stencil projection with falloff), paint_stroke_solve (declared stroke solved onto the layer); script_audit (unknown DSL verbs named by line, whitespace census), script_normalize_solve (indent re-levelled, idempotence proved); capability_manifest_audit/repair (declared ops/permissions/semver checked against the live surface, unknown dropped named — no storefront, nothing installed); attribute_table_query (declared columns/filter/sort/limit over attribute layers); final_domain_audit (mask/paint layers across mesh nodes, stale named). Gesture/clipboard/editor-CRUD/storefront verbs struck as rebranding or absent state, recorded in TODO.md.
16 own-design ops, 1439 -> 1455, AI-only 1169 -> 1185.
No layout change — incremental deploy.
Domain run slices 5–15 total: +177 own-design ops of the honest ~188 strong+possible candidates (200 was a ceiling, not a quota; no padding).

## Unreleased — v7 slice 14 video sequencer + grease pencil domains (Dec 15, 2026)

Tenth audit-domain slice. Video sequencer (32 real gaps, 4 in the top-200) deepened over the existing strip timeline, plus grease pencil / 2D animation (28 gaps, 2 in the top-200, new domain): 16 own-design instruments — seq_retiming_report/seq_retiming_solve (piecewise-constant segment speeds, linear speed-ramp transition solved and honoured by the renderer's scene-frame mapping), seq_transition_report/seq_transition_solve (alpha/gain profile over the overlap, fades set only within real overlap), seq_mask_attach (declared polygon mask on a strip, binary point-in-polygon compositing; feather declared, not rendered), seq_strip_transform_solve (scale/offset sampled in compositing, coverage measured), seq_render_plan_report (aspect, stretch distortion, letterbox fit, audio sample-grid alignment, dangling references named; does not render), seq_group_shift_solve (meta-group declare/shift, new same-channel overlaps refused), seq_domain_audit/repair_pass (gaps/overlaps/hidden/fade/dangling named; fades clamped, dangling refs cleared, duplicates removed); stroke_declare (declared stroke records: frame/layer/closed/cap/width/points with pressure/opacity), stroke_census_report (layers, frames, missing frames), stroke_geometry_report (length, spacing, curvature, self-intersections, cap/fill area), stroke_interpolate_synthesize (breakdown by normalized arc-length correspondence), stroke_simplify_solve (Douglas-Peucker, deviation measured), stroke_repair_pass (duplicate removal, pressure/opacity clamps, small closed-gap closure, uniform opacity/cap normalization; intersections named, not cut). Clipboard, playhead, mode-toggle, drawing-gesture and movie-codec verbs struck as rebranding or absent state, recorded in TODO.md.
16 own-design ops, 1423 -> 1439, AI-only 1153 -> 1169.
SeqState gains a strokes JSON member — layout change, clean rebuild.

## Unreleased — v7 slice 13 materials, textures & rendering domain (Dec 15, 2026)

Ninth audit-domain slice. Materials/textures/rendering (26 real gaps, 8 in the top-200): 15 own-design instruments over the stored material and texture stores — material_census_report/material_compare_report (users, duplicate parameters by fingerprint, unreferenced named, field diffs with stated distance), texture_census_report (bytes/dimensions/users, duplicate bytes by hash, undecodable named), texture_sample_report (declared UVs, nearest + bilinear on decoded PNG; JPEG refused by name), texture_histogram_report (channel/luminance distribution, clipping, alpha coverage), texture_tileability_report (opposite-edge seam diff), material_energy_report (stated reflectance approximation), render_readiness_report (structural, does not render), material_transfer/material_variant_synthesize (measured copy/variant, no clipboard), texture_resize_solve (area-average downscale to declared budget), texture_tile_repair (edge crossfade, seam before/after), reference_plane_declare (UV plane at real aspect), material_domain_audit/repair_pass (clamps, dangling-slot clears, exact-duplicate dedupe with users remapped; unreferenced named, not deleted). Clipboard, file-dialog, external-editor and bare CRUD verbs struck as rebranding, recorded in TODO.md.
15 own-design ops, 1408 -> 1423, AI-only 1138 -> 1153.
No scene layout change.

## Unreleased — v7 slice 12 motion tracking & masking domain (Dec 15, 2026)

Eighth audit-domain slice. Motion tracking & masking (26 real gaps, 11 in the top-200): 15 own-design instruments over the stored track records track_points produces, plus declared polygon masks — track_record_list, track_quality_report (lost fraction, score, jitter, weak named), track_coverage_report (frames below declared minimum usable points), track_outlier_report (speed vs track median), stabilization_report (median common-mode translation, jitter before/after; translation model stated), bundle_cloud_report (declared reconstructed points, unmatched named), mask_coverage_report (area/self-intersections; feather declared, not rendered), track_clean, track_gap_fill (filled marked), track_smooth, track_average_synthesize, mask_declare (self-intersection refused), mask_transform, tracking_domain_audit/repair_pass. Tracking-object CRUD, stabilize toggles, marker gestures, clipboard/editor verbs struck as rebranding, recorded in TODO.md.
15 own-design ops, 1393 -> 1408, AI-only 1123 -> 1138.
SeqState gains a masks JSON member — layout change, clean rebuild on deploy.

## Unreleased — v7 slice 11 animation depth domain (Dec 15, 2026)

Seventh audit-domain slice. Animation depth (73 real gaps, 12 in the top-200): 15 own-design instruments over the stored animation data — clip_census_report/track_key_audit (duplicate tracks/keys, unsorted keys, empty tracks, missing nodes, non-finite values), clip_timing_report (span, duration at declared fps, keyed-frame coverage, holds), clip_extrapolation_report (clamped-hold behaviour measured by sampling outside the key range), driver_graph_audit (cycles, missing nodes, clamp saturation measured over the timeline), nla_stack_audit (missing clips, fades vs length, overlaps, influence), clip_coverage_report, clip_key_clean (structural sort/dedupe/merge; deviation reduction stays motion_key_reduce), clip_track_transfer/clip_merge (conflicts named), clip_envelope_key (declared numeric envelope keyed, peak/mean measured; no audio decoded), nla_strip_repair, driver_repair (disable, not delete), anim_domain_audit/repair_pass. Clipboard/selection/panel CRUD, handle gestures, keying-set and NLA editor verbs, f-modifier stack CRUD struck as rebranding or already covered, recorded in TODO.md.
15 own-design ops, 1378 -> 1393, AI-only 1108 -> 1123.
No scene layout change.

## Unreleased — v7 slice 10 node graphs domain (Dec 15, 2026)

Sixth audit-domain slice. Node graphs (the audit's NEW proposed domain, 57 gaps): 15 own-design instruments over the procedural op graph and material shader graph — graph_topology_report/shader_topology_report (reachability from output, dead nodes, depth, fan-out, cycles as named paths), graph_socket_audit/shader_socket_audit (dangling links, type mismatches, unset mesh inputs, unknown types predicted before evaluation), graph_parameter_audit (binding validity, linked-socket overrides named), graph_group_dependency_report (instantiation tree, recursion named), graph_cost_report (per-node evaluated geometry, work amplification), graph_param_sweep (declared values evaluated on copies, output movement measured, scene untouched), shader_value_range_report (out-of-range material values named before apply), graph_dead_node_prune/shader_dead_node_prune, graph_link_repair/shader_link_repair (bad links dropped, literals restored), graph_domain_audit/repair_pass. Zone/mask/group editor verbs, backdrop sampling, view layers, clipboard/selection state struck as rebranding or already covered, recorded in TODO.md. Static audits predict, they do not evaluate; cost is a stated heuristic (summed evaluated face counts), not a timing.
15 own-design ops, 1363 -> 1378, AI-only 1093 -> 1108.
No scene layout change.

## Unreleased — v7 slice 9 objects & transforms domain (Dec 15, 2026)

Fifth audit-domain slice. Objects & transforms (the audit's largest gap domain, 105): 18 own-design instruments — transform_health_report, hierarchy_report (parent cycles named; composition is cycle-safe), world_bounds_report, object_overlap_report, origin_offset_report, instance_sharing_report (shared-mesh hazard + exact-duplicate geometry), transform_distance_report, placement_audit, subtree_mass_report, naming_audit, reparent_preserve_world (shear refused by decomposition residual), transform_mirror_normalize (negative scale baked into geometry, world-invariance proof, shared mesh refused), object_ground_snap, object_align_bounds, object_distribute, mesh_unshare, object_domain_audit/repair_pass. Collection/view-layer toggles, add-a-thing verbs and modal gestures struck as rebranding or already covered, recorded in TODO.md. Bounds/overlap are real-vertex world AABBs, labelled AABB; mass is signed volume x declared density, open meshes flagged.
18 own-design ops, 1345 -> 1363, AI-only 1075 -> 1093.
No scene layout change.

## Unreleased — v7 slice 8 curves/text/metaballs domain (Dec 15, 2026)

Fourth audit-domain slice. Curves/text/metaballs/volumes/clouds: 16 own-design instruments — curve_curvature_report, curve_continuity_report, curve_self_intersection_report, curve_parameterization_report, curve_tube_audit (radius vs measured radius of curvature), curve_resample, curve_fair, curve_endpoint_join (gap/tangent measured, bad joins refused), text_layout_report, text_fit_report, metaball_topology_report, metaball_blend_report (saddle-field bridging), metaball_threshold_solve (bisect to declared volume), cloud_mass_report, curve_domain_audit/repair_pass. Drawing/selection/CRUD candidates struck as rebranding or already covered, recorded in TODO.md. Curve quantities measured on dense samples of the exact evaluation; resample/join deviation measured, not claimed zero; metaball volume grid-measured at reported resolution.
16 own-design ops, 1329 -> 1345, AI-only 1059 -> 1075.
No scene layout change.

## Unreleased — v7 slice 7 mesh editing domain (Dec 15, 2026)

Third audit-domain slice. Mesh editing: 18 own-design instruments — mesh_attribute_declare/list/report/convert_domain/repair (named measured layers on vertex/face/corner domains, conversion with measured roundtrip loss, staleness/non-finite audit and repair), mesh_topology_census (Euler characteristic, components, boundary/nonmanifold/winding, genus only when honestly computable), mesh_valence_report, mesh_face_quality_report, mesh_edge_length_report, mesh_island_report, mesh_symmetry_report, mesh_dihedral_report, mesh_normal_deviation_report, mesh_quad_pairing_report, mesh_quad_reconstruct (quality-gated, refuses bad quads), mesh_sharp_edge_split (vertices duplicate only across measured sharp edges), mesh_domain_audit/repair_pass. Primitive/modal-verb/mascot candidates struck as rebranding or already covered, recorded in TODO.md. Curvature is angle defect (pi boundary reference, stated); symmetry is nearest-mirror deviation, not a proof.
18 own-design ops, 1311 -> 1329, AI-only 1041 -> 1059.
Mesh layout changed (Mesh::attributes) — clean rebuild on deploy.

## Unreleased — v7 slice 6 physics & simulation caches domain (Dec 15, 2026)

Second audit-domain slice. Physics & simulation caches: 16 own-design instruments — sim_cache_bake/list/inspect/integrity_report/staleness_report/frame_report/compare/replay_verify/repair/prune (hash-chained captured solver state for debris/water/cloth, source-fingerprint staleness, truncate-or-rebake repair), solver_state_audit, mass_property_report (tetra volume/centroid × declared density), momentum_energy_report, sim_budget_report, physics_domain_audit/repair_pass. Cache-CRUD/toggle candidates struck as rebranding, recorded in TODO.md. Energy/momentum models stated per kind; inertia solid-box approximation stated.
16 own-design ops, 1295 -> 1311, AI-only 1025 -> 1041.
Scene layout changed (sim_caches) — clean rebuild on deploy.

## Unreleased — v7 slice 5 rigging domain (Dec 15, 2026)

First audit-domain slice (Jesse: slices 5-15 fill the Blender gap audit's domains with native AI-only tools, one quality op at a time, no padding). Rigging & animation: 17 own-design instruments — constraint_offset_report/stack_report/stack_repair, pose_delta_report, pose_commit_rest (drift proof + inv-bind recompute), ik_reach_report, ik_chain_audit, bone_path_report/compare, breakdown_pose_synthesize, bone_coverage_report, constraint_transfer, pose_snapshot_compare, pose_transfer, bone_stretch_report, rig_domain_audit/repair_pass. CRUD/collection/clipboard/toggle candidates struck as rebranding, recorded in TODO.md. Euler interpolation linear in degrees, stated.
17 own-design ops, 1278 -> 1295, AI-only 1008 -> 1025.
No Scene layout change.

## Unreleased — v7 slice 4 debris contact (Dec 15, 2026)

Real-solvers run: settling stops ending at ballistic-to-plane.
Settled debris resolves against the ground and itself: PCA-OBB
pieces fitted to real world vertices, position-based dynamics
(gravity substeps, contact friction damping) so dropped piles
topple, spread and stack, Gauss-Seidel SAT MTV projection split
by inverse mass, support drop for unsupported pieces. New
`debris_contact_report` / `debris_contact_resolve`; settle,
collapse_step and destruction_repair_pass resolve automatically;
audit names `debris_interpenetration`. Positional only — no
rotation or restitution; a stacking solver, not
rigid-body dynamics, labelled as such.
2 own-design ops, 1276 -> 1278, AI-only 1006 -> 1008.
No Scene layout change.

## Unreleased — v7 slice 3 heightfield water (Dec 15, 2026)

Real-solvers run: water stops being a stated steepness model.
A shallow-water heightfield simulation (linearised wave
equation on a height + vertical-velocity grid, celerity
sqrt(g*depth), CFL-clamped dt with substepping, reflecting
Neumann banks, stated damping) displaces the surface grid
mesh; splash/ripple emit inject zero-net-volume disturbances
that propagate, reflect and decay measurably; foam patches
are placed on measured steep cells first. New
`water_sim_step` / `water_sim_report` report energy, steep
fraction and volume drift. Heightfield only — no overturning
waves, not a 3D solver; current/buoyancy/clarity/tide remain
stated models, labelled.
2 own-design ops, 1274 -> 1276, AI-only 1004 -> 1006.
WaterBody layout changed (sim grid) — clean rebuild.

## Unreleased — v7 slice 2 fracture shards (Dec 15, 2026)

Real-solvers run: fracture stops being a stated partition.
`fracture_generate` clips the target's real mesh by
power-diagram (weighted Voronoi) bisector half-spaces, capping
cuts, producing shard mesh nodes whose measured volumes sum to
the target volume (stone wall: 32 shards, conservation error
0.0, cell CV 0.625 vs 0.6 target; glass 64 shards vs metal 12).
New `shard_report` audits conservation; debris from detached
cells is the shard geometry; refine re-cuts. Fracture on a
mesh-less target refuses by name.
1 own-design op, 1273 -> 1274, AI-only 1003 -> 1004.
FractureCell/DebrisPiece layout changed — clean rebuild.

## Unreleased — v7 slice 1 daylight raycast (Dec 15, 2026)

Real-solvers run: daylight stops being a stated proxy.
`daylight_proxy_report` renamed `daylight_report` and deepened
with raycast visible-sky fraction per opening (cosine-weighted
hemisphere vs real scene triangles); `sky_visibility_report`
names each opening's main blocker; `direct_sun_report`
raycasts sun occlusion every 15 solar minutes;
`sun_path_report` states the astronomical model. Planted
neighbour block: south sky 1.0 -> 0.0765, winter direct sun
9.25 h -> 0.0. Ventilation stays a labelled proxy.
3 own-design ops, 1270 -> 1273, AI-only 1000 -> 1003.
No Scene layout change.

## Unreleased — v6 slice 10 delivery & accessibility (Dec 14, 2026)

44 own-design ops, 1226 → 1270, AI-only 956 → 1000 of 1,000 —
the mark, reached by gap audit. Every prior family judges
making the model; none judged shipping it. Platform budgets
over a stated byte model, manifest checksum currency,
licence/attribution obligations (stated SPDX subset),
filesystem-safe names, real-world scale plausibility, and
accessibility: alt text from measured facts, colour-vision
confusability (stated deuteranopia matrix), WCAG contrast,
motion flash proxy. Repairs carry before/after numbers;
budget/license/dependency issues are reported, never silently
repaired. Scene layout changed (delivery) — clean rebuild.

## Unreleased — v6 slice 9 quality capstone (Dec 14, 2026)

34 own-design ops, 1192 → 1226, AI-only 922 → 956 of 1,000.
Golden-model regression and whole-model quality judgement
across every family: `golden_declare` pins measured metrics
(counts, degenerate/non-manifold/boundary topology counted
from face lists, UV/smooth/material fractions, duplicate
names, orphan meshes, bbox under translation+scale) with
per-metric tolerances; declared baselines from other releases
pin via `golden_declare_from_metrics` (unknown metrics refuse
by name). Drift is named metric by metric with delta, allowed
band and severity; waivers suppress one named metric until
tick expiry with a required reason and never delete evidence.
Quality score is a stated weighted formula
(topology/completeness/hygiene/presence); family rollup and
coverage judge across every declared family; recorded runs
carry trend and regression against prior runs and the pin;
budgets hold metric limits; release readiness and release
candidates issue ready/blocked verdicts with named blockers;
audit/gate compose the judgement and hygiene repairs
(name/orphan/material, repair pass) report before/after
numbers. Scene layout changed (`capstone`) — clean rebuild
on deploy.

## Unreleased — v6 slice 8 agent collaboration round 2 (Dec 14, 2026)

34 own-design ops, 1158 → 1192, AI-only 888 → 922 of 1,000.
A fleet that can prove it agrees: task decomposition with
dependencies, scope objects, priority and effort; work claiming
under expiring leases on a logical tick (scope conflicts and
unmet dependencies refuse by name); completion requiring
evidence text; review verdicts between agents (self-review
refuses by name, request_changes reopens a done task); handoff
packages with artifacts; weighted consensus (latest vote per
voter, two-thirds bar); dependency cycles named with critical
path by effort, claim-conflict/lease/workload/ownership/
blocked/schedule/coverage/stale/quality reports; audit/gate
and repair pass releasing expired leases, unblocking satisfied
tasks and resolving scope conflicts with before/after numbers.
Declared state judged by stated rules — no process scheduling,
messaging, or verification that claimed work was done is
claimed. Acceptance: decomposed Hull schedules with critical
path 6 (part 2 + parent 4); scope-conflict and dependency
claims refuse by name; done-without-evidence and self-review
refuse; planted A↔B cycle named, unschedulable; expired lease
named by audit and released by repair (score rises); consensus
2/3 exactly at the bar, 1.0 after a changed vote.

## Unreleased — v6 slice 7 water & fluids surface (Dec 14, 2026)

34 own-design ops, 1124 → 1158, AI-only 854 → 888 of 1,000.
Water judged with numbers: declared kinds
(pond/lake/river/ocean/pool/waterfall/marsh, stated
wave/flow/foam/clarity/tide model) generated into a real
surface plane node plus foam patch nodes (flat plane at mean
level, no fluid simulation); waterline vs target, wave
steepness vs breaking threshold, foam coverage vs expectation,
flow divergence measured from the analytic field, current,
splash ballistics, buoyancy, shoreline, clarity, tide vs bank,
volume and ripples measured; waterline/foam/flow repairs,
water_calm and repair pass with before/after numbers,
audit/gate. Acceptance: lake foam coverage 0.0309 vs 0.03
expected, gate clean; planted waterline +0.6 named and
repaired to 0; storm steepness 0.08 breaking and unfoamed,
calmed to 0.04; planted flow divergence measured 0.2429,
repaired to 0.0; river current restored 0 → 0.8; tide overtop
named and clamped; splash apex 0.8155 = v²/2g.

## Unreleased — v6 slice 6 architecture & hard-surface (Dec 14, 2026)

34 own-design ops, 1090 → 1124, AI-only 820 → 854 of 1,000.
Buildings judged against intent: declared styles
(cottage/townhouse/warehouse/workshop/office_block/barn, stated
proportion/window-ratio/program model) generated into real
slab/wall/roof/room/opening/module box nodes (openings are
inset frames, not boolean-cut holes); intent, proportions,
floor plan, room program, circulation, egress, openings,
daylight/ventilation proxies, structural grid, facade rhythm,
interior/exterior consistency and modular-kit snap measured;
proportion/circulation/opening/facade-rhythm repairs and kit
apply with before/after numbers, audit/gate/repair pass.
Acceptance: cottage generates at window ratio 0.180 vs 0.18
target, gate clean; planted facade jitter measured at spacing
CV 0.877 and repaired to 0.0; proportion-off warehouse repaired
to the 1.8 style ratio; door removal breaks egress and
circulation repair restores it; modular kit 72 pieces at snap
error 0.0 (`tests/test_v6_architecture.py`). Scene layout
changed (`architecture_buildings`) — clean rebuild on deploy.

## Unreleased — v6 slice 5 vegetation & organic growth (Dec 14, 2026)

34 own-design ops, 1056 → 1090, AI-only 786 → 820 of 1,000.
Plants judged with numbers: declared species
(oak/pine/birch/willow/palm/cactus/shrub/vine, stated
branch-angle/phyllotaxis/water-need/height-curve/biome model)
grown by seeded recursion into real branch/root cylinder nodes
and leaf-cluster spheres (not a botanical simulation; leaf
counts are analytic estimates), branch-angle and phyllotaxis
deviation graded against the species, canopy/root:shoot
balance, seasonal leaf fraction (winter strips a deciduous
canopy), wilt from moisture vs water need, per-plant biome fit,
spacing/light competition, prune/angle/phyllotaxis/thin/root/
transplant/tend repairs with before/after numbers, spaced grove
planting with biome-impossible groves refused and nothing
planted, audit/gate/repair pass. Acceptance: oak grown natural (angle deviation 2.38°, phyllotaxis 0.0°, root:shoot 0.894 vs 0.9, gate 1.0); planted +25°/+40° angle/phyllotaxis bias measured at 24.90°/40.0° and repaired to 0.21°/0.0°; cactus in a wetland flagged biome_mismatch + wilt 1.0, transplanted to desert and tended to gate 1.0; winter strips the deciduous canopy; pine grove spacing honoured, biome-impossible grove refused with nothing planted
(`tests/test_v6_vegetation.py`). Scene layout changed
(`vegetation_plants`) — clean rebuild on deploy.

## Unreleased — v6 slice 4 destruction & dynamics quality (Dec 14, 2026)

34 own-design ops, 1022 → 1056, AI-only 752 → 786 of 1,000.
Breakage judged with numbers: declared material bodies
(glass/ceramic/ice/stone/concrete/wood/metal, stated
toughness/density/cell-spread model) bound to target nodes,
seeded fracture partitions whose volume fractions sum to 1
(a partition, not boolean-cut shards) graded against the
material, damage events dropping integrity by energy over
capacity with nearest cells cracked and detached when critical,
real debris cube nodes with volume-conservation audit, ballistic
settle, coverage/velocity/stability judgement, support load
graph with unsupported bodies named, collapse sequencing with
violations named and prediction by integrity minus load stress,
collapse_step, fracture repair/reset/repair pass with
before/after numbers, audit/gate. Acceptance: stone wall damaged
past critical, debris volume conserved exactly and settled
stable; planted collapse-order violation caught by name and
repaired by re-sequencing (`tests/test_v6_destruction.py`).
Scene layout changed (`destruction_bodies`) — clean rebuild on
deploy.

## Unreleased — v6 slice 3 audio-reactive & performance (Dec 14, 2026)

34 own-design ops, 988 → 1022, AI-only 718 → 752 of 1,000.
Performance judged against the sound: declared phoneme/beat/
envelope/dialogue tracks as scene data (the engine never
transcribes speech), real WAV analysis (PCM/float RMS envelope +
onsets, other formats refuse by name), 14-viseme shape keys,
lip-sync bake with coarticulation, aperture MAE/correlation and
frame-offset measurement with shift repair, beat alignment with
off-beat accents named and snapped, expression presets with
asymmetry/readability/conflict grading and repairs, dialogue
timing/overlap/reaction latency, envelope-driven motion with
measured correlation, audit/gate/repair pass. Acceptance: planted
5-frame mouth-late offset measured exactly and repaired to zero,
accents 3 frames off every beat caught (on-beat 0.0) and snapped
to 1.0, planted smile asymmetry 0.8 caught and repaired to zero
(`tests/test_v6_audio.py`). Scene layout changed (`audio_tracks`)
— clean rebuild on deploy.

## Unreleased — v6 slice 2 environment & world building (Dec 14, 2026)

34 own-design ops, 954 → 988, AI-only 684 → 718 of 1,000. A world
judged by rules: real heightfield terrain from declared parameters
with slope/elevation/erosion-susceptibility/D8-drainage measurement
and thermal-erosion/smooth/flatten/raise reshaping; rule-bound
scatter (slope/height/moisture-proxy/spacing/clustering) that never
forces a violation to reach count, graded on live geometry with
violators named and repaired; biome consistency (species/palette/
density) with planted violations caught by name; A* paths under a
grade limit measured on the built ribbon; landmarks, composition,
sight lines, scale variance; preset worlds, audit/gate/repair pass.
Acceptance: terrain + 110 rule-conforming instances + planted
cactus in an alpine biome caught (5 violations) and repaired to
zero; path grade within limit or repaired to it
(`tests/test_v6_world.py`).

## Unreleased — v6 slice 1 animation depth (Dec 14, 2026)

34 own-design ops, 920 → 954, AI-only 650 → 684 of 1,000. Motion
quality measured from sampled world positions: spacing evenness
(metronome timing named), arcs, velocity/acceleration/jerk,
anticipation and follow-through ratios (measured and authored),
foot contact intervals and world-space slide with pinning repair,
loop seams in position and velocity with blend repair, timing
charts/holds/retime, L/R phase lag, retarget fidelity scored
against source, smooth/arc/spacing repairs, key reduction, sampled
bake, mirror clip, audit/gate/repair pass — all before/after
numbers, named refusals. Acceptance: planted foot slide (2.0) +
loop seam (2.0) + robotic even spacing caught by name and repaired
(slide 0.0, seamless); retarget deviation scored
(`tests/test_v6_motion.py`).

## 6.0.0 (Dec 14, 2026)

Jesse: "Bump version to 6 and lets plan 1-10." No new ops in the
bump itself: version 6.0.0 across `pyproject.toml`,
`mem20kilnz/__init__.py`, engine `kEngineVersion` (reported as
`engine_version` by ping/initialize; wire-protocol `version`
stays 1) and `features.json` (generated from `__version__`).
Publish day (PyPI, kilnz.mem20.com) remains Jesse's separate
go-ahead. v6 is the run to 1,000 AI-only ops: ~350 to go across
10 planned slices — 1 animation depth, 2 environment/world,
3 audio-reactive/performance, 4 destruction/dynamics quality,
5 vegetation/organic growth, 6 architecture/hard-surface,
7 water/fluids surface, 8 agent collaboration round 2,
9 quality capstone, 10 the last mile (gap audit; if the honest
number lands short of 1,000, report it short). Marketplace/
Stripe timing to be re-decided by Jesse under v6 numbering.

### v5 retrospective (Dec 12-14, 2026)

15 slices, 540 → 920 ops, AI-only 270 → 650 of 1,000. Principle
(Jesse): the count is a constraint to improve quality; every op
earns its place by making the next model measurably better.
What each slice taught:

1. Lenses — picture as code: render buffers read back and
   measured exactly; critique defects name their lens.
2. Reference library + OCR — reference out of active context but
   hash-verified and one bounded query away.
3. Agent protocol + verification triads — two agents, one scene,
   receipts and gates instead of trust.
4. Refinement — seam/contour/proportion/symmetry repair with
   before/after numbers (the zebra lesson).
5. UV flow — pattern phase continuity across part seams is a
   measurable, repairable field, not an eyeball judgement.
6. Material transmission — real refraction/attenuation, never
   faked alpha; glass wings measured see-through.
7. Surface detail fields — wrinkle/spots bound to contour;
   pattern world-scale held across a giraffe's neck.
8. Intent & planning — declare what it should be, plan from the
   declaration, grade against it per constraint.
9. Provenance depth + merge — who built what and why; three-way
   merge with measured conflicts, replay proven exact.
10. Verification round 2 + deformation — candy-wrapper twist
    collapse measured and corrected, pose stress limits named.
11. Manufacture/CAM — printability, tolerance fits and layer
    slicing as data; printed parts that fit together.
12. Interop verification + scene/lighting — round-trip loss
    named per field, zero unnamed; lighting/framing scored.
13. Neural depth — generation under brief conformance, ranked
    variations, quarantine instead of silent shipping.
14. Hair/fur/grooming — coverage/flow/bald spots measured;
    silhouette softness vs the smooth control.
15. Cloth & soft-body — drape convergence reported, refusal
    instead of fake settle; volume preservation scored.

## v5 (Dec 12-14, 2026)

- Slice 15: cloth & soft-body quality (28 ops, 892 → 920,
  AI-only 622 → 650 of 1,000). Declared cloth/soft/membrane bodies
  bound to real meshes with rest-shape snapshots and presets
  (cotton_garment, silk_drape, denim, soft_tissue,
  inflated_balloon, wing_membrane, ear_membrane);
  stretch/shear/wrinkle wavelength measured against rest; PBD
  drape on the actual mesh over a named collider reporting
  iterations/residual and refusing by name on non-convergence
  (mesh unchanged, no fake settle); soft-body volume preservation
  scored (open meshes refuse); collision clearance with
  interpenetrating vertices named and repaired; membrane
  tension/flutter-risk scoring; repairs with before/after numbers.
  Acceptance in `tests/test_v5_cloth.py`.

- Slice 14: hair, fur & grooming intelligence (28 ops, 864 → 892,
  AI-only 594 → 622 of 1,000). Groom fields bind hair direction/
  length/density to parts with presets (short/long coat, mane,
  crest, feather fringe, undercoat); coverage, contour flow,
  density variance, bald spots and direction breaks measured and
  named; matted/wet/wind states as measured parameters; shell/fin
  fur geometry baked with alpha falloff and silhouette softness
  measured vs the smooth control; repairs with before/after
  numbers. Acceptance in `tests/test_v5_groom.py`.

- Slice 13: neural depth (28 ops, 836 → 864, AI-only 566 → 594
  of 1,000). Structured briefs compiled deterministically and
  measured against produced images (palette/pattern/detail/
  tileability conformance with named failures), directed
  generation and ranked variation sets through the real CPU
  backend with named refusals propagated (no fake generation),
  classical style-transfer/inpaint repairs labelled honestly
  (backend is text-to-image only), provenance lookup/repro-check/
  audit, neural gate refusing failing assets by name with
  quarantine. Acceptance in `tests/test_v5_neuraldepth.py`.

- Slice 12: interop verification + scene/lighting intelligence
  (28 ops, 808 → 836, AI-only 538 → 566 of 1,000). Measured
  round-trip loss per field (glb/fbx/obj, unnamed loss is the
  failure bar), godot/blender/unreal engine profiles graded
  before export, composition/focal/sight-line/scale measurement,
  lighting coverage/contrast/shadow/score with stated model,
  three-point rig generation and design pass, camera framing and
  shot-list checks with named violations, scene audit/gate/
  repair pass. Acceptance in `tests/test_v5_stage.py`.

- Slice 11: manufacture / CAM (28 ops, 780 → 808, AI-only
  510 → 538 of 1,000). Printer profiles (fdm_0.4/fdm_0.6/
  fdm_0.25/resin) driving printability evidence per part,
  orientation search over 24 axis rotations, support
  plan/generate/remove, layer slicing as data, tolerance
  fit/repair, material/time estimates with stated models, wall
  thicken/split/scale-to-fit/nest/drain-hole/repair pass.
  Acceptance in `tests/test_v5_cam.py`.

- Slice 10: verification round 2 + deformation quality (28 ops,
  752 → 780, AI-only 482 → 510 of 1,000). Deep verification
  (per-bone influence, curve continuity/overshoot, material energy
  conservation, mesh mass/inertia), posed-vs-rest volume/area/
  stretch measurement, candy-wrapper twist report, pose stress
  test, skin weight audit/repair/smooth/prune/transfer/mirror,
  correctives with gain searched against measured volume.
  Acceptance in `tests/test_v5_deform.py`.

- Slice 9: provenance depth + collaboration merge (28 ops,
  724 → 752, AI-only 454 → 482 of 1,000). Bounded journal queries
  (who/when/why per part and per op), snapshots/branches in
  provenance state, semantic scene/history diff with measured
  deltas, three-way per-part/per-field merge with named measured
  conflicts held pending until resolved, replay proof, one-call
  audit. Acceptance in `tests/test_v5_lineage.py`.

- Slice 8: intent & planning (28 ops, 696 → 724, AI-only
  426 → 454 of 1,000). Declared intent (parts/proportions/
  materials/style/quality) versioned in scene JSON, plan_build
  with expected measurement per step and named gaps, per-constraint
  grading (check/diff/gate/score), proportion targets + correction,
  style fingerprint/compare/capture/match for cast consistency,
  repair pass with score before/after. Acceptance in
  `tests/test_v5_intent.py`.

- Slice 7: surface detail fields (28 ops, 668 → 696, AI-only
  398 → 426 of 1,000). Elephant/giraffe lessons: procedural
  wrinkle/scale/feather/spot/fur/stripe fields bound to parts with
  declared world feature size; pattern world-scale variance and
  contour alignment measured per part; equalize/flow-align/wear/
  repair-pass fixes with before/after numbers; relief and pattern
  texture bakes. Acceptance in `tests/test_v5_detail.py`.

- Slice 6: material transmission (28 ops, 640 → 668, AI-only
  370 → 398 of 1,000). Jesse's order Dec 13, 2026 after the
  glasswing dragon's opaque aqua wings. KHR transmission/volume/
  ior/specular material fields with GLB round-trip, path-tracer
  refraction lobe (Snell/Fresnel/Beer-Lambert/TIR), preview
  transmission pass, and measurement/repair ops (probe, score,
  see-through check, audit/gate/tune/pass). Acceptance in
  `tests/test_v5_transmission.py`.

- Slice 5: UV flow + texture-space intelligence (28 ops,
  612 → 640, AI-only 342 → 370 of 1,000). Seam census/phase/density/
  direction/visibility measurement and bounded repairs (stitch,
  continuity solve, phase align, wrap axis, density equalize,
  relax, seam hide, atlas pack, repair pass) from the Dec 12 zebra
  stripe defects. Acceptance in `tests/test_v5_uvflow.py`.

- Slice 2: reference library + OCR ingestion (11 ops, 540 → 551).
  Reference sets indexed by subject/view/stage with provenance
  (source, licence, measurer, date), persisted in scene JSON,
  queried in small bounded answers; measurements structured and
  assembled into the critique/lens brief by `ref_brief`; view files
  hash-verified (`ref_verify` names missing/changed). OCR dimension
  extraction via tesseract (CPU); no backend = named refusal plus
  the manual `ref_measure_add` path — OCR output never faked.
## Machine-readable docs (Dec 12, 2026, unreleased)

features.json / usage.json / docs_index.json generated and
drift-guarded; usage workflows executed against the engine in tests.
Docs are for agents only (Jesse, Dec 12, 2026). Stripe marketplace
moved to v10. North star 1,000 AI-only ops (292/562).
## v5 slice 4 — model-quality refinement (Dec 12, 2026, unreleased)

Eight measured, bounded refinement ops (`refine_seam_report`,
`refine_seam_blend`, `refine_contour_smooth`, `refine_proportions`,
`refine_symmetry`, `refine_fair`, `refine_silhouette`,
`refine_pass`): seam blending so multi-piece sculpts read as one
form, contour-flow smoothing preserving silhouette, proportion
correction toward observations, symmetry correction with protected
parts, volume-preserving fairing, silhouette push/pull, and the
orchestrated pass. 8 new own-design ops, 562 → 570 (AI-only
292 → 300 of 1,000). Acceptance in `tests/test_v5_refine.py`.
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

v4.5 so far (540 ops at slice 8; 562 after v5 slice 1; 573 after v5 slice 2):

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
