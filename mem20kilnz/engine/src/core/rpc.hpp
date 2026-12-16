#pragma once

// Machine interface constants for kiln's JSON-RPC stdio mode (--rpc).
//
// This header owns the protocol version, the error-code table, the method
// names and the op-name list, so the driver in src/rpc/, the help text and the
// documented protocol cannot drift apart. It is header-only and depends on
// nothing but the standard library, matching the other src/core headers.

#include <string>
#include <vector>

namespace kiln {
namespace rpc {

// Bumped only for a breaking change to the envelope. Additive changes (a new
// method, a new op, a new result field) do not move it.
constexpr int kVersion = 1;

constexpr const char* kProtocolName = "kiln-rpc";

// Product version (Jesse, Dec 14, 2026: bump to 6; v5 complete at
// 920 ops, 650/1,000 AI-only; v6 is the run to 1,000). Distinct from
// kVersion above, which is the wire-protocol envelope version.
// pyproject.toml and mem20kilnz/__init__.py carry the same string.
constexpr const char* kEngineVersion = "6.0.0";

// ---------------------------------------------------------------------------
// Error codes.
//
// JSON-RPC 2.0 reserves -32768..-32000 (and -32000..-32099 for the server).
// The four standard codes are used verbatim; everything a *modelling* call can
// go wrong with is reported in the free application range -32000..-32099, which
// is this server's reserved slice.
// ---------------------------------------------------------------------------
namespace err {
constexpr int kParseError = -32700;      // frame was not JSON at all
constexpr int kInvalidRequest = -32600;  // JSON, but not a request object
constexpr int kMethodNotFound = -32601;  // unknown method; data lists what exists
constexpr int kInvalidParams = -32602;   // params wrong shape or invalid value
constexpr int kInternalError = -32603;   // kiln itself failed
// Application codes (server-reserved slice).
constexpr int kOpFailed = -32000;        // a scene op ran and reported a failure
constexpr int kNoScene = -32001;         // op needs a node/mesh; none is selected
constexpr int kNotFound = -32002;        // named node / file does not exist
constexpr int kNoCamera = -32003;        // nothing to render with
constexpr int kIoError = -32004;         // write/read of a file failed
constexpr int kBadSamples = -32005;      // samples outside the accepted range
constexpr int kUnsupported = -32006;     // a real feature kiln does not implement
}  // namespace err

// One-line meaning per code, for the error message and the help text.
inline std::string error_name(int code) {
    switch (code) {
        case err::kParseError: return "parse error";
        case err::kInvalidRequest: return "invalid request";
        case err::kMethodNotFound: return "method not found";
        case err::kInvalidParams: return "invalid params";
        case err::kInternalError: return "internal error";
        case err::kOpFailed: return "op failed";
        case err::kNoScene: return "no target";
        case err::kNotFound: return "not found";
        case err::kNoCamera: return "no camera";
        case err::kIoError: return "io error";
        case err::kBadSamples: return "bad samples";
        case err::kUnsupported: return "unsupported";
        default: return "error";
    }
}

// ---------------------------------------------------------------------------
// Methods.
// ---------------------------------------------------------------------------
inline const std::vector<std::string>& method_names() {
    static const std::vector<std::string> kMethods = {
        "op",        // apply one op object; params = the op itself
        "ops",       // apply an array of ops as one transaction
        "command",   // one DSL / English / JSON line, exactly like the REPL
        "describe",  // structured scene summary (same JSON as the describe op)
        "list",      // nodes, selection marker, transform
        "info",      // detail for one node, or the selection
        "samples",   // read (no param) or set the supersampling factor
        "render",    // render a preview PNG at a given quality
        "export",    // write glTF/GLB
        "save",      // write kiln scene JSON
        "open",      // read kiln scene JSON
        "reset",     // empty the scene (same as the new op)
        "ping",      // liveness / protocol version / op count
        "shutdown",  // end the session cleanly
    };
    return kMethods;
}

// True when `name` is a method this server implements.
inline bool is_method(const std::string& name) {
    for (const auto& m : method_names())
        if (m == name) return true;
    return false;
}

// ---------------------------------------------------------------------------
// Op names.
//
// A mirror of the op kinds apply_op() dispatches on in src/ops/ops.cpp. It is
// advisory only: the driver forwards every op object to apply_op() verbatim and
// lets it decide, so an op added to ops.cpp is reachable over this interface
// the moment it compiles. This list exists so `ping` can report coverage and so
// a typo can be answered with the list of names instead of a bare rejection.
//
// Keep in step with ops.cpp when adding an op; the [core] section of
// docs/RPC.md is generated from the same list.
// ---------------------------------------------------------------------------
inline const std::vector<std::string>& op_names() {
    static const std::vector<std::string> kOps = {
        // session / history
        "new", "undo", "redo",
        // objects
        "create", "delete", "duplicate", "rename", "select", "mode", "parent",
        // transforms and materials
        "move", "set_translation", "translate", "rotate", "set_rotation",
        "scale", "set_scale", "color", "set_material", "apply",
        // selection
        "select_faces", "select_edges", "select_verts", "select_vertices",
        "select_edge_loop", "select_edge_ring", "grow", "select_more",
        "invert", "linked",
        // mesh editing
        "extrude", "inset", "bevel", "loop_cut", "loopcut", "delete_faces",
        "subdivide", "subdiv", "merge", "weld", "weld_distance", "fill",
        "mirror", "solidify", "array", "spin", "bridge", "join", "ground",
        "to_ground", "origin", "triangulate", "poke", "flip", "flip_normals",
        "dissolve", "duplicate_faces", "separate", "smooth", "push", "sphere",
        "to_sphere", "flatten", "randomize", "bisect", "snap", "split",
        "connect",
        // rigging and animation
        "rig", "bind", "pose", "rest", "shape", "control_rig", "control_drive",
        "constraint_add", "constraint_apply", "foot_plant", "weight_cleanup",
        "rig_check", "mocap_import",
        // level of detail
        "lod", "export_lods",
        // B-Rep solids (v2.0 P7 slice 1)
        "solid_create", "solid_boolean", "solid_volume", "solid_check",
        "solid_tessellate", "solid_from_mesh",
        // Fillets (v2.0 P7 slice 3)
        "solid_fillet",
        // NURBS curves and surfaces (v2.0 P7 slice 2)
        "nurbs_curve", "nurbs_circle", "nurbs_surface", "nurbs_eval", "loft",
        "sweep", "revolve",
        // 2D sketch constraint solver (v2.0 P7 slice 4)
        "sketch_create", "sketch_add", "sketch_constrain", "sketch_solve",
        "sketch_report", "sketch_extrude",
        // Modifier stack (v2.0 P9 slice 1)
        "modifier_add", "modifier_remove", "modifier_set", "modifier_move",
        "modifier_eval", "modifier_apply",
        // lighting (v1.5 Pillar 4)
        "light_add", "light_set", "light_report",
        // import / export
        "import", "import_gltf", "import_obj", "import_fbx", "export_obj", "export_fbx",
        // textures
        "texture_import", "set_texture", "texture_create", "uv_box", "uv_planar",
        // kernel material repairs (v4.5): the Family F unfixable codes
        "normal_strength", "material_merge", "slot_clear",
        // UV unwrap + texture baking (v2.0 P10 slice 1)
        "uv_unwrap", "uv_report", "texture_bake",
        // mesh conditioning
        "decimate", "shade_smooth", "shade_flat", "recalc_normals", "separate_parts", "separate_loose",
        "subsurf", "subdivide_surface", "catmull_clark", "wireframe", "shrinkwrap",
        "boolean", "remesh", "displace", "skin",
        // retopology + sculpt (v2.0 P10 slice 2)
        "retopo", "sculpt",
        // path tracer (v2.0 P11 slice 1)
        "render_pathtrace",
        // volumes, SSS, compositing, denoise, light baking, IBL (v2.0 P11 slice 2)
        "env_set", "fog_set", "render_compose", "render_denoise", "light_bake",
        "clip_create", "clip_list", "clip_set", "clip_delete", "key", "retarget",
        // animation, all of it (v4.0 P6): f-curves, easing, drivers,
        // NLA layering, baking, path motion planning
        "ease_eval", "curve_report", "curve_edit",
        "driver_add", "driver_remove", "driver_report", "driver_eval",
        "nla_add", "nla_remove", "nla_set", "nla_report",
        "anim_bake", "motion_path",
        // curves, text, metaballs, volumes, clouds (v4.0 P8)
        "text_create",
        "metaball_create", "metaball_add", "metaball_field",
        "metaball_polygonize",
        "cloud_create", "cloud_density", "cloud_report",
        "curve_measure", "curve_mesh",
        // physics (v4.0 P12): rigid, cloth, soft, particles, fields
        "physics_field", "physics_rigid", "physics_cloth",
        "physics_soft", "physics_particles",
        "graph_create", "graph_node", "graph_set", "graph_link", "graph_unlink",
        "graph_delete_node", "graph_info", "graph_types", "graph_evaluate",
        "graph_delete", "graph_param",
        // material shader graphs + glTF PBR compliance (v4.0 P5)
        "shader_create", "shader_node", "shader_set", "shader_link", "shader_unlink",
        "shader_delete_node", "shader_delete", "shader_report", "shader_eval",
        "shader_apply", "pbr_check",
        "symmetrize", "mirror_symmetry", "boundary", "extrude_individual",
        "rotate_verts", "scale_verts", "shear_verts",
        // animation and ik
        "frame_at", "set_frame", "ik", "ik_two_bone",
        // inspection
        "describe",
        // camera
        "lookat", "frame", "focus", "set_camera",
        // intent compilation, Family A (v3.0 P13 slice 1)
        "intent_compile", "intent_clarify", "intent_conformance", "intent_deviate",
        "intent_infer_params", "intent_negatives", "intent_multimodal", "intent_spec_diff",
        "intent_to_tests", "intent_from_doc", "intent_completeness", "intent_assumptions",
        "intent_decompose", "intent_expand_set", "intent_ambiguity_report", "intent_style_lock",
        // P13 registry (v3.0 P13 slice 1)
        "p13_list", "p13_status",
        // self-verification, Family B (v3.0 P13 slice 2)
        "verify_render_critique", "verify_silhouette", "verify_proportion",
        "verify_conform", "verify_multi_view", "verify_topology_health",
        "verify_repair_plan", "verify_adversarial", "verify_confidence",
        "verify_uncertainty", "verify_hallucination_guard", "verify_convergence",
        "verify_contact_sheet", "verify_material_critique", "verify_render_classify",
        "verify_oracle_synth", "verify_evidence", "verify_self_diff",
        "verify_regression_gate", "verify_spec_oracle_run",
        // provenance and determinism, Family C (v3.0 P13 slice 3)
        "prov_seed", "prov_recipe", "prov_replay", "prov_stamp",
        "prov_environment", "prov_rng_isolation", "prov_determinism_check",
        "prov_cross_machine", "prov_vertex_lineage", "prov_scene_graph_lineage",
        "prov_change_journal", "prov_rebuild_verify", "prov_tamper_detect",
        "prov_lineage_through_edit", "prov_semantic_diff", "prov_intent_diff",
        "prov_braid_commit", "prov_recipe_portable", "prov_recipe_minimize",
        "prov_honest_origin",
        // agent protocol, Family D (v3.0 P13 slice 4)
        "proto_schema", "proto_capabilities", "proto_gap", "proto_transaction",
        "proto_dry_run", "proto_idempotency", "proto_preconditions",
        "proto_postconditions", "proto_invariants", "proto_readonly",
        "proto_fork", "proto_lock", "proto_lease", "proto_cost_estimate",
        "proto_budget_plan", "proto_constraint_solve", "proto_parallel_partition",
        "proto_partial_failure", "proto_checkpoint", "proto_job", "proto_stream",
        "proto_dep_resolve", "proto_error_taxonomy", "proto_self_describing_error",
        "proto_status", "proto_namespace", "proto_receipt", "proto_plan_apply",
        "proto_cost_benefit", "proto_opset_version",
        // Family E (P13 slice 5): generation strategy.
        "gen_seed_search", "gen_population", "gen_novelty", "gen_quarantine",
        "gen_budget_first", "gen_family", "gen_style_transfer", "gen_set_coherence",
        "gen_diversity", "gen_coverage", "gen_gap_drive", "gen_cluster_prompts",
        "gen_retry_strategy", "gen_learn_prompt", "gen_category_templates",
        "gen_negative_prompt", "gen_weight_schedule", "gen_curriculum",
        "gen_reference_lock", "gen_batch_scoring",
        // Family F (P13 slice 6): verification as a service.
        "gate_validate", "gate_budget", "gate_report", "gate_preflight",
        "gate_import_sim", "gate_perf_predict", "gate_texture_budget",
        "gate_shader_variants", "gate_lod_chain", "gate_collision_proxy",
        "gate_material_count", "gate_uv_overlap", "gate_texel_density",
        "gate_normal_strength", "gate_nonmanifold", "gate_degenerate",
        "gate_scale_consistency", "gate_naming", "gate_interpenetration",
        "gate_fixable",
        // Family G (P13 slice 7): novel geometry intelligence.
        "geo_explain", "geo_defect_survey", "geo_mesh_diff", "geo_canonicalize",
        "geo_curvature_budget", "geo_poly_attribution", "geo_cost_per_pixel",
        "geo_silhouette_decimate", "geo_lod_autorepair", "geo_symmetry_detect",
        "geo_symmetry_repair", "geo_anomaly", "geo_health_score",
        "geo_budget_allocate", "geo_detail_allocate", "geo_engine_breakage",
        "geo_pack_feedback", "geo_rig_from_image", "geo_retopo_agent",
        "geo_complexity_map",
        // Family H (P13 slice 8): cross-engine interop. H17 Alembic
        // (P13 H17 slice): Ogawa .abc read/write via the real Alembic
        // 1.8.12 SDK, vendored under engine/third_party/alembic.
        "interop_intent_preserving", "interop_lossy_predict", "interop_auto_format",
        "interop_multi_target", "interop_roundtrip_gate", "interop_extension_aware",
        "interop_unit_normalize", "interop_material_intent", "interop_rig_map_infer",
        "interop_retarget_foot", "interop_axis_convert", "interop_bake_transforms",
        "interop_fbx_write", "interop_fbx_read", "interop_step", "interop_usd",
        "interop_alembic", "interop_stl", "interop_ply",
        "interop_compat_report",
        // Family I (P13 slice 9): rigging and animation intelligence.
        "rig_from_proportions", "rig_family", "rig_digitigrade", "rig_facial",
        "rig_control_rig", "rig_map_infer", "rig_retarget", "rig_foot_slide",
        "rig_ground_align", "rig_pole_vector", "rig_fk_ik_blend", "rig_weight_norm",
        "rig_mocap_import", "rig_motion_blend", "rig_procedural_gait",
        "rig_motion_plan", "rig_validate", "rig_solve_report",
        // Family J (P13 slice 10): mem20 substrate integration.
        "mem_toolchest", "mem_catalog", "mem_braid", "mem_skill_capture",
        "mem_crew_fanout", "mem_task_split", "mem_cross_tool", "mem_fallback_label",
        "mem_roadmap_report", "mem_confidence_handoff", "mem_capability_advertise",
        "mem_failure_log", "mem_recipe_share", "mem_dedup", "mem_request_queue",
        "mem_request_protocol", "mem_quota", "mem_lifecycle", "mem_release_bundle",
        "mem_trump",
        // Family K (P13 slice 11): the MSPaint floor.
        "ux_single_canvas", "ux_plain_errors", "ux_prompt_to_asset", "ux_nl_select",
        "ux_progressive", "ux_assumption_prompt", "ux_explain_undo", "ux_canvas_markers",
        "ux_plain_diff", "ux_plain_confidence",
        // Family L (P13 slice 12): the generative pipeline layer.
        "gen_provider_registry", "gen_hardware_preflight", "gen_licence_gate",
        "gen_checkout_provenance", "gen_revision_pin", "gen_worker_dispatch",
        "gen_capability_route", "gen_cost_estimate", "gen_weight_prefetch",
        "gen_pipeline_graph", "gen_stage_lineage", "gen_cross_modal_verify",
        "gen_degradation_report", "gen_fallback_chain", "gen_plan_dryrun",
        "gen_gpu_budget", "gen_batch_shard", "gen_quarantine_class",
        "gen_cross_host_replay", "gen_weight_verify", "gen_latent_roundtrip",
        "gen_seed_derive", "gen_negative_report", "gen_multiview_consistency",
        "gen_camera_path", "gen_gp_buffer", "gen_novelview_video",
        "gen_interp_validate", "gen_video_to_4d", "gen_unified_raster",
        "gen_keyframe_sheet", "gen_video_gate", "gen_av_sync_verify",
        "gen_temporal_score", "gen_flicker_detect", "gen_geometry_video_roundtrip",
        "gen_prompt_route", "gen_auto_escalate", "gen_confidence_propagate",
        "gen_prompt_cache", "gen_review_report", "gen_stage_contract",
        "gen_repro_bundle",
        // v4.5 slice 6: real CPU neural inference behind Family L.
        "gen_neural_status", "gen_neural_generate",
        // P17 slice 1: the brief-to-catalogue factory loop.
        "factory_submit", "factory_queue", "factory_run", "factory_status",
        "factory_ground", "factory_video", "factory_neural", "factory_cost",
        "factory_cancel", "factory_report",
        // P17 slice 2: placement, retry, game-test feedback, batch runs,
        // video-engine shots.
        "factory_retry", "factory_gametest", "factory_batch", "factory_shot",
        // P14 sequencer + motion tracking (v4.0 slice 7).
        "seq_config", "seq_add", "seq_remove", "seq_report", "seq_render",
        "track_points", "track_camera", "track_validate",
        // P15 FreeCAD tail (v4.0 slice 8).
        "draft_create", "draft_add", "draft_report", "draft_export",
        "cam_toolpath", "robot_create", "robot_fk", "robot_ik",
        "bim_element", "bim_report", "inspect_deviation",
        "measure_query",
        // Beyond v3.0 collaborative agent modelling (v4.0 slice 10).
        "collab_join", "collab_leave", "collab_presence",
        "collab_submit", "collab_undo", "collab_log", "collab_replay",
        // Beyond v3.0 public asset marketplace (v4.0 slice 11).
        "market_list", "market_search", "market_listing",
        "market_acquire", "market_delist", "market_verify",
        "market_ledger",
        // Beyond v3.0 manufacture-grade solid kernel (v4.0 slice 12).
        "solid_manufacture_check",
        // v4.5 slice 8: beauty — critique loop, wear, form language,
        // neural-as-clay finishing, presentation, verdict.
        "beauty_critique", "beauty_form", "beauty_wear",
        "beauty_finish_texture", "beauty_present", "beauty_compare",
        // v5 slice 2: reference library + OCR ingestion.
        "ref_subject_add", "ref_view_add", "ref_measure_add",
        "ref_palette_set", "ref_query", "ref_list", "ref_brief",
        "ref_verify", "ref_remove", "ref_ocr_status", "ref_ocr_ingest",
        // v5 slice 1: live viewport camera + lenses + pixel-code
        // measurement. Own-design agent instruments.
        "view_orbit", "view_pan", "view_zoom", "view_spin",
        "view_preset", "view_save", "view_recall", "view_focus",
        "view_turntable", "view_state",
        "lens_contour", "lens_depth", "lens_linework", "lens_normal",
        "lens_uv", "lens_material", "lens_section", "lens_ghost",
        "lens_curvature", "lens_thickness",
        "pixel_measure", "pixel_pick",
        // v5 slice 4: model-quality refinement. Own-design.
        "refine_seam_report", "refine_seam_blend",
        "refine_contour_smooth", "refine_proportions",
        "refine_symmetry", "refine_fair", "refine_silhouette",
        "refine_pass",
        // v5 slice 3: agent protocol depth + per-domain verification
        // triads. Own-design agent surface.
        "session_handoff", "session_resume", "session_digest",
        "txn_begin", "txn_apply", "txn_commit", "txn_rollback",
        "txn_status", "idem_apply", "idem_receipt", "cap_negotiate",
        "work_submit", "work_run", "work_status",
        "presence_heartbeat", "touch_conflicts",
        "verify_rig_check", "verify_rig_gate", "verify_rig_repair",
        "verify_anim_check", "verify_anim_gate", "verify_anim_repair",
        "verify_material_check", "verify_material_gate",
        "verify_material_repair",
        "verify_physics_check", "verify_physics_gate",
        "verify_physics_repair",
        "verify_seq_check", "verify_seq_gate", "verify_seq_repair",
        // v5 slice 5: UV flow + texture-space intelligence.
        // Own-design agent instruments/repairs.
        "uv_flow_report", "uv_flow_seams", "uv_density_report",
        "uv_direction_report", "uv_seam_visibility", "pattern_flow_check",
        "texture_probe", "texture_surface_report", "uv_atlas_report",
        "uv_worst_triangles", "uv_mirror_check", "uv_island_report",
        "uv_texel_footprint", "uv_seam_gate", "uv_unify_field",
        "uv_stitch_field", "uv_continuity_solve", "uv_phase_align",
        "uv_direction_align", "uv_wrap_axis", "uv_sphere_field",
        "uv_density_equalize", "uv_density_set", "uv_relax_field",
        "uv_seam_hide", "uv_atlas_pack", "pattern_texture_create",
        "uv_repair_pass",
        // v5 slice 6: material transmission. Own-design agent
        // instruments/repairs over KHR transmission/volume/ior.
        "transmission_report", "transmission_probe",
        "translucency_score", "see_through_check",
        "attenuation_report", "attenuation_curve",
        "thickness_measure", "fresnel_report", "refraction_report",
        "ior_sweep", "membrane_report", "light_through_report",
        "transmission_render_check", "transmission_compare",
        "transmission_audit", "transmission_gate",
        "transmission_set", "transmission_preset",
        "transmission_clear", "transmission_copy",
        "transmission_blend", "transmission_tune", "thickness_bake",
        "attenuation_fit", "transmission_repair", "membrane_make",
        "glass_make", "transmission_pass",
        // v8 slice 3: multi-interface geometric optics solver.
        "optics_trace_report", "optics_deviation_report",
        "optics_focus_report",
        // v5 slice 7: surface detail fields. Own-design agent
        // instruments/repairs over contour-bound patterns.
        "detail_field_list",
        "detail_field_inspect",
        "detail_density_report",
        "detail_flow_report",
        "pattern_scale_check",
        "detail_coverage_report",
        "detail_probe",
        "surface_relief_measure",
        "detail_wear_report",
        "detail_seam_report",
        "detail_kind_report",
        "detail_compare",
        "detail_audit",
        "detail_gate",
        "detail_field_create",
        "detail_field_remove",
        "detail_field_set",
        "detail_target_set",
        "detail_scale_set",
        "detail_scale_equalize",
        "detail_flow_align",
        "detail_wear_blend",
        "surface_relief_bake",
        "detail_texture_bake",
        "detail_preset_apply",
        "detail_copy",
        "detail_blend",
        "detail_repair_pass",
        // v5 slice 8: intent & planning. Declared intent, plan with
        // expected measurements, per-constraint grading, style vector.
        "intent_inspect",
        "intent_list",
        "intent_history",
        "intent_validate",
        "plan_inspect",
        "plan_next",
        "plan_coverage",
        "intent_check",
        "intent_diff",
        "intent_gate",
        "intent_score",
        "proportion_report",
        "style_fingerprint",
        "style_compare",
        "intent_material_report",
        "intent_part_report",
        "intent_quality_report",
        "intent_audit",
        "intent_declare",
        "intent_remove",
        "intent_amend",
        "plan_build",
        "proportion_target_set",
        "proportion_correct",
        "style_match",
        "style_capture",
        "intent_repair_pass",
        "intent_preset_apply",
        // v5 slice 9: provenance depth + collaboration merge.
        // Bounded journal queries, snapshots/branches, semantic
        // diff, three-way merge with measured conflicts, replay
        // proof, one-call audit.
        "provenance_query",
        "provenance_timeline",
        "part_history",
        "actor_report",
        "provenance_why",
        "provenance_chain",
        "history_diff",
        "scene_diff",
        "snapshot_list",
        "snapshot_inspect",
        "snapshot_compare",
        "branch_list",
        "merge_preview",
        "merge_history",
        "replay_verify",
        "audit_model",
        "snapshot_create",
        "snapshot_restore",
        "snapshot_remove",
        "snapshot_rename",
        "branch_scene",
        "branch_checkout",
        "branch_delete",
        "merge_scenes",
        "merge_resolve",
        "merge_abort",
        "provenance_annotate",
        "audit_record",
        // v5 slice 10: verification round 2 + deformation quality.
        "verify_rig_deep",
        "verify_anim_deep",
        "verify_material_deep",
        "verify_physics_deep",
        "skin_weight_audit",
        "weight_gradient_report",
        "deform_quality_report",
        "deform_volume_report",
        "deform_stretch_map",
        "deform_twist_report",
        "deform_joint_report",
        "pose_stress_test",
        "deform_compare",
        "corrective_list",
        "deform_gate",
        "deform_audit",
        "skin_weight_repair",
        "skin_weight_smooth",
        "skin_weight_prune",
        "skin_weight_transfer",
        "weight_mirror",
        "deform_correct",
        "deform_volume_restore",
        "deform_relax",
        "corrective_apply",
        "corrective_remove",
        "pose_stress_repair",
        "deform_repair_pass",
        // v5 slice 11: manufacture / CAM.
        "printability_report",
        "printability_gate",
        "overhang_report",
        "wall_thickness_report",
        "void_report",
        "min_feature_report",
        "bed_fit_report",
        "print_orient_search",
        "support_plan",
        "slice_layer_report",
        "slice_preview",
        "bridge_report",
        "tolerance_fit",
        "material_estimate",
        "print_time_estimate",
        "print_compare",
        "cam_audit",
        "print_orient_apply",
        "print_lay_flat",
        "support_generate",
        "support_remove",
        "wall_thicken",
        "tolerance_repair",
        "print_split",
        "print_scale_to_fit",
        "part_nest",
        "void_drain_hole",
        "cam_repair_pass",
        // v5 slice 12: interop verification + scene/lighting intelligence.
        "interop_roundtrip",
        "interop_loss_report",
        "engine_profile_list",
        "engine_profile_check",
        "scene_composition_report",
        "focal_hierarchy_report",
        "sight_line_report",
        "scale_consistency_report",
        "lighting_coverage_report",
        "lighting_contrast_report",
        "lighting_shadow_report",
        "lighting_score",
        "camera_framing_check",
        "shot_list_check",
        "framing_suggest",
        "scene_audit",
        "scene_gate",
        "lighting_three_point",
        "lighting_design_pass",
        "lighting_balance",
        "lighting_rig_remove",
        "camera_frame_subject",
        "shot_list_apply",
        "composition_arrange",
        "focal_emphasize",
        "interop_prepare",
        "interop_bake_detail",
        "scene_repair_pass",
        // v5 slice 13: neural depth.
        "neural_brief_inspect",
        "neural_brief_list",
        "neural_prompt_compile",
        "neural_seed_plan",
        "neural_conformance_report",
        "neural_palette_report",
        "neural_pattern_report",
        "neural_detail_scale_report",
        "neural_defect_report",
        "neural_style_score",
        "neural_variation_rank",
        "neural_variation_compare",
        "generation_provenance",
        "neural_repro_check",
        "neural_gate",
        "neural_audit",
        "neural_brief_create",
        "neural_brief_remove",
        "neural_texture_direct",
        "neural_style_transfer_measured",
        "neural_variation_set",
        "neural_variation_select",
        "neural_inpaint_repair",
        "neural_texture_grade",
        "neural_seam_repair",
        "neural_provenance_record",
        "neural_gate_record",
        "neural_repair_pass",
        // v5 slice 14: hair, fur & grooming intelligence.
        "groom_field_list",
        "groom_field_inspect",
        "groom_coverage_report",
        "groom_flow_report",
        "groom_density_report",
        "groom_bald_report",
        "groom_direction_break_report",
        "groom_state_report",
        "groom_silhouette_report",
        "groom_shell_report",
        "groom_compare",
        "groom_audit",
        "groom_gate",
        "groom_field_create",
        "groom_field_remove",
        "groom_field_set",
        "groom_target_set",
        "groom_preset_apply",
        "groom_state_apply",
        "groom_flow_align",
        "groom_density_equalize",
        "groom_bald_repair",
        "groom_length_set",
        "groom_blend",
        "groom_copy",
        "fur_shell_bake",
        "fur_fin_bake",
        "groom_repair_pass",
        // v5 slice 15: cloth & soft-body quality.
        "cloth_body_list",
        "cloth_body_inspect",
        "cloth_quality_report",
        "cloth_stretch_report",
        "cloth_shear_report",
        "cloth_wrinkle_report",
        "cloth_drape_report",
        "soft_body_volume",
        "soft_body_report",
        "collision_clearance",
        "membrane_tension",
        "membrane_flutter_report",
        "cloth_compare",
        "cloth_audit",
        "cloth_gate",
        "cloth_body_create",
        "cloth_body_remove",
        "cloth_body_set",
        "cloth_preset_apply",
        "cloth_pin_set",
        "cloth_drape_run",
        "cloth_relax",
        "soft_squash",
        "soft_inflate",
        "collision_repair",
        "membrane_tension_set",
        "cloth_copy",
        "cloth_repair_pass",
        // v8 slice 1: cloth self-collision.
        "cloth_self_collision_report",
        "cloth_self_collision_resolve",
        // v6 slice 1: animation depth.
        "motion_quality_report",
        "motion_arc_report",
        "motion_spacing_report",
        "motion_velocity_report",
        "motion_acceleration_report",
        "motion_anticipation_report",
        "motion_followthrough_report",
        "foot_slide_report",
        "foot_contact_report",
        "loop_quality_report",
        "loop_seam_report",
        "retarget_fidelity_report",
        "timing_chart_report",
        "motion_hold_report",
        "motion_symmetry_report",
        "motion_energy_report",
        "motion_compare",
        "motion_audit",
        "motion_gate",
        "motion_smooth_repair",
        "motion_arc_repair",
        "motion_spacing_repair",
        "motion_anticipation_add",
        "motion_followthrough_add",
        "foot_slide_repair",
        "loop_repair",
        "motion_retarget_apply",
        "timing_retime",
        "motion_hold_add",
        "motion_ease_apply",
        "motion_key_reduce",
        "motion_bake_sampled",
        "motion_mirror_clip",
        "motion_repair_pass",
        // v6 slice 2: environment & world building.
        "terrain_measure",
        "terrain_slope_report",
        "terrain_elevation_report",
        "terrain_erosion_report",
        "terrain_water_report",
        "scatter_conformance_report",
        "scatter_density_report",
        "scatter_spacing_report",
        "biome_consistency_report",
        "biome_palette_report",
        "path_grade_report",
        "path_connectivity_report",
        "world_composition_report",
        "world_sightline_report",
        "world_scale_report",
        "world_compare",
        "world_audit",
        "world_gate",
        "terrain_generate",
        "terrain_erode",
        "terrain_smooth",
        "terrain_flatten_area",
        "terrain_raise_area",
        "scatter_apply",
        "scatter_remove",
        "scatter_repair",
        "scatter_thin",
        "biome_repair",
        "path_lay",
        "path_grade_repair",
        "landmark_place",
        "landmark_remove",
        "world_preset_apply",
        "world_repair_pass",
        // v6 slice 3: audio-reactive & performance.
        "audio_track_list",
        "audio_track_inspect",
        "audio_envelope_report",
        "audio_beat_report",
        "lip_sync_report",
        "lip_sync_offset_report",
        "viseme_coverage_report",
        "beat_alignment_report",
        "expression_report",
        "expression_asymmetry_report",
        "expression_readability_report",
        "expression_combination_report",
        "performance_timing_report",
        "dialogue_overlap_report",
        "reaction_timing_report",
        "envelope_correlation_report",
        "performance_audit",
        "performance_gate",
        "audio_track_declare",
        "audio_track_remove",
        "audio_track_copy",
        "audio_wav_analyze",
        "viseme_preset_apply",
        "lip_sync_bake",
        "lip_sync_repair",
        "beat_accent_add",
        "beat_snap_repair",
        "expression_preset_apply",
        "expression_symmetry_repair",
        "expression_blend_repair",
        "envelope_drive_bake",
        "performance_retime",
        "reaction_add",
        "performance_repair_pass",
        // v6 slice 8: agent collaboration round 2.
        "crew_task_list",
        "crew_task_inspect",
        "crew_plan_report",
        "crew_dependency_report",
        "crew_claim_conflict_report",
        "crew_lease_report",
        "crew_workload_report",
        "crew_review_report",
        "crew_consensus_report",
        "crew_handoff_report",
        "crew_ownership_report",
        "crew_blocked_report",
        "crew_schedule_report",
        "crew_coverage_report",
        "crew_stale_report",
        "crew_quality_report",
        "crew_audit",
        "crew_gate",
        "crew_task_declare",
        "crew_task_remove",
        "crew_task_copy",
        "crew_task_decompose",
        "crew_task_claim",
        "crew_task_release",
        "crew_task_progress",
        "crew_task_complete",
        "crew_task_block",
        "crew_review_submit",
        "crew_handoff_offer",
        "crew_handoff_accept",
        "crew_consensus_vote",
        "crew_lease_extend",
        "crew_reassign",
        "crew_repair_pass",
        // v6 slice 9: quality capstone.
        "golden_list",
        "golden_inspect",
        "golden_compare_report",
        "golden_drift_report",
        "quality_score_report",
        "quality_family_rollup_report",
        "quality_trend_report",
        "quality_regression_report",
        "quality_budget_report",
        "release_readiness_report",
        "quality_coverage_report",
        "golden_staleness_report",
        "quality_waiver_report",
        "quality_outlier_report",
        "quality_consistency_report",
        "quality_evidence_report",
        "capstone_audit",
        "capstone_gate",
        "golden_declare",
        "golden_declare_from_metrics",
        "golden_remove",
        "golden_copy",
        "golden_repin",
        "golden_accept_drift",
        "golden_tolerance_set",
        "quality_budget_set",
        "quality_run_record",
        "quality_waiver_grant",
        "quality_waiver_revoke",
        "release_candidate_declare",
        "quality_name_repair",
        "quality_orphan_prune",
        "quality_material_repair",
        "capstone_repair_pass",
        // v6 slice 10: delivery & accessibility.
        "delivery_profile_list",
        "delivery_profile_inspect",
        "delivery_size_report",
        "delivery_budget_report",
        "delivery_platform_fit_report",
        "delivery_manifest_report",
        "delivery_dependency_report",
        "delivery_license_report",
        "delivery_attribution_report",
        "delivery_checksum_report",
        "delivery_readiness_report",
        "delivery_audit",
        "delivery_gate",
        "accessibility_report",
        "alt_text_coverage_report",
        "alt_text_inspect",
        "color_vision_report",
        "material_contrast_report",
        "motion_safety_report",
        "naming_convention_report",
        "name_charset_report",
        "scale_plausibility_report",
        "unit_consistency_report",
        "accessibility_gate",
        "delivery_profile_declare",
        "delivery_profile_remove",
        "delivery_profile_copy",
        "delivery_budget_set",
        "delivery_platform_set",
        "license_declare",
        "attribution_add",
        "attribution_remove",
        "alt_text_set",
        "alt_text_clear",
        "alt_text_generate",
        "alt_text_generate_all",
        "naming_repair",
        "scale_normalize",
        "color_vision_repair",
        "material_contrast_repair",
        "motion_safety_repair",
        "delivery_manifest_pin",
        "accessibility_repair_pass",
        "delivery_repair_pass",
        // v6 slice 7: water & fluids surface.
        "water_body_list",
        "water_body_inspect",
        "waterline_report",
        "water_surface_report",
        "wave_spectrum_report",
        "foam_coverage_report",
        "flow_field_report",
        "current_report",
        "splash_report",
        "buoyancy_report",
        "waterline_contact_report",
        "shoreline_report",
        "water_clarity_report",
        "tide_report",
        "water_volume_report",
        "ripple_report",
        "water_sim_report",
        "water_audit",
        "water_gate",
        "water_body_declare",
        "water_body_remove",
        "water_body_copy",
        "water_surface_generate",
        "water_level_set",
        "wave_preset_apply",
        "flow_field_set",
        "foam_apply",
        "splash_emit",
        "ripple_emit",
        "tide_set",
        "waterline_repair",
        "foam_repair",
        "flow_repair",
        "water_calm",
        "water_sim_step",
        "water_repair_pass",
        // v6 slice 6: architecture & hard-surface.
        "building_list",
        "building_inspect",
        "building_intent_report",
        "building_proportion_report",
        "floor_plan_report",
        "room_program_report",
        "circulation_report",
        "egress_report",
        "opening_report",
        "daylight_report",
        "sky_visibility_report",
        "sun_path_report",
        "direct_sun_report",
        "ventilation_proxy_report",
        "structural_grid_report",
        "facade_rhythm_report",
        "interior_exterior_report",
        "modular_kit_report",
        "clearance_report",
        "building_audit",
        "building_gate",
        "building_declare",
        "building_remove",
        "building_copy",
        "building_generate",
        "building_intent_set",
        "room_add",
        "room_remove",
        "opening_add",
        "opening_remove",
        "modular_kit_apply",
        "proportion_repair",
        "circulation_repair",
        "opening_repair",
        "facade_rhythm_repair",
        "building_rescale",
        "building_repair_pass",
        // v6 slice 5: vegetation & organic growth.
        "vegetation_list",
        "vegetation_inspect",
        "growth_model_report",
        "branch_structure_report",
        "branch_angle_report",
        "phyllotaxis_report",
        "canopy_report",
        "root_structure_report",
        "seasonal_state_report",
        "plant_health_report",
        "growth_rate_report",
        "biome_fit_report",
        "vegetation_spacing_report",
        "light_competition_report",
        "pruning_need_report",
        "branch_crossing_report",
        "vegetation_audit",
        "vegetation_gate",
        "vegetation_declare",
        "vegetation_remove",
        "vegetation_copy",
        "vegetation_grow",
        "vegetation_age_advance",
        "season_set",
        "moisture_set",
        "vegetation_prune",
        "branch_angle_repair",
        "phyllotaxis_repair",
        "canopy_thin",
        "root_extend",
        "vegetation_transplant",
        "vegetation_tend",
        "vegetation_grove_plant",
        "vegetation_repair_pass",
        // v8 slice 2: vegetation feedback (measured light/space).
        "vegetation_light_report",
        "vegetation_growth_step",
        "vegetation_grove_growth_step",
        // v6 slice 4: destruction & dynamics quality.
        "destruction_body_list",
        "destruction_body_inspect",
        "fracture_pattern_report",
        "shard_report",
        "damage_state_report",
        "debris_budget_report",
        "debris_coverage_report",
        "structural_integrity_report",
        "collapse_sequence_report",
        "collapse_prediction_report",
        "impact_energy_report",
        "fracture_plausibility_report",
        "debris_velocity_report",
        "damage_history_report",
        "support_load_report",
        "destruction_audit",
        "destruction_gate",
        "reset_readiness_report",
        "dynamics_stability_report",
        "destruction_body_declare",
        "destruction_body_remove",
        "destruction_body_copy",
        "fracture_generate",
        "fracture_refine",
        "damage_apply",
        "debris_spawn",
        "debris_settle",
        "debris_prune",
        "support_link_add",
        "support_link_remove",
        "collapse_sequence_set",
        "collapse_step",
        "fracture_repair",
        "destruction_reset",
        "destruction_repair_pass",
        "debris_contact_report",
        "debris_contact_resolve",
        "constraint_offset_report",
        "constraint_stack_report",
        "pose_delta_report",
        "ik_reach_report",
        "ik_chain_audit",
        "bone_path_report",
        "bone_path_compare",
        "bone_coverage_report",
        "pose_snapshot_compare",
        "bone_stretch_report",
        "rig_domain_audit",
        "constraint_stack_repair",
        "pose_commit_rest",
        "breakdown_pose_synthesize",
        "constraint_transfer",
        "pose_transfer",
        "rig_domain_repair_pass",
        "constraint_residual_report",
        "constraint_dependency_audit",
        "constraint_influence_report",
        "rest_bind_audit",
        "ik_solve_verify",
        "bone_axis_report",
        "pose_symmetry_report",
        "bone_hierarchy_report",
        "bone_motion_census",
        "pose_range_report",
        "control_rig_audit",
        "rig_round2_audit",
        "constraint_bake_pass",
        "rest_bind_repair",
        "pose_symmetry_repair",
        "bone_stretch_repair",
        "sim_cache_list",
        "sim_cache_inspect",
        "sim_cache_integrity_report",
        "sim_cache_staleness_report",
        "sim_cache_frame_report",
        "sim_cache_compare",
        "sim_cache_replay_verify",
        "solver_state_audit",
        "mass_property_report",
        "momentum_energy_report",
        "sim_budget_report",
        "physics_domain_audit",
        "sim_cache_bake",
        "sim_cache_repair",
        "sim_cache_prune",
        "physics_domain_repair_pass",
        "mesh_attribute_list",
        "mesh_attribute_report",
        "mesh_topology_census",
        "mesh_valence_report",
        "mesh_face_quality_report",
        "mesh_edge_length_report",
        "mesh_island_report",
        "mesh_symmetry_report",
        "mesh_dihedral_report",
        "mesh_normal_deviation_report",
        "mesh_quad_pairing_report",
        "mesh_domain_audit",
        "mesh_attribute_declare",
        "mesh_attribute_convert_domain",
        "mesh_attribute_repair",
        "mesh_quad_reconstruct",
        "mesh_sharp_edge_split",
        "mesh_domain_repair_pass",
        "curve_curvature_report",
        "curve_continuity_report",
        "curve_self_intersection_report",
        "curve_parameterization_report",
        "curve_tube_audit",
        "text_layout_report",
        "text_fit_report",
        "metaball_topology_report",
        "metaball_blend_report",
        "cloud_mass_report",
        "curve_domain_audit",
        "curve_resample",
        "curve_fair",
        "curve_endpoint_join",
        "metaball_threshold_solve",
        "curve_domain_repair_pass",
        // v8 slice 7: curves/text/metaballs round 2.
        "curve_torsion_report",
        "curve_proximity_report",
        "curve_frame_report",
        "text_wrap_report",
        "metaball_surface_report",
        "metaball_carve_report",
        "cloud_transmittance_report",
        "curve_round2_audit",
        "text_depth_solve",
        "curve_split_solve",
        "curve_simplify_solve",
        "curve_close_solve",
        "metaball_centroid_solve",
        "curve_round2_repair_pass",
        // v8 slice 4: loft repair + tube-sweep (#579/#580).
        "loft_audit_report", "loft_repair_pass", "tube_sweep_solve",
        "transform_health_report",
        "hierarchy_report",
        "world_bounds_report",
        "object_overlap_report",
        "origin_offset_report",
        "instance_sharing_report",
        "transform_distance_report",
        "placement_audit",
        "subtree_mass_report",
        "naming_audit",
        "object_domain_audit",
        "reparent_preserve_world",
        "transform_mirror_normalize",
        "object_ground_snap",
        "object_align_bounds",
        "object_distribute",
        "mesh_unshare",
        "object_domain_repair_pass",
        "object_type_census_report",
        "transform_inheritance_report",
        "object_dependency_report",
        "pivot_orientation_report",
        "object_proximity_report",
        "object_alignment_audit",
        "export_manifest_report",
        "light_probe_coverage_report",
        "object_round2_audit",
        "instance_realize_solve",
        "object_scale_bake_solve",
        "transform_reset_solve",
        "object_grid_snap_solve",
        "object_copy_transform_solve",
        "object_round2_repair_pass",
        "graph_topology_report",
        "graph_socket_audit",
        "graph_parameter_audit",
        "graph_group_dependency_report",
        "graph_cost_report",
        "graph_param_sweep",
        "shader_topology_report",
        "shader_socket_audit",
        "shader_value_range_report",
        "graph_domain_audit",
        "graph_dead_node_prune",
        "graph_link_repair",
        "shader_dead_node_prune",
        "shader_link_repair",
        "graph_domain_repair_pass",
        "clip_census_report",
        "track_key_audit",
        "clip_timing_report",
        "clip_extrapolation_report",
        "driver_graph_audit",
        "nla_stack_audit",
        "clip_coverage_report",
        "anim_domain_audit",
        "clip_key_clean",
        "clip_track_transfer",
        "clip_merge",
        "clip_envelope_key",
        "nla_strip_repair",
        "driver_repair",
        "anim_domain_repair_pass",
        "track_record_list",
        "track_quality_report",
        "track_coverage_report",
        "track_outlier_report",
        "stabilization_report",
        "bundle_cloud_report",
        "mask_coverage_report",
        "tracking_domain_audit",
        "track_clean",
        "track_gap_fill",
        "track_smooth",
        "track_average_synthesize",
        "mask_declare",
        "mask_transform",
        "tracking_domain_repair_pass",
        "material_census_report",
        "material_compare_report",
        "texture_census_report",
        "texture_sample_report",
        "texture_histogram_report",
        "texture_tileability_report",
        "material_energy_report",
        "render_readiness_report",
        "material_domain_audit",
        "material_transfer",
        "material_variant_synthesize",
        "texture_resize_solve",
        "texture_tile_repair",
        "reference_plane_declare",
        "material_domain_repair_pass",
        "seq_retiming_report",
        "seq_transition_report",
        "seq_render_plan_report",
        "seq_domain_audit",
        "stroke_census_report",
        "stroke_geometry_report",
        "seq_retiming_solve",
        "seq_transition_solve",
        "seq_mask_attach",
        "seq_strip_transform_solve",
        "seq_group_shift_solve",
        "seq_domain_repair_pass",
        "stroke_declare",
        "stroke_interpolate_synthesize",
        "stroke_simplify_solve",
        "stroke_repair_pass",
        "sculpt_accel_audit",
        "paint_coverage_report",
        "script_audit",
        "script_normalize_solve",
        "capability_manifest_audit",
        "capability_manifest_repair",
        "attribute_table_query",
        "final_domain_audit",
        "sculpt_mask_cavity_declare",
        "sculpt_mask_extract",
        "sculpt_mask_filter_solve",
        "sculpt_filter_solve",
        "sculpt_pivot_solve",
        "paint_layer_declare",
        "paint_stencil_solve",
        "paint_stroke_solve",
    };
    return kOps;
}

// True when `name` appears in the advisory op table.
inline bool is_op_name(const std::string& name) {
    for (const auto& o : op_names())
        if (o == name) return true;
    return false;
}

inline std::size_t op_count() { return op_names().size(); }

// The closest known op name to `name`, or "" when nothing is close enough.
// Deliberately tiny: a case difference or a dropped/extra character is what a
// hand-written call usually gets wrong. Used only to make a typo's error data
// helpful — it never changes whether an op runs.
inline std::string nearest_op(const std::string& name) {
    if (name.empty()) return "";
    auto folded = [](std::string s) {
        for (char& c : s)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        return s;
    };
    std::string want = folded(name);
    for (const auto& o : op_names()) {
        if (folded(o) == want) return o;  // only a case difference
    }
    std::size_t best = std::string::npos;
    std::string hit;
    for (const auto& o : op_names()) {
        // A dropped or extra character is at most 3 apart in length,
        // either way: the candidate may be longer (caller dropped a
        // character, e.g. "decimat" for "decimate") or shorter (caller
        // added one). The shorter string must appear, in order, in
        // the longer one. (An earlier version only accepted candidates
        // shorter than the input, so a dropped character — the common
        // typo — could never match, and the cost underflowed for the
        // extra-character case; the second loop could never return.)
        const std::size_t cost =
            o.size() > want.size() ? o.size() - want.size() : want.size() - o.size();
        if (cost > 3) continue;
        const std::string& shorter = o.size() <= want.size() ? o : want;
        const std::string& longer = o.size() <= want.size() ? want : o;
        std::size_t i = 0, j = 0;
        while (i < shorter.size() && j < longer.size()) {
            if (shorter[i] == longer[j]) ++i;
            ++j;
        }
        if (i != shorter.size()) continue;
        if (cost < best) {
            best = cost;
            hit = o;
        }
    }
    return best <= 3 ? hit : std::string();
}

}  // namespace rpc
}  // namespace kiln
