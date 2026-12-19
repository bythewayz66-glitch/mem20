#!/usr/bin/env python3
"""Generate Kilnz machine-readable docs from live sources.

Jesse, Dec 12, 2026: docs are for agents only; instructions and the
feature list are machine-readable only. This generator derives:
  features.json  - every op from engine/docs/RPC.md tables, cross-checked
                   against the advertised op list in engine/src/core/rpc.hpp
  docs_index.json - structured section index of every Kilnz .md doc,
                   with source SHA-256 so drift is detectable
Run: python3 tools/gen_machine_docs.py [--check]
--check exits 1 if generated files differ from what is on disk (drift guard).
"""
import hashlib
import json
import re
import sys
from pathlib import Path

KILNZ = Path(__file__).resolve().parent.parent

# Families whose ops have no Blender equivalent by design (agent-native
# surface). Classification method stated in features.json; the measured
# Dec 12, 2026 reverse-gap count was 292/562 (per-op analysis, not in repo);
# +11 reflib +8 refine +31 protocol/verification own-design ops = 342/612;
# +28 v5 slice 5 UV-flow own-design ops = 370/640;
# +28 v5 slice 6 transmission own-design ops = 398/668;
# +28 v5 slice 7 surface-detail-field own-design ops = 426/696;
# +28 v5 slice 8 intent-and-planning own-design ops = 454/724;
# +28 v5 slice 9 provenance-depth/merge own-design ops = 482/752;
# +28 v5 slice 10 verification-round-2/deformation own-design ops = 510/780;
# +28 v5 slice 11 manufacture/CAM own-design ops = 538/808;
# +28 v5 slice 12 interop-verification/scene/lighting own-design ops = 566/836;
# +28 v5 slice 13 neural-depth own-design ops = 594/864;
# +28 v5 slice 14 grooming own-design ops = 622/892;
# +28 v5 slice 15 cloth/soft-body own-design ops = 650/920;
# +34 v6 slice 1 animation-depth own-design ops = 684/954;
# +34 v6 slice 2 environment/world-building own-design ops = 718/988;
# +34 v6 slice 3 audio-reactive/performance own-design ops = 752/1022;
# +34 v6 slice 4 destruction/dynamics own-design ops = 786/1056;
# +34 v6 slice 5 vegetation/organic-growth own-design ops = 820/1090;
# +34 v6 slice 6 architecture/hard-surface own-design ops = 854/1124;
# +34 v6 slice 7 water/fluids-surface own-design ops = 888/1158;
# +34 v6 slice 8 agent-collaboration-round-2 own-design ops = 922/1192;
# +34 v6 slice 9 quality-capstone own-design ops = 956/1226;
# +44 v6 slice 10 delivery/accessibility own-design ops = 1000/1270;
# +3 v7 slice 1 daylight-raycast own-design ops = 1003/1273
# (daylight_proxy_report renamed daylight_report, still AI-only);
# +1 v7 slice 2 fracture-shards own-design op = 1004/1274;
# +2 v7 slice 3 heightfield-water own-design ops = 1006/1276;
# +2 v7 slice 4 debris-contact own-design ops = 1008/1278;
# +17 v7 slice 5 rigging-domain own-design ops = 1025/1295;
# +16 v7 slice 6 physics/cache-domain own-design ops = 1041/1311;
# +18 v7 slice 7 mesh-editing-domain own-design ops = 1059/1329;
# v8 slices 1-4 real-solver own-design ops = 1196/1466;
# +16 v8 slice 5 rigging-round-2 own-design ops = 1212/1482.
# +15 v8 slice 6 objects-round-2 own-design ops = 1227/1497;
# +14 v8 slice 7 curves-round-2 own-design ops = 1241/1511;
# +15 v8 slice 8 animation+node-graphs-round-2 own-design ops = 1256/1526;
# +16 v8 slice 9 physics/caches+mesh-round-2 own-design ops = 1272/1542;
# +16 v8 slice 10 tracking/masking+materials/rendering-round-2 own-design ops = 1288/1558;
# v8 slices 11-12 + capstone = 1320/1590; +3 v9 slice 1 hair cards = 1323/1593;
# +3 v9 slice 2 strand density cost = 1326/1596.
AI_ONLY_FAMILY_HINTS = (
    "agent", "protocol", "provenance", "verification", "gate", "intent",
    "neural", "marketplace", "collab", "beauty", "lens", "view", "pixel",
    "memory", "factory", "budget", "receipt", "journal", "capability",
    "refine", "reference", "session", "txn", "idem", "presence", "verify",
    "uv_flow", "uv_density", "uv_direction", "uv_seam", "uv_unify",
    "uv_stitch", "uv_continuity", "uv_phase", "uv_wrap", "uv_sphere",
    "uv_relax", "uv_atlas", "uv_mirror", "uv_island", "uv_texel",
    "uv_worst", "uv_repair", "pattern_flow", "pattern_texture",
    "texture_probe", "texture_surface",
    "transmission", "translucency", "see_through", "attenuation",
    "thickness_measure", "thickness_bake", "fresnel", "refraction",
    "ior_sweep", "membrane", "light_through", "glass_make",
    "detail_field", "detail_density", "detail_flow", "detail_coverage",
    "detail_probe", "detail_wear", "detail_seam", "detail_kind",
    "detail_compare", "detail_audit", "detail_gate", "detail_scale",
    "detail_texture", "detail_preset", "detail_copy", "detail_blend",
    "detail_repair", "detail_target", "pattern_scale", "surface_relief",
    "plan_build", "plan_inspect", "plan_next", "plan_coverage",
    "proportion_target", "proportion_report", "proportion_correct",
    "style_fingerprint", "style_compare", "style_match", "style_capture",
    "snapshot_", "branch_", "merge_preview", "merge_scenes",
    "merge_resolve", "merge_abort", "merge_history", "audit_model",
    "audit_record", "part_history", "actor_report", "replay_verify",
    "history_diff", "scene_diff",
    "printability", "overhang_report", "wall_thickness_report",
    "void_report", "min_feature_report", "bed_fit_report",
    "print_orient", "support_plan", "support_generate", "support_remove",
    "slice_layer", "slice_preview", "bridge_report", "tolerance_fit",
    "tolerance_repair", "material_estimate", "print_time_estimate",
    "print_compare", "cam_audit", "print_lay_flat", "wall_thicken",
    "print_split", "print_scale_to_fit", "part_nest", "void_drain_hole",
    "cam_repair_pass",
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
    "groom_", "fur_shell_bake", "fur_fin_bake",
    "cloth_", "soft_body", "soft_squash", "soft_inflate",
    "collision_clearance", "collision_repair", "membrane_tension",
    "membrane_flutter",
    "motion_quality", "motion_arc", "motion_spacing", "motion_velocity",
    "motion_acceleration", "motion_anticipation", "motion_followthrough",
    "foot_slide_report", "foot_contact", "foot_slide_repair",
    "loop_quality", "loop_seam", "loop_repair", "retarget_fidelity",
    "timing_chart", "timing_retime", "motion_hold", "motion_symmetry",
    "motion_energy", "motion_compare", "motion_audit", "motion_gate",
    "motion_smooth", "motion_ease", "motion_key_reduce", "motion_bake",
    "motion_mirror", "motion_retarget", "motion_repair",
    "terrain_", "scatter_", "biome_", "path_grade", "path_lay",
    "path_connectivity", "landmark_", "world_",
    "audio_track", "audio_envelope", "audio_beat", "audio_wav",
    "lip_sync", "viseme_", "beat_alignment", "beat_accent",
    "beat_snap", "expression_", "performance_", "dialogue_overlap",
    "reaction_", "envelope_correlation", "envelope_drive",
    "destruction_", "fracture_", "damage_", "debris_", "shard_report",
    "structural_integrity", "collapse_", "impact_energy",
    "support_link", "support_load", "dynamics_stability",
    "reset_readiness",
    "vegetation_", "growth_model", "growth_rate", "phyllotaxis",
    "canopy_", "root_structure", "root_extend", "seasonal_state",
    "season_set", "plant_health", "moisture_set",
    "light_competition", "pruning_need", "branch_angle",
    "branch_structure", "branch_crossing",
    "building_", "floor_plan", "room_program", "circulation_",
    "egress_", "opening_", "daylight_report", "sky_visibility",
    "sun_path", "direct_sun", "ventilation_proxy",
    "structural_grid", "facade_rhythm", "interior_exterior",
    "modular_kit", "clearance_report", "room_add", "room_remove",
    "proportion_repair",
    "water_", "wave_spectrum", "wave_preset", "foam_", "flow_field",
    "current_report", "splash_", "buoyancy_", "shoreline_", "tide_",
    "ripple_",
    "crew_task", "crew_plan", "crew_dependency", "crew_claim",
    "crew_lease", "crew_workload", "crew_review", "crew_consensus",
    "crew_handoff", "crew_ownership", "crew_blocked",
    "crew_schedule", "crew_coverage", "crew_stale", "crew_quality",
    "crew_audit", "crew_gate", "crew_reassign", "crew_repair",
    "golden_", "quality_score", "quality_family", "quality_trend",
    "quality_regression", "quality_budget", "quality_coverage",
    "quality_waiver", "quality_outlier", "quality_consistency",
    "quality_evidence", "quality_run", "quality_name",
    "quality_orphan", "quality_material", "release_readiness",
    "release_candidate", "capstone_",
    "delivery_", "accessibility_", "alt_text_", "attribution_",
    "license_declare", "color_vision_", "material_contrast_",
    "motion_safety_", "naming_", "name_charset",
    "scale_plausibility", "scale_normalize", "unit_consistency",
    "constraint_offset", "constraint_stack", "constraint_transfer",
    "pose_delta", "pose_commit", "pose_snapshot", "pose_transfer",
    "ik_reach", "ik_chain", "bone_path", "bone_coverage",
    "bone_stretch", "breakdown_pose", "rig_domain",
    "constraint_residual", "constraint_dependency",
    "constraint_influence", "constraint_bake", "rest_bind",
    "ik_solve_verify", "bone_axis", "pose_symmetry",
    "bone_hierarchy", "bone_motion_census", "pose_range",
    "control_rig_audit", "rig_round2",
    "sim_cache", "sim_budget", "solver_state", "mass_property",
    "momentum_energy", "physics_domain",
    "mesh_attribute", "mesh_topology", "mesh_valence",
    "mesh_face_quality", "mesh_edge_length", "mesh_island",
    "mesh_symmetry", "mesh_dihedral", "mesh_normal_deviation",
    "mesh_quad", "mesh_sharp", "mesh_domain",
    "curve_curvature", "curve_continuity", "curve_self_intersection",
    "curve_parameterization", "curve_tube", "curve_resample",
    "curve_fair", "curve_endpoint", "curve_domain",
    "text_layout", "text_fit", "metaball_topology",
    "metaball_blend", "metaball_threshold", "cloud_mass",
    "transform_health", "hierarchy_report", "world_bounds",
    "object_overlap", "origin_offset", "instance_sharing",
    "transform_distance", "placement_audit", "subtree_mass",
    "naming_audit", "object_domain", "reparent_preserve",
    "transform_mirror", "object_ground", "object_align",
    "object_distribute", "mesh_unshare",
    "graph_topology", "graph_socket", "graph_parameter",
    "graph_group_dependency", "graph_cost", "graph_param_sweep",
    "shader_topology", "shader_socket", "shader_value_range",
    "graph_domain", "graph_dead_node", "graph_link_repair",
    "shader_dead_node", "shader_link_repair",
    "clip_census", "track_key_audit", "clip_timing",
    "clip_extrapolation", "driver_graph_audit", "nla_stack_audit",
    "clip_coverage", "anim_domain", "clip_key_clean",
    "clip_track_transfer", "clip_merge", "clip_envelope",
    "nla_strip_repair", "driver_repair",
    "clip_bake_deviation", "clip_adaptive_bake", "clip_reference",
    "track_overshoot", "nla_blend_sample", "driver_sensitivity",
    "clip_time_reverse", "graph_output_sensitivity",
    "graph_equivalence", "graph_determinism",
    "graph_scene_reference", "graph_instance_census",
    "shader_equivalence", "shader_sensitivity",
)


def advertised_ops():
    text = (KILNZ / "engine/src/core/rpc.hpp").read_text(encoding="utf-8")
    start = text.find("inline const std::vector<std::string>& op_names()")
    end = text.find("return kOps;", start)
    return re.findall(r'"([a-z_0-9]+)"', text[start:end])


def rpc_table_ops():
    """Parse family headings + op tables from engine/docs/RPC.md."""
    lines = (KILNZ / "engine/docs/RPC.md").read_text(encoding="utf-8").splitlines()
    family = None
    ops = {}
    in_ref = False
    for line in lines:
        if line.startswith("## Op reference"):
            in_ref = True
            continue
        if in_ref and line.startswith("## "):
            break
        if not in_ref:
            continue
        m = re.match(r"^\*\*(.+)\*\*\s*$", line)
        if m:
            family = m.group(1).strip()
            continue
        if line.startswith("| `"):
            cells = [c.strip() for c in line.strip().strip("|").split("|")]
            if len(cells) < 2:
                continue
            names = re.findall(r"`([a-z_0-9]+)`", cells[0])
            args = re.findall(r"`([a-z_0-9]+)`", cells[1])
            for name in names:
                ops[name] = {"family": family, "parameters": args}
    # Ops documented in prose outside the tables: nearest preceding
    # bold family heading in the full document.
    family = None
    for line in lines:
        m = re.match(r"^\*\*(.+)\*\*\s*$", line)
        if m:
            family = m.group(1).strip()
        for name in re.findall(r"`([a-z_0-9]+)`", line):
            if name not in ops:
                ops[name] = {"family": family, "parameters": [],
                             "prose_only": True}
    return ops


def build_features():
    advertised = advertised_ops()
    table = rpc_table_ops()
    features = []
    for name in advertised:
        info = table.get(name, {"family": None, "parameters": []})
        fam = (info["family"] or "").lower()
        ai_only = any(h in fam or h in name for h in AI_ONLY_FAMILY_HINTS)
        features.append({
            "op": name,
            "family": info["family"],
            "dsl_verb": name,
            "parameters": info["parameters"],
            "ai_only_family_classification": ai_only,
            "documented_in_rpc_table": name in table,
        })
    init = (KILNZ / "mem20kilnz" / "__init__.py").read_text(encoding="utf-8")
    version = re.search(r'__version__ = "([^"]+)"', init).group(1)
    return {
        "schema": "kilnz.features/1",
        "audience": "agents only",
        "generated_by": "tools/gen_machine_docs.py",
        "version": version,
        "op_count": len(features),
        "ai_only_measured_count": 1326,
        "ai_only_measured_basis": "Dec 12, 2026 reverse-gap analysis vs Blender 5.2 (2,498 ops) 292/562, plus own-design v5 slice 2 reflib (+11), slice 4 refine (+8), slice 3 protocol/verification (+31) = 342/612, plus v5 slice 5 UV flow (+28) = 370/640, plus v5 slice 6 transmission (+28) = 398/668, plus v5 slice 7 surface detail fields (+28) = 426/696, plus v5 slice 8 intent & planning (+28) = 454/724, plus v5 slice 9 provenance depth + collaboration merge (+28) = 482/752, plus v5 slice 10 verification round 2 + deformation quality (+28) = 510/780, plus v5 slice 11 manufacture/CAM (+28) = 538/808, plus v5 slice 12 interop verification + scene/lighting intelligence (+28) = 566/836, plus v5 slice 13 neural depth (+28) = 594/864, plus v5 slice 14 hair/fur/grooming intelligence (+28) = 622/892, plus v5 slice 15 cloth & soft-body quality (+28) = 650/920, plus v6 slice 1 animation depth (+34) = 684/954, plus v6 slice 2 environment & world building (+34) = 718/988, plus v6 slice 3 audio-reactive & performance (+34) = 752/1022, plus v6 slice 4 destruction & dynamics quality (+34) = 786/1056, plus v6 slice 5 vegetation & organic growth (+34) = 820/1090, plus v6 slice 6 architecture & hard-surface (+34) = 854/1124, plus v6 slice 7 water & fluids surface (+34) = 888/1158, plus v6 slice 8 agent collaboration round 2 (+34) = 922/1192, plus v6 slice 9 quality capstone (+34) = 956/1226, plus v6 slice 10 delivery & accessibility gap audit (+44) = 1000/1270, plus v7 slice 1 daylight raycast (+3, daylight_proxy_report renamed daylight_report) = 1003/1273, plus v7 slice 2 fracture shards (+1) = 1004/1274, plus v7 slice 3 heightfield water (+2) = 1006/1276, plus v7 slice 4 debris contact (+2) = 1008/1278, plus v7 slice 5 rigging domain (+17) = 1025/1295, plus v7 slice 6 physics & simulation caches domain (+16) = 1041/1311, plus v7 slice 7 mesh editing domain (+18) = 1059/1329, plus v7 slice 8 curves/text/metaballs domain (+16) = 1075/1345, plus v7 slice 9 objects & transforms domain (+18) = 1093/1363, plus v7 slice 10 node graphs domain (+15) = 1108/1378, plus v7 slice 11 animation depth domain (+15) = 1123/1393, plus v7 slice 12 motion tracking & masking domain (+15) = 1138/1408, plus v7 slice 13 materials/textures/rendering domain (+15) = 1153/1423, plus v7 slice 14 sequencer + grease pencil domains (+16) = 1169/1439, plus v7 slice 15 final domains sculpting/painting/text & scripting/extensions/spreadsheet (+16) = 1185/1455, plus v8 slice 1 cloth self-collision (+2) = 1187/1457, plus v8 slice 2 vegetation feedback (+3) = 1190/1460, plus v8 slice 3 transmission optics (+3) = 1193/1463, plus v8 slice 4 loft repair + tube-sweep (+3) = 1196/1466, plus v8 slice 5 rigging round 2 (+16) = 1212/1482, plus v8 slice 6 objects & transforms round 2 (+15) = 1227/1497, plus v8 slice 7 curves/text/metaballs round 2 (+14) = 1241/1511, plus v8 slice 8 animation + node graphs round 2 (+15) = 1256/1526, plus v8 slice 9 physics/caches + mesh round 2 (+16) = 1272/1542, plus v8 slice 10 tracking/masking + materials/rendering round 2 (+16) = 1288/1558, plus v8 slice 11 sequencer/grease-pencil round 2 + hair/grooming (+16) = 1304/1574, plus v8 slice 12 remainder domains (+16) = 1320/1590, plus v9 slice 1 hair cards (+3) = 1323/1593, plus v9 slice 2 strand density cost (+3) = 1326/1596; per-op table not in repo",
        "ai_only_north_star": 1000,
        "classification_note": "ai_only_family_classification is a family heuristic; measured count above is authoritative",
        "ops": features,
    }


def build_docs_index():
    docs = []
    for path in sorted(KILNZ.rglob("*.md")):
        if "third_party" in path.parts or ".pytest_cache" in path.parts \
                or "__pycache__" in path.parts:
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        headings = re.findall(r"^(#{1,3})\s+(.+)$", text, flags=re.M)
        docs.append({
            "path": str(path.relative_to(KILNZ)),
            "sha256": hashlib.sha256(text.encode()).hexdigest(),
            "lines": text.count("\n") + 1,
            "sections": [{"level": len(h), "title": t.strip()} for h, t in headings],
        })
    return {"schema": "kilnz.docs_index/1", "audience": "agents only",
            "generated_by": "tools/gen_machine_docs.py", "docs": docs}


def main():
    check = "--check" in sys.argv
    outputs = {"features.json": build_features(),
               "docs_index.json": build_docs_index()}
    drift = []
    for name, data in outputs.items():
        rendered = json.dumps(data, indent=1, sort_keys=False) + "\n"
        target = KILNZ / name
        if check:
            if not target.exists() or target.read_text(encoding="utf-8") != rendered:
                drift.append(name)
        else:
            target.write_text(rendered, encoding="utf-8")
            print("wrote", name)
    if check and drift:
        print("DRIFT:", ", ".join(drift), "- run tools/gen_machine_docs.py")
        return 1
    if check:
        print("machine docs in sync")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
