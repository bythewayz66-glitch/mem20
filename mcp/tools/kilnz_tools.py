"""mem20kilnz MCP tools — the asset build gate.

Exposes the kiln's pre-build/post-build gate to any MCP host. Every tool routes
through ``mem20kilnz.ecosystem``, so a call from a client exercises the same
cross-subsystem wiring the tests do: grounded recall from ``memory_engine``, the
epistemic veto from ``mem20crewz``, AST checks from ``mem20verify``, fidelity
from ``mem20dreamz`` and the char-MLP perplexity from ``mem20corez``.

Tools:

- ``kilnz_status``   — is the kiln importable, and what does it wire to
- ``kilnz_ground``   — grounded context about an asset family before a build
- ``kilnz_gate``     — judge a build result before the asset ships
- ``kilnz_budget``   — check a triangle count against the authored budget table
- ``kilnz_uvflow``   — run a v5 slice 5 UV-flow / texture-space op in the engine
- ``kilnz_transmission`` — run a v5 slice 6 material-transmission op in the engine
- ``kilnz_detail`` — run a v5 slice 7 surface-detail-field op in the engine
- ``kilnz_intent`` — run a v5 slice 8 intent & planning op in the engine
- ``kilnz_lineage`` — run a v5 slice 9 provenance/merge op in the engine
- ``kilnz_deform`` — run a v5 slice 10 verification/deformation op in the engine
- ``kilnz_cam`` — run a v5 slice 11 manufacture/CAM op in the engine
- ``kilnz_stage`` — run a v5 slice 12 interop/scene/lighting op in the engine
- ``kilnz_neural`` — run a v5 slice 13 neural-depth op in the engine
- ``kilnz_groom`` — run a v5 slice 14 grooming op in the engine
- ``kilnz_cloth`` — run a v5 slice 15 cloth/soft-body op in the engine
- ``kilnz_motion`` — run a v6 slice 1 animation-depth op in the engine
- ``kilnz_world`` — run a v6 slice 2 environment/world-building op in the engine
- ``kilnz_audio`` — run a v6 slice 3 audio-reactive/performance op in the engine
- ``kilnz_destruction`` — run a v6 slice 4 destruction/dynamics op in the engine
- ``kilnz_vegetation`` — run a v6 slice 5 vegetation/organic-growth op in the engine
- ``kilnz_architecture`` — run a v6 slice 6 architecture/hard-surface op in the engine
- ``kilnz_water`` — run a v6 slice 7 water/fluids-surface op in the engine
- ``kilnz_crew`` — run a v6 slice 8 agent-collaboration op in the engine
- ``kilnz_capstone`` — run a v6 slice 9 quality-capstone op in the engine
- ``kilnz_delivery`` — run a v6 slice 10 delivery/accessibility op in the engine

The import is lazy and guarded: a host that has not installed the kiln still
gets ``kilnz_status`` reporting the absence, rather than a server that fails to
start.
"""
from __future__ import annotations

import json
import os
import sys
from typing import Any, Dict

try:
    from mcp.server import Server
    from mcp.server.lowlevel.server import ServerRequestContext
    import mcp_types as mt
    MCP_SDK_AVAILABLE = True
    MCP_SDK_IMPORT_ERROR = None
except ImportError as _mcp_sdk_exc:  # pragma: no cover - only without the SDK
    # Never sys.exit() at import time: pytest imports this module during
    # collection and a SystemExit aborts the whole session instead of
    # reporting one collection error. Full note in mcp/server.py.
    MCP_SDK_AVAILABLE = False
    MCP_SDK_IMPORT_ERROR = _mcp_sdk_exc

_REPO_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
if _REPO_ROOT not in sys.path:
    sys.path.insert(0, _REPO_ROOT)

#: The subsystems this surface depends on, in the order a build uses them.
KILNZ_SUBSYSTEMS = (
    "memory_engine", "mem20crewz", "mem20verify", "mem20dreamz", "mem20corez",
    "mem20cliz",
)


def _ecosystem():
    """Import mem20kilnz.ecosystem, preferring the project directory.

    The estate layout is ``<repo>/mem20kilnz/mem20kilnz/``, so the repo root
    alone resolves the *outer* directory as a namespace package. Put the project
    directory first so the real package wins.
    """
    project = os.path.join(_REPO_ROOT, "mem20kilnz")
    if project not in sys.path:
        sys.path.insert(0, project)
    from mem20kilnz import ecosystem  # type: ignore[import-not-found]
    return ecosystem


class KilnzToolsMixin:
    """mem20kilnz tools for the mem20 MCP server."""

    def register_kilnz_tools(self):
        self.tools["kilnz_status"] = mt.Tool(
            name="kilnz_status",
            title="Kiln Status",
            description=(
                "Report whether the mem20kilnz asset kiln is importable and "
                "which mem20 subsystems its build gate wires to."
            ),
            inputSchema={"type": "object", "properties": {}},
        )
        self.tools["kilnz_ground"] = mt.Tool(
            name="kilnz_ground",
            title="Ground a Build",
            description=(
                "Read grounded facts about an asset family before a build. "
                "Simulated content is excluded by memory_engine's firewall."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "topic": {"type": "string", "description": "Memory topic"},
                    "k": {"type": "integer", "default": 5},
                },
            },
        )
        self.tools["kilnz_gate"] = mt.Tool(
            name="kilnz_gate",
            title="Judge a Build Result",
            description=(
                "Judge a build result before the asset ships: epistemic veto "
                "(mem20crewz), AST lint (mem20verify), fidelity/divergence "
                "(mem20dreamz) and corpus distance (mem20corez), grounded "
                "against memory_engine. Returns a per-subsystem report and a "
                "shippable verdict."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "brief": {"type": "string", "description": "The build brief"},
                    "result": {"type": "string", "description": "The build result"},
                    "topic": {"type": "string", "description": "Memory topic"},
                    "record": {"type": "boolean", "default": False,
                               "description": "Append the build to the ledger"},
                },
                "required": ["brief", "result"],
            },
        )
        self.tools["kilnz_budget"] = mt.Tool(
            name="kilnz_budget",
            title="Check a Triangle Budget",
            description=(
                "Check a triangle count against the authored budget table for an "
                "asset family, at a detail tier and LOD."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "family": {"type": "string", "description": "Asset family"},
                    "triangles": {"type": "integer"},
                    "lod": {"type": "integer", "default": 0},
                    "tier": {"type": "string", "default": "standard"},
                },
                "required": ["family", "triangles"],
            },
        )
        self.tools["kilnz_uvflow"] = mt.Tool(
            name="kilnz_uvflow",
            title="UV Flow / Texture-Space Op",
            description=(
                "Run one v5 slice 5 UV-flow or texture-space op "
                "(uv_flow_report, pattern_flow_check, uv_density_report, "
                "uv_seam_visibility, texture_probe, uv_stitch_field, "
                "uv_phase_align, uv_wrap_axis, uv_repair_pass, and the "
                "rest of the 28-op family) in the kiln engine. "
                "setup_ops build the scene first (create/uv_box/"
                "pattern_texture_create/...); params are the op's "
                "arguments. Returns the op's measured result JSON, "
                "including before/after numbers for repairs."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "op": {"type": "string",
                           "description": "UV-flow op name"},
                    "params": {"type": "object", "default": {},
                               "description": "Op arguments"},
                    "setup_ops": {"type": "array", "default": [],
                                  "items": {"type": "object"},
                                  "description": "Ops that build the scene first"},
                },
                "required": ["op"],
            },
        )

        self.tools["kilnz_transmission"] = mt.Tool(
            name="kilnz_transmission",
            title="Material Transmission Op",
            description=(
                "Run one v5 slice 6 material-transmission op "
                "(membrane_make, glass_make, transmission_preset, "
                "transmission_probe, translucency_score, "
                "see_through_check, transmission_audit, "
                "transmission_tune, transmission_pass, "
                "optics_trace_report, optics_deviation_report, "
                "optics_focus_report, and the rest "
                "of the 31-op family) in the kiln engine. Real "
                "transmission (KHR transmission/volume/ior), never "
                "opacity faking glass. v8 slice 3 optics: "
                "multi-interface geometric trace (medium stack, "
                "Snell/Fresnel/Beer-Lambert, TIR continues), "
                "deviation sweep vs analytic slab, bundle focus. "
                "setup_ops build the scene "
                "first; params are the op's arguments. Returns the "
                "op's measured result JSON, including before/after "
                "scores for repairs."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "op": {"type": "string",
                           "description": "Transmission op name"},
                    "params": {"type": "object", "default": {},
                               "description": "Op arguments"},
                    "setup_ops": {"type": "array", "default": [],
                                  "items": {"type": "object"},
                                  "description": "Ops that build the scene first"},
                },
                "required": ["op"],
            },
        )

        self.tools["kilnz_detail"] = mt.Tool(
            name="kilnz_detail",
            title="Surface Detail Field Op",
            description=(
                "Run one v5 slice 7 surface-detail-field op "
                "(detail_preset_apply, detail_field_create, "
                "pattern_scale_check, detail_flow_report, "
                "detail_scale_equalize, detail_flow_align, "
                "detail_repair_pass, surface_relief_bake, and the "
                "rest of the 28-op family) in the kiln engine. "
                "Procedural wrinkle/scale/feather/spot/fur/stripe "
                "fields bound to parts with declared world feature "
                "size; pattern scale and contour alignment are "
                "measured, repairs report before/after. setup_ops "
                "build the scene first; params are the op's "
                "arguments."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "op": {"type": "string",
                           "description": "Detail-field op name"},
                    "params": {"type": "object", "default": {},
                               "description": "Op arguments"},
                    "setup_ops": {"type": "array", "default": [],
                                  "items": {"type": "object"},
                                  "description": "Ops that build the scene first"},
                },
                "required": ["op"],
            },
        )


        self.tools["kilnz_intent"] = mt.Tool(
            name="kilnz_intent",
            title="Intent & Planning Op",
            description=(
                "Run one v5 slice 8 intent & planning op "
                "(intent_declare, plan_build, intent_check, "
                "intent_diff, intent_gate, proportion_correct, "
                "style_fingerprint, style_compare, style_match, "
                "intent_repair_pass, and the rest of the 28-op "
                "family) in the kiln engine. The agent declares "
                "what the model should be (parts, proportions, "
                "materials, style, quality); Kilnz plans the build "
                "with expected measurements and grades the result "
                "per constraint. setup_ops build the scene first; "
                "params are the op's arguments."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "op": {"type": "string",
                           "description": "Intent/planning op name"},
                    "params": {"type": "object", "default": {},
                               "description": "Op arguments"},
                    "setup_ops": {"type": "array", "default": [],
                                  "items": {"type": "object"},
                                  "description": "Ops that build the scene first"},
                },
                "required": ["op"],
            },
        )

        self.tools["kilnz_lineage"] = mt.Tool(
            name="kilnz_lineage",
            title="Provenance & Merge Op",
            description=(
                "Run one v5 slice 9 provenance depth + collaboration "
                "merge op (provenance_query, part_history, "
                "snapshot_create, branch_scene, scene_diff, "
                "merge_preview, merge_scenes, merge_resolve, "
                "replay_verify, audit_model, and the rest of the "
                "28-op family) in the kiln engine. Bounded journal "
                "queries answer who/when/why; three-way merge "
                "combines two agents' edits from a common base with "
                "named measured conflicts. setup_ops build the "
                "scene first; params are the op's arguments."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "op": {"type": "string",
                           "description": "Provenance/merge op name"},
                    "params": {"type": "object", "default": {},
                               "description": "Op arguments"},
                    "setup_ops": {"type": "array", "default": [],
                                  "items": {"type": "object"},
                                  "description": "Ops that build the scene first"},
                },
                "required": ["op"],
            },
        )

        self.tools["kilnz_deform"] = mt.Tool(
            name="kilnz_deform",
            title="Verification & Deformation Op",
            description=(
                "Run one v5 slice 10 verification round 2 + "
                "deformation quality op (verify_rig_deep, "
                "verify_anim_deep, verify_material_deep, "
                "verify_physics_deep, skin_weight_audit, "
                "deform_twist_report, pose_stress_test, "
                "deform_correct, deform_gate, deform_audit, "
                "deform_repair_pass, mesh_attribute_declare, "
                "mesh_topology_census, mesh_quad_reconstruct, "
                "mesh_sharp_edge_split, mesh_domain_audit, "
                "material_census_report, texture_sample_report, "
                "texture_tileability_report, render_readiness_report, "
                "material_domain_audit, curve_torsion_report, "
                "curve_proximity_report, curve_frame_report, "
                "text_wrap_report, metaball_carve_report, "
                "cloud_transmittance_report, curve_round2_audit, "
                "object_type_census_report, "
                "export_manifest_report, instance_realize_solve, "
                "object_round2_audit, graph_output_sensitivity_report, "
                "graph_equivalence_report, graph_determinism_report, "
                "graph_scene_reference_audit, shader_sensitivity_report, "
                "mesh_corner_colour_audit, mesh_split_normal_audit, "
                "mesh_split_normal_repair_solve, mesh_knife_projection_audit, "
                "mesh_rip_seam_audit, mesh_duplicate_vertex_audit, "
                "mesh_circularize_deviation_report, mesh_round2_audit, "
                "material_palette_report, material_slot_report, "
                "texture_mipmap_report, texture_contrast_report, "
                "render_cost_report, texture_blur_solve, "
                "texture_levels_solve, material_blend_synthesize, "
                "and the rest of the 165-op "
                "family) in the kiln engine. Deep verification and "
                "deformation measured in numbers: posed-vs-rest "
                "volume loss, candy-wrapper collapse, correctives "
                "with gain searched against measured volume; v7 "
                "slice 7 mesh-domain instruments declare named "
                "measured attribute layers, convert domains with "
                "measured loss, census topology (Euler/genus), "
                "measure valence/face quality/symmetry/dihedral/"
                "normal deviation, reconstruct quads only above "
                "a quality gate and split vertices only across "
                "measured sharp edges; v7 slice 8 curve-domain "
                "instruments measure curvature/cusps, knot "
                "continuity, self-intersection, parameterization, "
                "tube-radius safety, loft_audit_report/"
                "loft_repair_pass/tube_sweep_solve (v8 slice 4: "
                "measured loft deviation/twist/orientation/"
                "self-intersection, correspondence repair, "
                "tube volume/area vs analytic), text layout/fit, metaball "
                "topology/blend/threshold-solving and cloud mass; "
                "v7 slice 9 object-domain instruments measure "
                "transform health/shear/cycles, world bounds, "
                "overlap/placement, origin offset, instance "
                "sharing, subtree mass and naming, and repair by "
                "world-preserving reparent, mirror normalization, "
                "ground snap, bounds alignment, distribution and "
                "mesh unsharing; v7 slice 10 node-graph "
                "instruments measure topology/reachability/"
                "dead nodes/cycles, socket and parameter "
                "audits, group dependencies, evaluation cost, "
                "parameter sweeps and shader value ranges, "
                "and repair by pruning and link repair; v8 "
                "slice 8 node-graph round 2 measures exposed-"
                "parameter output sensitivity (inert named), "
                "graph equivalence/determinism on evaluated "
                "copies, scene-reference and group-instance "
                "censuses, and shader equivalence/literal "
                "sensitivity; v7 "
                "slice 13 material-domain instruments census "
                "materials/textures (users, duplicates, "
                "unreferenced), sample/histogram/tileability-"
                "measure decoded PNG texels, judge energy and "
                "render readiness, and repair by transfer, "
                "variant synthesis, budget resize, tile repair, "
                "reference planes and dedupe; v8 slice 10 "
                "materials/rendering round 2 measures palette "
                "nearest/duplicate colours, slot usage/dangling, "
                "mip-chain drift, contrast/dynamic range and a "
                "stated-model render cost, and solves texture "
                "blur/levels and material blends measured. "
                "setup_ops build the scene first; params are the "
                "op's arguments."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "op": {"type": "string",
                           "description": "Verification/deformation op name"},
                    "params": {"type": "object", "default": {},
                               "description": "Op arguments"},
                    "setup_ops": {"type": "array", "default": [],
                                  "items": {"type": "object"},
                                  "description": "Ops that build the scene first"},
                },
                "required": ["op"],
            },
        )

        self.tools["kilnz_cam"] = mt.Tool(
            name="kilnz_cam",
            title="Manufacture / CAM Op",
            description=(
                "Run one v5 slice 11 manufacture/CAM op "
                "(printability_gate, print_orient_search, support_plan, "
                "slice_layer_report, tolerance_fit, material_estimate, "
                "wall_thicken, tolerance_repair, cam_repair_pass, and "
                "the rest of the 28-op family) in the kiln engine. "
                "Printer profiles (fdm_0.4/fdm_0.6/fdm_0.25/resin) "
                "drive measured printability evidence, orientation "
                "search, support generation, layer slicing as data, "
                "tolerance fit and repairs with before/after numbers. "
                "setup_ops build the scene first; params are the "
                "op's arguments."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "op": {"type": "string",
                           "description": "Manufacture/CAM op name"},
                    "params": {"type": "object", "default": {},
                               "description": "Op arguments"},
                    "setup_ops": {"type": "array", "default": [],
                                  "items": {"type": "object"},
                                  "description": "Ops that build the scene first"},
                },
                "required": ["op"],
            },
        )

        self.tools["kilnz_stage"] = mt.Tool(
            name="kilnz_stage",
            title="Interop / Scene / Lighting Op",
            description=(
                "Run one v5 slice 12 interop verification + "
                "scene/lighting intelligence op (interop_roundtrip, "
                "engine_profile_check, scene_composition_report, "
                "lighting_score, camera_framing_check, shot_list_check, "
                "lighting_three_point, scene_audit, scene_repair_pass, "
                "and the rest of the 28-op family) in the kiln engine. "
                "Round-trip loss is measured per field with unnamed "
                "loss as the failure bar; composition, lighting and "
                "framing are scored with stated models. setup_ops "
                "build the scene first; params are the op's arguments."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "op": {"type": "string",
                           "description": "Interop/scene/lighting op name"},
                    "params": {"type": "object", "default": {},
                               "description": "Op arguments"},
                    "setup_ops": {"type": "array", "default": [],
                                  "items": {"type": "object"},
                                  "description": "Ops that build the scene first"},
                },
                "required": ["op"],
            },
        )

        self.tools["kilnz_neural"] = mt.Tool(
            name="kilnz_neural",
            title="Neural Depth Op",
            description=(
                "Run one v5 slice 13 neural-depth op (neural_brief_create, "
                "neural_texture_direct, neural_variation_set, "
                "neural_conformance_report, neural_gate, neural_audit, "
                "and the rest of the 28-op family) in the kiln engine. "
                "Structured briefs direct real CPU generation; "
                "conformance, defects and provenance are measured, and "
                "failing assets are refused by name. No fake generation: "
                "backend refusals propagate. setup_ops build the scene "
                "first; params are the op's arguments."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "op": {"type": "string",
                           "description": "Neural-depth op name"},
                    "params": {"type": "object", "default": {},
                               "description": "Op arguments"},
                    "setup_ops": {"type": "array", "default": [],
                                  "items": {"type": "object"},
                                  "description": "Ops that build the scene first"},
                },
                "required": ["op"],
            },
        )

        self.tools["kilnz_groom"] = mt.Tool(
            name="kilnz_groom",
            title="Grooming Op",
            description=(
                "Run one v5 slice 14 grooming op (groom_preset_apply, "
                "groom_coverage_report, groom_bald_report, groom_gate, "
                "fur_shell_bake, groom_repair_pass, and the rest of "
                "the 41-op family) in the kiln engine. Hair direction/"
                "length/density fields bound to parts; coverage, flow, "
                "bald spots and direction breaks measured and named; "
                "shell/fin fur baked with silhouette softness vs the "
                "smooth control; v8 slice 11 strand-node "
                "instruments census real strand nodes by prefix, "
                "audit/share their materials, judge and solve "
                "alpha hair-card readiness, measure root density "
                "and batch-detach strands world-preserved; v9 "
                "hair cards generate/verify alpha strips and "
                "strand_batch_solve/strand_cost_report/"
                "strand_lod_solve batch strands into one node, "
                "measure node vs geometry cost, and keep a "
                "declared-distance LOD fraction. "
                "setup_ops build the scene first; "
                "params are the op's arguments."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "op": {"type": "string",
                           "description": "Grooming op name"},
                    "params": {"type": "object", "default": {},
                               "description": "Op arguments"},
                    "setup_ops": {"type": "array", "default": [],
                                  "items": {"type": "object"},
                                  "description": "Ops that build the scene first"},
                },
                "required": ["op"],
            },
        )

        self.tools["kilnz_cloth"] = mt.Tool(
            name="kilnz_cloth",
            title="Cloth & Soft-Body Op",
            description=(
                "Run one v5 slice 15 cloth/soft-body op "
                "(cloth_preset_apply, cloth_drape_run, "
                "cloth_quality_report, collision_clearance, "
                "soft_body_volume, membrane_flutter_report, "
                "cloth_gate, cloth_repair_pass, "
                "cloth_self_collision_report/resolve, and the "
                "rest of the 30-op family) in the kiln engine. Declared "
                "cloth/soft/membrane bodies with rest-shape "
                "snapshots; stretch/shear/wrinkle measured, drape "
                "convergence reported with named refusal on "
                "non-convergence, interpenetration named and "
                "repaired, volume preservation scored. setup_ops "
                "build the scene first; params are the op's arguments."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "op": {"type": "string",
                           "description": "Cloth/soft-body op name"},
                    "params": {"type": "object", "default": {},
                               "description": "Op arguments"},
                    "setup_ops": {"type": "array", "default": [],
                                  "items": {"type": "object"},
                                  "description": "Ops that build the scene first"},
                },
                "required": ["op"],
            },
        )

        self.tools["kilnz_motion"] = mt.Tool(
            name="kilnz_motion",
            title="Animation Depth Op",
            description=(
                "Run one v6 slice 1 animation-depth op "
                "(motion_quality_report, foot_slide_report, "
                "loop_quality_report, timing_chart_report, "
                "retarget_fidelity_report, motion_gate, "
                "motion_repair_pass, constraint_offset_report, "
                "ik_reach_report, pose_commit_rest, "
                "rig_domain_audit, track_quality_report, "
                "stabilization_report, mask_declare, "
                "seq_retiming_solve, seq_transition_solve, "
                "stroke_declare, stroke_geometry_report, "
                "constraint_residual_report, rest_bind_audit, "
                "ik_solve_verify, pose_symmetry_repair, "
                "rig_round2_audit, clip_bake_deviation_report, "
                "clip_adaptive_bake_solve, clip_reference_audit, "
                "track_overshoot_report, driver_sensitivity_report, "
                "clip_time_reverse_solve, track_velocity_report, "
                "track_gap_report, track_drift_report, "
                "track_pair_report, mask_overlap_report, "
                "mask_point_report, stabilization_solve, "
                "mask_simplify_solve, seq_frame_stack_report, "
                "seq_rendersize_solve, stroke_cap_solve, and the "
                "rest of the 170-op "
                "family) in the kiln engine. Motion quality "
                "measured from sampled world positions: spacing "
                "evenness, arcs, anticipation/follow-through, "
                "foot slide, loop seams, retarget fidelity; v7 "
                "slice 5 rigging-domain instruments measure "
                "constraint calibration/stack health, pose-vs-"
                "rest and pose commitment drift, IK reach, "
                "bone paths, breakdown synthesis, coverage and "
                "stretch; v8 slice 5 rigging round 2 measures "
                "constraint residual/influence/dependency, "
                "inverse-bind staleness, IK solver tip error, "
                "bone axis/hierarchy, pose symmetry, whole-rig "
                "motion census and pose ranges, control "
                "staleness, with bake/bind/symmetry/stretch "
                "repairs; "
                "repairs report before/after; v8 slice 8 "
                "animation round 2 measures bake deviation and "
                "solves adaptive bakes to a declared tolerance, "
                "audits/replaces clip references, names track "
                "overshoot segments, samples NLA blending per "
                "frame, measures driver sensitivity (dead "
                "named) and reverses clips with deviation "
                "measured; v7 slice 14 "
                "sequencer/grease-pencil instruments solve "
                "retiming transitions, transitions, mask attach, "
                "strip transform, render plan and group shift, "
                "and declare/measure/interpolate/simplify/repair "
                "stroke records; v8 slice 10 tracking/masking "
                "round 2 measures track velocity/gaps/drift/pairs, "
                "mask overlap IoU and signed point distance, and "
                "solves stabilization into a new record and mask "
                "simplification measured; v8 slice 11 "
                "sequencer/grease-pencil round 2 measures the "
                "per-frame layer stack, channel load, audio mix "
                "peak, stroke layer timing and pressure profile, "
                "and solves gap fill, render size from a strip, "
                "stroke cap and baked stroke transforms; v7 slice 15 final-domain instruments declare cavity masks and paint layers, extract/filter/solve sculpt and paint, audit BVH acceleration against brute force, audit/normalize DSL scripts, audit/repair capability manifests, and query attribute tables; v8 slice 12 remainder-domain instruments measure UV projection deviation and fit UV regions, sculpt base drift and symmetry (report+solve), paint palette/quantize/blend, attribute column stats/outliers/clamp, script dependencies, manifest diffs with permission escalation, declared asset tags, and audio frame caches, composed by a remainder census. setup_ops build "
                "the scene first; params are the op's arguments."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "op": {"type": "string",
                           "description": "Animation-depth op name"},
                    "params": {"type": "object", "default": {},
                               "description": "Op arguments"},
                    "setup_ops": {"type": "array", "default": [],
                                  "items": {"type": "object"},
                                  "description": "Ops that build the scene first"},
                },
                "required": ["op"],
            },
        )


        self.tools["kilnz_world"] = mt.Tool(
            name="kilnz_world",
            title="Environment & World Building Op",
            description=(
                "Run one v6 slice 2 environment/world op "
                "(terrain_generate, scatter_apply, "
                "scatter_conformance_report, "
                "biome_consistency_report, path_lay, "
                "path_grade_report, world_preset_apply, "
                "world_gate, world_repair_pass, and the rest "
                "of the 34-op family) in the kiln engine. "
                "Terrain is a real heightfield mesh; scatter "
                "instances are placed under declared slope/"
                "height/moisture/spacing rules and graded "
                "against them; biomes name species/palette/"
                "density violations; paths are A*-laid under "
                "a grade limit measured on the built ribbon. "
                "setup_ops build the scene first; params are "
                "the op's arguments."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "op": {"type": "string",
                           "description": "World-building op name"},
                    "params": {"type": "object", "default": {},
                               "description": "Op arguments"},
                    "setup_ops": {"type": "array", "default": [],
                                  "items": {"type": "object"},
                                  "description": "Ops that build the scene first"},
                },
                "required": ["op"],
            },
        )

        self.tools["kilnz_audio"] = mt.Tool(
            name="kilnz_audio",
            title="Audio-Reactive & Performance Op",
            description=(
                "Run one v6 slice 3 audio/performance op "
                "(audio_track_declare, audio_wav_analyze, "
                "lip_sync_bake, lip_sync_report, "
                "beat_alignment_report, expression_report, "
                "performance_gate, performance_repair_pass, "
                "and the rest of the 34-op family) in the "
                "kiln engine. Declared phoneme/beat/envelope/"
                "dialogue tracks are scene data; WAV analysis "
                "is measured from real samples; lip-sync "
                "offset, off-beat accents, expression "
                "asymmetry/readability are measured and "
                "repaired with before/after numbers. "
                "setup_ops build the scene first; params are "
                "the op's arguments."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "op": {"type": "string",
                           "description": "Audio/performance op name"},
                    "params": {"type": "object", "default": {},
                               "description": "Op arguments"},
                    "setup_ops": {"type": "array", "default": [],
                                  "items": {"type": "object"},
                                  "description": "Ops that build the scene first"},
                },
                "required": ["op"],
            },
        )


        self.tools["kilnz_destruction"] = mt.Tool(
            name="kilnz_destruction",
            title="Destruction & Dynamics Op",
            description=(
                "Run one destruction/dynamics op "
                "(destruction_body_declare, fracture_generate, "
                "shard_report, damage_apply, debris_spawn, "
                "debris_settle, debris_contact_report, "
                "debris_contact_resolve, collapse_sequence_set, "
                "collapse_step, destruction_gate, "
                "destruction_repair_pass, sim_cache_bake, "
                "sim_cache_integrity_report, "
                "sim_cache_staleness_report, "
                "sim_cache_replay_verify, mass_property_report, "
                "physics_domain_audit, sim_cache_coverage_report, "
                "sim_cache_storage_estimate, sim_cache_determinism_report, "
                "sim_cache_temporal_report, fluid_stage_audit, "
                "dynamic_paint_audit, physics_round2_audit, "
                "rigidbody_keyframe_bake_solve, and the rest of the "
                "61-op family) in the kiln engine. Declared "
                "material bodies; fracture_generate cuts real "
                "power-diagram shard meshes from the target "
                "(v7 slice 2), debris is the shard geometry and "
                "settles with OBB contact resolution so piles "
                "stack without interpenetration (v7 slice 4); "
                "volume conservation, support load paths, collapse "
                "sequence validity and integrity are measured "
                "and repaired with before/after numbers; v7 "
                "slice 6 physics/cache instruments bake "
                "hash-chained solver caches (debris/water/cloth) "
                "with measured staleness, integrity, replay "
                "verification, frame diffing, mass properties "
                "from the real mesh, momentum/energy and a "
                "memory budget; v8 slice 9 physics/cache round 2 "
                "measures bake coverage, storage projection, "
                "determinism on scene copies, temporal jumps/settling, "
                "fluid stage state, dynamic-paint layer health, and "
                "bakes rigid-body caches to keyframes measured. "
                "setup_ops build the scene first; params are "
                "the op's arguments."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "op": {"type": "string",
                           "description": "Destruction/dynamics op name"},
                    "params": {"type": "object", "default": {},
                               "description": "Op arguments"},
                    "setup_ops": {"type": "array", "default": [],
                                  "items": {"type": "object"},
                                  "description": "Ops that build the scene first"},
                },
                "required": ["op"],
            },
        )


        self.tools["kilnz_vegetation"] = mt.Tool(
            name="kilnz_vegetation",
            title="Vegetation & Organic Growth Op",
            description=(
                "Run one v6 slice 5 vegetation/organic-growth op "
                "(vegetation_declare, vegetation_grow, "
                "branch_angle_report, phyllotaxis_report, "
                "biome_fit_report, season_set, vegetation_prune, "
                "vegetation_gate, vegetation_repair_pass, "
                "vegetation_light_report, "
                "vegetation_growth_step, "
                "vegetation_grove_growth_step, and the rest "
                "of the 37-op family) in the "
                "kiln engine. Declared species plants grown by "
                "seeded branching rules; branch angles, "
                "phyllotaxis, canopy/root balance, seasonal leaf "
                "state, wilt and biome fit are measured and "
                "repaired with before/after numbers. "
                "v8 slice 2 feedback: measured visible-sky "
                "raycast + crowding per terminal drive "
                "elongation, phototropism bend and named "
                "suppression (declared species response). "
                "setup_ops build the scene first; params are "
                "the op's arguments."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "op": {"type": "string",
                           "description": "Vegetation op name"},
                    "params": {"type": "object", "default": {},
                               "description": "Op arguments"},
                    "setup_ops": {"type": "array", "default": [],
                                  "items": {"type": "object"},
                                  "description": "Ops that build the scene first"},
                },
                "required": ["op"],
            },
        )


        self.tools["kilnz_architecture"] = mt.Tool(
            name="kilnz_architecture",
            title="Architecture & Hard-Surface Op",
            description=(
                "Run one v6 slice 6 architecture/hard-surface op "
                "(building_declare, building_generate, "
                "building_intent_report, circulation_report, "
                "egress_report, facade_rhythm_report, "
                "modular_kit_apply, building_gate, "
                "building_repair_pass, and the rest of the "
                "34-op family) in the kiln engine. Declared "
                "buildings generated from intent; proportions, "
                "floor plan, circulation, egress, facade rhythm, "
                "interior/exterior consistency and modular-kit "
                "snap are measured and repaired with before/after "
                "numbers. setup_ops build the scene first; params "
                "are the op's arguments."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "op": {"type": "string",
                           "description": "Architecture op name"},
                    "params": {"type": "object", "default": {},
                               "description": "Op arguments"},
                    "setup_ops": {"type": "array", "default": [],
                                  "items": {"type": "object"},
                                  "description": "Ops that build the scene first"},
                },
                "required": ["op"],
            },
        )


        self.tools["kilnz_water"] = mt.Tool(
            name="kilnz_water",
            title="Water & Fluids Surface Op",
            description=(
                "Run one water/fluids-surface op "
                "(water_body_declare, water_surface_generate, "
                "water_sim_step, water_sim_report, "
                "waterline_report, wave_spectrum_report, "
                "foam_coverage_report, flow_field_report, "
                "splash_report, buoyancy_report, water_gate, "
                "water_repair_pass, and the rest of the 36-op "
                "family) in the kiln engine. Declared water "
                "bodies with a shallow-water heightfield "
                "simulation (v7 slice 3: CFL dt, reflecting "
                "banks, measured foam steepness, volume drift "
                "reported; heightfield only, no overturning) "
                "judged by waterline, wave steepness, foam "
                "coverage, flow divergence, splash ballistics, "
                "buoyancy and tide-vs-bank numbers. "
                "setup_ops build the scene first; params are "
                "the op's arguments."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "op": {"type": "string",
                           "description": "Water op name"},
                    "params": {"type": "object", "default": {},
                               "description": "Op arguments"},
                    "setup_ops": {"type": "array", "default": [],
                                  "items": {"type": "object"},
                                  "description": "Ops that build the scene first"},
                },
                "required": ["op"],
            },
        )


        self.tools["kilnz_crew"] = mt.Tool(
            name="kilnz_crew",
            title="Agent Collaboration Op",
            description=(
                "Run one v6 slice 8 agent-collaboration-round-2 op "
                "(crew_task_declare, crew_task_decompose, "
                "crew_task_claim, crew_review_submit, "
                "crew_handoff_offer, crew_consensus_vote, "
                "crew_dependency_report, crew_gate, "
                "crew_repair_pass, and the rest of the 34-op "
                "family) in the kiln engine. Task decomposition, "
                "work claiming with leases, review verdicts "
                "between agents (self-review refused), handoff "
                "packages, consensus measurement, ownership and "
                "scope-conflict reports. Declared state judged "
                "by stated rules. setup_ops build the scene "
                "first; params are the op's arguments."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "op": {"type": "string",
                           "description": "Crew op name"},
                    "params": {"type": "object", "default": {},
                               "description": "Op arguments"},
                    "setup_ops": {"type": "array", "default": [],
                                  "items": {"type": "object"},
                                  "description": "Ops that build the scene first"},
                },
                "required": ["op"],
            },
        )

        self.tools["kilnz_capstone"] = mt.Tool(
            name="kilnz_capstone",
            title="Quality Capstone Op",
            description=(
                "Run one v6 slice 9 quality-capstone op "
                "(golden_declare, golden_compare_report, "
                "golden_drift_report, quality_score_report, "
                "quality_run_record, quality_waiver_grant, "
                "release_readiness_report, capstone_gate, "
                "capstone_repair_pass, and the rest of the 34-op "
                "family) in the kiln engine. Golden-model "
                "regression: measured whole-model metrics pinned "
                "as a baseline, drift named metric by metric, "
                "waivers with reasons and expiry, budgets, "
                "recorded runs with trend, release-readiness "
                "verdicts with named blockers. setup_ops build "
                "the scene first; params are the op's arguments."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "op": {"type": "string",
                           "description": "Capstone op name"},
                    "params": {"type": "object", "default": {},
                               "description": "Op arguments"},
                    "setup_ops": {"type": "array", "default": [],
                                  "items": {"type": "object"},
                                  "description": "Ops that build the scene first"},
                },
                "required": ["op"],
            },
        )

        self.tools["kilnz_delivery"] = mt.Tool(
            name="kilnz_delivery",
            title="Delivery & Accessibility Op",
            description=(
                "Run one v6 slice 10 delivery/accessibility op "
                "(delivery_profile_declare, delivery_budget_report, "
                "delivery_manifest_pin, delivery_gate, "
                "alt_text_generate_all, color_vision_report, "
                "motion_safety_repair, scale_normalize, and the "
                "rest of the 44-op family) in the kiln engine. "
                "The last mile: platform budgets over a stated "
                "byte model, manifest checksum currency, "
                "license/attribution obligations, filesystem-safe "
                "names, real-world scale plausibility, and "
                "accessibility (alt-text coverage, colour-vision "
                "confusability, WCAG contrast, motion flash "
                "proxy) with repairs carrying before/after "
                "numbers. setup_ops build the scene first; "
                "params are the op's arguments."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "op": {"type": "string",
                           "description": "Delivery op name"},
                    "params": {"type": "object", "default": {},
                               "description": "Op arguments"},
                    "setup_ops": {"type": "array", "default": [],
                                  "items": {"type": "object"},
                                  "description": "Ops that build the scene first"},
                },
                "required": ["op"],
            },
        )

    # ------------------------------------------------------------- handlers
    async def _kilnz_status(self, args: Dict[str, Any]) -> str:
        try:
            _ecosystem()
        except Exception as exc:  # noqa: BLE001
            return json.dumps({"ok": False, "available": False,
                               "error": f"{type(exc).__name__}: {exc}"}, indent=2)
        return json.dumps({
            "ok": True, "available": True,
            "subsystems": list(KILNZ_SUBSYSTEMS),
            "gate": "BuildGate(prepare -> judge)",
        }, indent=2)

    async def _kilnz_ground(self, args: Dict[str, Any]) -> str:
        eco = _ecosystem()
        return json.dumps(
            eco.grounded_context(topic=args.get("topic"),
                                 k=int(args.get("k", 5))), indent=2)

    async def _kilnz_gate(self, args: Dict[str, Any]) -> str:
        eco = _ecosystem()
        out = eco.run_gate(
            brief=args.get("brief", ""),
            result=args.get("result", ""),
            topic=args.get("topic"),
            record=bool(args.get("record", False)),
        )
        return json.dumps(out, indent=2)

    async def _kilnz_budget(self, args: Dict[str, Any]) -> str:
        project = os.path.join(_REPO_ROOT, "mem20kilnz")
        if project not in sys.path:
            sys.path.insert(0, project)
        from mem20kilnz import budgets  # type: ignore[import-not-found]

        verdict = budgets.check_triangles(
            args.get("family", ""), int(args.get("triangles", 0)),
            lod=int(args.get("lod", 0)), tier=args.get("tier", "standard"))
        return json.dumps(verdict.as_dict(), indent=2)

    #: v5 slice 5 UV-flow / texture-space ops reachable via MCP.
    UVFLOW_OPS = (
        "uv_flow_report", "uv_flow_seams", "uv_density_report",
        "uv_direction_report", "uv_seam_visibility",
        "pattern_flow_check", "texture_probe",
        "texture_surface_report", "uv_atlas_report",
        "uv_worst_triangles", "uv_mirror_check", "uv_island_report",
        "uv_texel_footprint", "uv_seam_gate", "uv_unify_field",
        "uv_stitch_field", "uv_continuity_solve", "uv_phase_align",
        "uv_direction_align", "uv_wrap_axis", "uv_sphere_field",
        "uv_density_equalize", "uv_density_set", "uv_relax_field",
        "uv_seam_hide", "uv_atlas_pack", "pattern_texture_create",
        "uv_repair_pass",
    )

    async def _kilnz_uvflow(self, args: Dict[str, Any]) -> str:
        op_name = args.get("op", "")
        if op_name not in self.UVFLOW_OPS:
            return json.dumps({
                "ok": False,
                "error": f"unknown UV-flow op {op_name!r}",
                "known": list(self.UVFLOW_OPS),
            }, indent=2)
        project = os.path.join(_REPO_ROOT, "mem20kilnz")
        if project not in sys.path:
            sys.path.insert(0, project)
        from mem20kilnz import engine as _engine  # type: ignore[import-not-found]
        from mem20kilnz.errors import OpFailed  # type: ignore[import-not-found]
        from mem20kilnz.rpc import Kiln  # type: ignore[import-not-found]

        kiln = Kiln(str(_engine.binary_path()))
        try:
            for setup in args.get("setup_ops") or []:
                kiln.op(setup)
            params = dict(args.get("params") or {})
            params["op"] = op_name
            result = kiln.op(params)
        except OpFailed as exc:
            return json.dumps({"ok": False, "op": op_name,
                               "error": str(exc)}, indent=2)
        finally:
            kiln.close()
        return json.dumps({"ok": True, "op": op_name,
                           "result": result}, indent=2)

    #: v5 slice 6 material-transmission ops reachable via MCP.
    TRANSMISSION_OPS = (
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
        "optics_trace_report", "optics_deviation_report",
        "optics_focus_report",
    )

    async def _kilnz_transmission(self, args: Dict[str, Any]) -> str:
        op_name = args.get("op", "")
        if op_name not in self.TRANSMISSION_OPS:
            return json.dumps({
                "ok": False,
                "error": f"unknown transmission op {op_name!r}",
                "known": list(self.TRANSMISSION_OPS),
            }, indent=2)
        project = os.path.join(_REPO_ROOT, "mem20kilnz")
        if project not in sys.path:
            sys.path.insert(0, project)
        from mem20kilnz import engine as _engine  # type: ignore[import-not-found]
        from mem20kilnz.errors import OpFailed  # type: ignore[import-not-found]
        from mem20kilnz.rpc import Kiln  # type: ignore[import-not-found]

        kiln = Kiln(str(_engine.binary_path()))
        try:
            for setup in args.get("setup_ops") or []:
                kiln.op(setup)
            params = dict(args.get("params") or {})
            params["op"] = op_name
            result = kiln.op(params)
        except OpFailed as exc:
            return json.dumps({"ok": False, "op": op_name,
                               "error": str(exc)}, indent=2)
        finally:
            kiln.close()
        return json.dumps({"ok": True, "op": op_name,
                           "result": result}, indent=2)

    #: v5 slice 7 surface-detail-field ops reachable via MCP.
    DETAIL_OPS = (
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
    )

    async def _kilnz_detail(self, args: Dict[str, Any]) -> str:
        op_name = args.get("op", "")
        if op_name not in self.DETAIL_OPS:
            return json.dumps({
                "ok": False,
                "error": f"unknown detail-field op {op_name!r}",
                "known": list(self.DETAIL_OPS),
            }, indent=2)
        project = os.path.join(_REPO_ROOT, "mem20kilnz")
        if project not in sys.path:
            sys.path.insert(0, project)
        from mem20kilnz import engine as _engine  # type: ignore[import-not-found]
        from mem20kilnz.errors import OpFailed  # type: ignore[import-not-found]
        from mem20kilnz.rpc import Kiln  # type: ignore[import-not-found]

        kiln = Kiln(str(_engine.binary_path()))
        try:
            for setup in args.get("setup_ops") or []:
                kiln.op(setup)
            params = dict(args.get("params") or {})
            params["op"] = op_name
            result = kiln.op(params)
        except OpFailed as exc:
            return json.dumps({"ok": False, "op": op_name,
                               "error": str(exc)}, indent=2)
        finally:
            kiln.close()
        return json.dumps({"ok": True, "op": op_name,
                           "result": result}, indent=2)

    #: v5 slice 8 intent & planning ops reachable via MCP.
    INTENT_OPS = (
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
    )

    async def _kilnz_intent(self, args: Dict[str, Any]) -> str:
        op_name = args.get("op", "")
        if op_name not in self.INTENT_OPS:
            return json.dumps({
                "ok": False,
                "error": f"unknown intent/planning op {op_name!r}",
                "known": list(self.INTENT_OPS),
            }, indent=2)
        project = os.path.join(_REPO_ROOT, "mem20kilnz")
        if project not in sys.path:
            sys.path.insert(0, project)
        from mem20kilnz import engine as _engine  # type: ignore[import-not-found]
        from mem20kilnz.errors import OpFailed  # type: ignore[import-not-found]
        from mem20kilnz.rpc import Kiln  # type: ignore[import-not-found]

        kiln = Kiln(str(_engine.binary_path()))
        try:
            for setup in args.get("setup_ops") or []:
                kiln.op(setup)
            params = dict(args.get("params") or {})
            params["op"] = op_name
            result = kiln.op(params)
        except OpFailed as exc:
            return json.dumps({"ok": False, "op": op_name,
                               "error": str(exc)}, indent=2)
        finally:
            kiln.close()
        return json.dumps({"ok": True, "op": op_name,
                           "result": result}, indent=2)

    #: v5 slice 9 provenance depth + collaboration merge ops via MCP.
    LINEAGE_OPS = (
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
    )

    async def _kilnz_lineage(self, args: Dict[str, Any]) -> str:
        op_name = args.get("op", "")
        if op_name not in self.LINEAGE_OPS:
            return json.dumps({
                "ok": False,
                "error": f"unknown provenance/merge op {op_name!r}",
                "known": list(self.LINEAGE_OPS),
            }, indent=2)
        project = os.path.join(_REPO_ROOT, "mem20kilnz")
        if project not in sys.path:
            sys.path.insert(0, project)
        from mem20kilnz import engine as _engine  # type: ignore[import-not-found]
        from mem20kilnz.errors import OpFailed  # type: ignore[import-not-found]
        from mem20kilnz.rpc import Kiln  # type: ignore[import-not-found]

        kiln = Kiln(str(_engine.binary_path()))
        try:
            for setup in args.get("setup_ops") or []:
                kiln.op(setup)
            params = dict(args.get("params") or {})
            params["op"] = op_name
            result = kiln.op(params)
        except OpFailed as exc:
            return json.dumps({"ok": False, "op": op_name,
                               "error": str(exc)}, indent=2)
        finally:
            kiln.close()
        return json.dumps({"ok": True, "op": op_name,
                           "result": result}, indent=2)

    #: v5 slice 10 verification round 2 + deformation ops via MCP.
    DEFORM_OPS = (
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
        "mesh_corner_colour_audit",
        "mesh_split_normal_audit",
        "mesh_knife_projection_audit",
        "mesh_rip_seam_audit",
        "mesh_duplicate_vertex_audit",
        "mesh_circularize_deviation_report",
        "mesh_round2_audit",
        "mesh_split_normal_repair_solve",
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
        "loft_audit_report",
        "loft_repair_pass",
        "tube_sweep_solve",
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
        "graph_output_sensitivity_report",
        "graph_equivalence_report",
        "graph_determinism_report",
        "graph_scene_reference_audit",
        "graph_instance_census_report",
        "shader_equivalence_report",
        "shader_sensitivity_report",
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
        "material_palette_report",
        "material_slot_report",
        "texture_mipmap_report",
        "texture_contrast_report",
        "render_cost_report",
        "texture_blur_solve",
        "texture_levels_solve",
        "material_blend_synthesize",
    )

    async def _kilnz_deform(self, args: Dict[str, Any]) -> str:
        op_name = args.get("op", "")
        if op_name not in self.DEFORM_OPS:
            return json.dumps({
                "ok": False,
                "error": f"unknown verification/deformation op {op_name!r}",
                "known": list(self.DEFORM_OPS),
            }, indent=2)
        project = os.path.join(_REPO_ROOT, "mem20kilnz")
        if project not in sys.path:
            sys.path.insert(0, project)
        from mem20kilnz import engine as _engine  # type: ignore[import-not-found]
        from mem20kilnz.errors import OpFailed  # type: ignore[import-not-found]
        from mem20kilnz.rpc import Kiln  # type: ignore[import-not-found]

        kiln = Kiln(str(_engine.binary_path()))
        try:
            for setup in args.get("setup_ops") or []:
                kiln.op(setup)
            params = dict(args.get("params") or {})
            params["op"] = op_name
            result = kiln.op(params)
        except OpFailed as exc:
            return json.dumps({"ok": False, "op": op_name,
                               "error": str(exc)}, indent=2)
        finally:
            kiln.close()
        return json.dumps({"ok": True, "op": op_name,
                           "result": result}, indent=2)

    #: v5 slice 11 manufacture / CAM ops via MCP.
    CAM_OPS = (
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
    )

    async def _kilnz_cam(self, args: Dict[str, Any]) -> str:
        op_name = args.get("op", "")
        if op_name not in self.CAM_OPS:
            return json.dumps({
                "ok": False,
                "error": f"unknown manufacture/CAM op {op_name!r}",
                "known": list(self.CAM_OPS),
            }, indent=2)
        project = os.path.join(_REPO_ROOT, "mem20kilnz")
        if project not in sys.path:
            sys.path.insert(0, project)
        from mem20kilnz import engine as _engine  # type: ignore[import-not-found]
        from mem20kilnz.errors import OpFailed  # type: ignore[import-not-found]
        from mem20kilnz.rpc import Kiln  # type: ignore[import-not-found]

        kiln = Kiln(str(_engine.binary_path()))
        try:
            for setup in args.get("setup_ops") or []:
                kiln.op(setup)
            params = dict(args.get("params") or {})
            params["op"] = op_name
            result = kiln.op(params)
        except OpFailed as exc:
            return json.dumps({"ok": False, "op": op_name,
                               "error": str(exc)}, indent=2)
        finally:
            kiln.close()
        return json.dumps({"ok": True, "op": op_name,
                           "result": result}, indent=2)

    #: v5 slice 12 interop verification + scene/lighting ops via MCP.
    STAGE_OPS = (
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
    )

    async def _kilnz_stage(self, args: Dict[str, Any]) -> str:
        op_name = args.get("op", "")
        if op_name not in self.STAGE_OPS:
            return json.dumps({
                "ok": False,
                "error": f"unknown interop/scene/lighting op {op_name!r}",
                "known": list(self.STAGE_OPS),
            }, indent=2)
        project = os.path.join(_REPO_ROOT, "mem20kilnz")
        if project not in sys.path:
            sys.path.insert(0, project)
        from mem20kilnz import engine as _engine  # type: ignore[import-not-found]
        from mem20kilnz.errors import OpFailed  # type: ignore[import-not-found]
        from mem20kilnz.rpc import Kiln  # type: ignore[import-not-found]

        kiln = Kiln(str(_engine.binary_path()))
        try:
            for setup in args.get("setup_ops") or []:
                kiln.op(setup)
            params = dict(args.get("params") or {})
            params["op"] = op_name
            result = kiln.op(params)
        except OpFailed as exc:
            return json.dumps({"ok": False, "op": op_name,
                               "error": str(exc)}, indent=2)
        finally:
            kiln.close()
        return json.dumps({"ok": True, "op": op_name,
                           "result": result}, indent=2)

    #: v5 slice 13 neural-depth ops via MCP.
    NEURAL_OPS = (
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
    )

    async def _kilnz_neural(self, args: Dict[str, Any]) -> str:
        op_name = args.get("op", "")
        if op_name not in self.NEURAL_OPS:
            return json.dumps({
                "ok": False,
                "error": f"unknown neural-depth op {op_name!r}",
                "known": list(self.NEURAL_OPS),
            }, indent=2)
        project = os.path.join(_REPO_ROOT, "mem20kilnz")
        if project not in sys.path:
            sys.path.insert(0, project)
        from mem20kilnz import engine as _engine  # type: ignore[import-not-found]
        from mem20kilnz.errors import OpFailed  # type: ignore[import-not-found]
        from mem20kilnz.rpc import Kiln  # type: ignore[import-not-found]

        kiln = Kiln(str(_engine.binary_path()))
        try:
            for setup in args.get("setup_ops") or []:
                kiln.op(setup)
            params = dict(args.get("params") or {})
            params["op"] = op_name
            result = kiln.op(params)
        except OpFailed as exc:
            return json.dumps({"ok": False, "op": op_name,
                               "error": str(exc)}, indent=2)
        finally:
            kiln.close()
        return json.dumps({"ok": True, "op": op_name,
                           "result": result}, indent=2)

    #: v5 slice 14 grooming ops via MCP.
    GROOM_OPS = (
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
        "strand_census_report",
        "strand_material_audit",
        "hair_card_readiness_report",
        "strand_density_report",
        "strand_material_share_solve",
        "hair_card_material_solve",
        "strand_detach_solve",
        "hair_card_generate_solve",
        "hair_card_uv_report",
        "hair_card_render_verify",
        "strand_batch_solve",
        "strand_cost_report",
        "strand_lod_solve",
    )

    async def _kilnz_groom(self, args: Dict[str, Any]) -> str:
        op_name = args.get("op", "")
        if op_name not in self.GROOM_OPS:
            return json.dumps({
                "ok": False,
                "error": f"unknown grooming op {op_name!r}",
                "known": list(self.GROOM_OPS),
            }, indent=2)
        project = os.path.join(_REPO_ROOT, "mem20kilnz")
        if project not in sys.path:
            sys.path.insert(0, project)
        from mem20kilnz import engine as _engine  # type: ignore[import-not-found]
        from mem20kilnz.errors import OpFailed  # type: ignore[import-not-found]
        from mem20kilnz.rpc import Kiln  # type: ignore[import-not-found]

        kiln = Kiln(str(_engine.binary_path()))
        try:
            for setup in args.get("setup_ops") or []:
                kiln.op(setup)
            params = dict(args.get("params") or {})
            params["op"] = op_name
            result = kiln.op(params)
        except OpFailed as exc:
            return json.dumps({"ok": False, "op": op_name,
                               "error": str(exc)}, indent=2)
        finally:
            kiln.close()
        return json.dumps({"ok": True, "op": op_name,
                           "result": result}, indent=2)

    #: v5 slice 15 cloth & soft-body ops via MCP.
    CLOTH_OPS = (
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
        "cloth_self_collision_report",
        "cloth_self_collision_resolve",
    )

    async def _kilnz_cloth(self, args: Dict[str, Any]) -> str:
        op_name = args.get("op", "")
        if op_name not in self.CLOTH_OPS:
            return json.dumps({
                "ok": False,
                "error": f"unknown cloth op {op_name!r}",
                "known": list(self.CLOTH_OPS),
            }, indent=2)
        project = os.path.join(_REPO_ROOT, "mem20kilnz")
        if project not in sys.path:
            sys.path.insert(0, project)
        from mem20kilnz import engine as _engine  # type: ignore[import-not-found]
        from mem20kilnz.errors import OpFailed  # type: ignore[import-not-found]
        from mem20kilnz.rpc import Kiln  # type: ignore[import-not-found]

        kiln = Kiln(str(_engine.binary_path()))
        try:
            for setup in args.get("setup_ops") or []:
                kiln.op(setup)
            params = dict(args.get("params") or {})
            params["op"] = op_name
            result = kiln.op(params)
        except OpFailed as exc:
            return json.dumps({"ok": False, "op": op_name,
                               "error": str(exc)}, indent=2)
        finally:
            kiln.close()
        return json.dumps({"ok": True, "op": op_name,
                           "result": result}, indent=2)

    #: v6 slice 1 animation-depth ops via MCP.
    MOTION_OPS = (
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
        "clip_bake_deviation_report",
        "clip_adaptive_bake_solve",
        "clip_reference_audit",
        "clip_reference_replace_solve",
        "track_overshoot_report",
        "nla_blend_sample_report",
        "driver_sensitivity_report",
        "clip_time_reverse_solve",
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
        "track_velocity_report",
        "track_gap_report",
        "track_drift_report",
        "track_pair_report",
        "mask_overlap_report",
        "mask_point_report",
        "stabilization_solve",
        "mask_simplify_solve",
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
        "seq_frame_stack_report",
        "seq_channel_load_report",
        "seq_audio_mix_report",
        "stroke_layer_timing_report",
        "stroke_pressure_profile_report",
        "seq_gap_fill_solve",
        "seq_rendersize_solve",
        "stroke_cap_solve",
        "stroke_bake_transform_solve",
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
        "uv_projection_deviation_report",
        "sculpt_base_drift_report",
        "sculpt_symmetry_report",
        "paint_palette_report",
        "attribute_column_stats_report",
        "attribute_outlier_report",
        "script_dependency_report",
        "capability_manifest_diff_report",
        "asset_tag_audit",
        "audio_frame_cache_report",
        "remainder_domain_audit",
        "uv_region_fit_solve",
        "sculpt_symmetry_solve",
        "paint_quantize_solve",
        "paint_layer_blend_solve",
        "attribute_clamp_solve",
    )

    async def _kilnz_motion(self, args: Dict[str, Any]) -> str:
        op_name = args.get("op", "")
        if op_name not in self.MOTION_OPS:
            return json.dumps({
                "ok": False,
                "error": f"unknown motion op {op_name!r}",
                "known": list(self.MOTION_OPS),
            }, indent=2)
        project = os.path.join(_REPO_ROOT, "mem20kilnz")
        if project not in sys.path:
            sys.path.insert(0, project)
        from mem20kilnz import engine as _engine  # type: ignore[import-not-found]
        from mem20kilnz.errors import OpFailed  # type: ignore[import-not-found]
        from mem20kilnz.rpc import Kiln  # type: ignore[import-not-found]

        kiln = Kiln(str(_engine.binary_path()))
        try:
            for setup in args.get("setup_ops") or []:
                kiln.op(setup)
            params = dict(args.get("params") or {})
            params["op"] = op_name
            result = kiln.op(params)
        except OpFailed as exc:
            return json.dumps({"ok": False, "op": op_name,
                               "error": str(exc)}, indent=2)
        finally:
            kiln.close()
        return json.dumps({"ok": True, "op": op_name,
                           "result": result}, indent=2)

    #: v6 slice 2 environment/world ops via MCP.
    WORLD_OPS = (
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
    )

    async def _kilnz_world(self, args: Dict[str, Any]) -> str:
        op_name = args.get("op", "")
        if op_name not in self.WORLD_OPS:
            return json.dumps({
                "ok": False,
                "error": f"unknown world op {op_name!r}",
                "known": list(self.WORLD_OPS),
            }, indent=2)
        project = os.path.join(_REPO_ROOT, "mem20kilnz")
        if project not in sys.path:
            sys.path.insert(0, project)
        from mem20kilnz import engine as _engine  # type: ignore[import-not-found]
        from mem20kilnz.errors import OpFailed  # type: ignore[import-not-found]
        from mem20kilnz.rpc import Kiln  # type: ignore[import-not-found]

        kiln = Kiln(str(_engine.binary_path()))
        try:
            for setup in args.get("setup_ops") or []:
                kiln.op(setup)
            params = dict(args.get("params") or {})
            params["op"] = op_name
            result = kiln.op(params)
        except OpFailed as exc:
            return json.dumps({"ok": False, "op": op_name,
                               "error": str(exc)}, indent=2)
        finally:
            kiln.close()
        return json.dumps({"ok": True, "op": op_name,
                           "result": result}, indent=2)

    #: v6 slice 3 audio-reactive/performance ops via MCP.
    AUDIO_OPS = (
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
    )

    async def _kilnz_audio(self, args: Dict[str, Any]) -> str:
        op_name = args.get("op", "")
        if op_name not in self.AUDIO_OPS:
            return json.dumps({
                "ok": False,
                "error": f"unknown audio op {op_name!r}",
                "known": list(self.AUDIO_OPS),
            }, indent=2)
        project = os.path.join(_REPO_ROOT, "mem20kilnz")
        if project not in sys.path:
            sys.path.insert(0, project)
        from mem20kilnz import engine as _engine  # type: ignore[import-not-found]
        from mem20kilnz.errors import OpFailed  # type: ignore[import-not-found]
        from mem20kilnz.rpc import Kiln  # type: ignore[import-not-found]

        kiln = Kiln(str(_engine.binary_path()))
        try:
            for setup in args.get("setup_ops") or []:
                kiln.op(setup)
            params = dict(args.get("params") or {})
            params["op"] = op_name
            result = kiln.op(params)
        except OpFailed as exc:
            return json.dumps({"ok": False, "op": op_name,
                               "error": str(exc)}, indent=2)
        finally:
            kiln.close()
        return json.dumps({"ok": True, "op": op_name,
                           "result": result}, indent=2)

    #: v6 slice 4 destruction/dynamics ops via MCP.
    DESTRUCTION_OPS = (
        "destruction_body_list",
        "destruction_body_inspect",
        "fracture_pattern_report",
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
        "shard_report",
        "debris_contact_report",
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
        "debris_contact_resolve",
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
        "sim_cache_coverage_report",
        "sim_cache_storage_estimate",
        "sim_cache_determinism_report",
        "sim_cache_temporal_report",
        "fluid_stage_audit",
        "dynamic_paint_audit",
        "physics_round2_audit",
        "rigidbody_keyframe_bake_solve",
    )

    async def _kilnz_destruction(self, args: Dict[str, Any]) -> str:
        op_name = args.get("op", "")
        if op_name not in self.DESTRUCTION_OPS:
            return json.dumps({
                "ok": False,
                "error": f"unknown destruction op {op_name!r}",
                "known": list(self.DESTRUCTION_OPS),
            }, indent=2)
        project = os.path.join(_REPO_ROOT, "mem20kilnz")
        if project not in sys.path:
            sys.path.insert(0, project)
        from mem20kilnz import engine as _engine  # type: ignore[import-not-found]
        from mem20kilnz.errors import OpFailed  # type: ignore[import-not-found]
        from mem20kilnz.rpc import Kiln  # type: ignore[import-not-found]

        kiln = Kiln(str(_engine.binary_path()))
        try:
            for setup in args.get("setup_ops") or []:
                kiln.op(setup)
            params = dict(args.get("params") or {})
            params["op"] = op_name
            result = kiln.op(params)
        except OpFailed as exc:
            return json.dumps({"ok": False, "op": op_name,
                               "error": str(exc)}, indent=2)
        finally:
            kiln.close()
        return json.dumps({"ok": True, "op": op_name,
                           "result": result}, indent=2)

    #: v6 slice 5 vegetation/organic-growth ops via MCP.
    VEGETATION_OPS = (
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
        "vegetation_light_report",
        "vegetation_growth_step",
        "vegetation_grove_growth_step",
    )

    async def _kilnz_vegetation(self, args: Dict[str, Any]) -> str:
        op_name = args.get("op", "")
        if op_name not in self.VEGETATION_OPS:
            return json.dumps({
                "ok": False,
                "error": f"unknown vegetation op {op_name!r}",
                "known": list(self.VEGETATION_OPS),
            }, indent=2)
        project = os.path.join(_REPO_ROOT, "mem20kilnz")
        if project not in sys.path:
            sys.path.insert(0, project)
        from mem20kilnz import engine as _engine  # type: ignore[import-not-found]
        from mem20kilnz.errors import OpFailed  # type: ignore[import-not-found]
        from mem20kilnz.rpc import Kiln  # type: ignore[import-not-found]

        kiln = Kiln(str(_engine.binary_path()))
        try:
            for setup in args.get("setup_ops") or []:
                kiln.op(setup)
            params = dict(args.get("params") or {})
            params["op"] = op_name
            result = kiln.op(params)
        except OpFailed as exc:
            return json.dumps({"ok": False, "op": op_name,
                               "error": str(exc)}, indent=2)
        finally:
            kiln.close()
        return json.dumps({"ok": True, "op": op_name,
                           "result": result}, indent=2)

    #: v6 slice 6 architecture/hard-surface ops via MCP.
    ARCHITECTURE_OPS = (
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
    )

    async def _kilnz_architecture(self, args: Dict[str, Any]) -> str:
        op_name = args.get("op", "")
        if op_name not in self.ARCHITECTURE_OPS:
            return json.dumps({
                "ok": False,
                "error": f"unknown architecture op {op_name!r}",
                "known": list(self.ARCHITECTURE_OPS),
            }, indent=2)
        project = os.path.join(_REPO_ROOT, "mem20kilnz")
        if project not in sys.path:
            sys.path.insert(0, project)
        from mem20kilnz import engine as _engine  # type: ignore[import-not-found]
        from mem20kilnz.errors import OpFailed  # type: ignore[import-not-found]
        from mem20kilnz.rpc import Kiln  # type: ignore[import-not-found]

        kiln = Kiln(str(_engine.binary_path()))
        try:
            for setup in args.get("setup_ops") or []:
                kiln.op(setup)
            params = dict(args.get("params") or {})
            params["op"] = op_name
            result = kiln.op(params)
        except OpFailed as exc:
            return json.dumps({"ok": False, "op": op_name,
                               "error": str(exc)}, indent=2)
        finally:
            kiln.close()
        return json.dumps({"ok": True, "op": op_name,
                           "result": result}, indent=2)

    #: v6 slice 7 water/fluids-surface ops via MCP.
    WATER_OPS = (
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
        "water_repair_pass",
    )

    async def _kilnz_water(self, args: Dict[str, Any]) -> str:
        op_name = args.get("op", "")
        if op_name not in self.WATER_OPS:
            return json.dumps({
                "ok": False,
                "error": f"unknown water op {op_name!r}",
                "known": list(self.WATER_OPS),
            }, indent=2)
        project = os.path.join(_REPO_ROOT, "mem20kilnz")
        if project not in sys.path:
            sys.path.insert(0, project)
        from mem20kilnz import engine as _engine  # type: ignore[import-not-found]
        from mem20kilnz.errors import OpFailed  # type: ignore[import-not-found]
        from mem20kilnz.rpc import Kiln  # type: ignore[import-not-found]

        kiln = Kiln(str(_engine.binary_path()))
        try:
            for setup in args.get("setup_ops") or []:
                kiln.op(setup)
            params = dict(args.get("params") or {})
            params["op"] = op_name
            result = kiln.op(params)
        except OpFailed as exc:
            return json.dumps({"ok": False, "op": op_name,
                               "error": str(exc)}, indent=2)
        finally:
            kiln.close()
        return json.dumps({"ok": True, "op": op_name,
                           "result": result}, indent=2)

    #: v6 slice 8 agent-collaboration ops via MCP.
    CREW_OPS = (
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
    )

    async def _kilnz_crew(self, args: Dict[str, Any]) -> str:
        op_name = args.get("op", "")
        if op_name not in self.CREW_OPS:
            return json.dumps({
                "ok": False,
                "error": f"unknown crew op {op_name!r}",
                "known": list(self.CREW_OPS),
            }, indent=2)
        project = os.path.join(_REPO_ROOT, "mem20kilnz")
        if project not in sys.path:
            sys.path.insert(0, project)
        from mem20kilnz import engine as _engine  # type: ignore[import-not-found]
        from mem20kilnz.errors import OpFailed  # type: ignore[import-not-found]
        from mem20kilnz.rpc import Kiln  # type: ignore[import-not-found]

        kiln = Kiln(str(_engine.binary_path()))
        try:
            for setup in args.get("setup_ops") or []:
                kiln.op(setup)
            params = dict(args.get("params") or {})
            params["op"] = op_name
            result = kiln.op(params)
        except OpFailed as exc:
            return json.dumps({"ok": False, "op": op_name,
                               "error": str(exc)}, indent=2)
        finally:
            kiln.close()
        return json.dumps({"ok": True, "op": op_name,
                           "result": result}, indent=2)

    #: v6 slice 9 quality-capstone ops via MCP.
    CAPSTONE_OPS = (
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
    )

    async def _kilnz_capstone(self, args: Dict[str, Any]) -> str:
        op_name = args.get("op", "")
        if op_name not in self.CAPSTONE_OPS:
            return json.dumps({
                "ok": False,
                "error": f"unknown capstone op {op_name!r}",
                "known": list(self.CAPSTONE_OPS),
            }, indent=2)
        project = os.path.join(_REPO_ROOT, "mem20kilnz")
        if project not in sys.path:
            sys.path.insert(0, project)
        from mem20kilnz import engine as _engine  # type: ignore[import-not-found]
        from mem20kilnz.errors import OpFailed  # type: ignore[import-not-found]
        from mem20kilnz.rpc import Kiln  # type: ignore[import-not-found]

        kiln = Kiln(str(_engine.binary_path()))
        try:
            for setup in args.get("setup_ops") or []:
                kiln.op(setup)
            params = dict(args.get("params") or {})
            params["op"] = op_name
            result = kiln.op(params)
        except OpFailed as exc:
            return json.dumps({"ok": False, "op": op_name,
                               "error": str(exc)}, indent=2)
        finally:
            kiln.close()
        return json.dumps({"ok": True, "op": op_name,
                           "result": result}, indent=2)

    #: v6 slice 10 delivery/accessibility ops via MCP.
    DELIVERY_OPS = (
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
    )

    async def _kilnz_delivery(self, args: Dict[str, Any]) -> str:
        op_name = args.get("op", "")
        if op_name not in self.DELIVERY_OPS:
            return json.dumps({
                "ok": False,
                "error": f"unknown delivery op {op_name!r}",
                "known": list(self.DELIVERY_OPS),
            }, indent=2)
        project = os.path.join(_REPO_ROOT, "mem20kilnz")
        if project not in sys.path:
            sys.path.insert(0, project)
        from mem20kilnz import engine as _engine  # type: ignore[import-not-found]
        from mem20kilnz.errors import OpFailed  # type: ignore[import-not-found]
        from mem20kilnz.rpc import Kiln  # type: ignore[import-not-found]

        kiln = Kiln(str(_engine.binary_path()))
        try:
            for setup in args.get("setup_ops") or []:
                kiln.op(setup)
            params = dict(args.get("params") or {})
            params["op"] = op_name
            result = kiln.op(params)
        except OpFailed as exc:
            return json.dumps({"ok": False, "op": op_name,
                               "error": str(exc)}, indent=2)
        finally:
            kiln.close()
        return json.dumps({"ok": True, "op": op_name,
                           "result": result}, indent=2)
