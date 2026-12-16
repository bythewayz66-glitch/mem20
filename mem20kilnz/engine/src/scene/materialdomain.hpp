#pragma once

// v7 slice 13 — materials, textures & rendering domain (ninth
// audit-domain slice).
//
// Jesse, Dec 15, 2026: slices 5-15 write native AI-only, real,
// meaningful tools in the domains found by the Blender gap audit
// (645 real gaps, 26 domains; materials/textures/rendering 26
// gaps, 8 in the top-200: 3 strong, 5 possible). Not Blender's
// tools — the domain, filled with Kilnz instruments: declared
// intent, measured result, audit/repair.
//
// Kilnz already authors materials (set_material/color), textures
// (texture_create/import/set_texture, pattern_texture_create),
// UVs (uv_flow family), shader graphs (shader_* + slice 10 graph
// audits), PBR judgement (pbr_check, verify_material_*,
// quality_material_repair) and renders (render_pathtrace/compose/
// denoise). What it lacked is judgement over the stored material
// and texture stores themselves: census with users/duplicates/
// unreferenced named, material-to-material diff, declared-UV
// texel sampling and histogram/tileability measurement on the
// real decoded PNG, an energy-plausibility report with the model
// stated, render readiness over the whole scene, and the
// repairs: measured material transfer/variant synthesis (no
// clipboard), budget resize by area-average resample, edge-blend
// tile repair with seam before/after, reference plane from a
// texture at its real aspect, composed domain audit/repair
// (clamp ranges, clear dangling slots, dedupe identical
// materials/textures with users remapped).
//
// Candidates inspected and struck (recorded in TODO.md evidence):
// image.clipboard_copy/paste, image.file_browse/open/save*,
// image.reload/replace (file dialog / clipboard / disk state
// Kilnz does not own), material.copy/paste + texture.new +
// material.new as bare CRUD verbs (territory ships measured:
// transfer, variant synthesis, census), image.project_edit /
// external_edit (external editor round-trip; no editor state to
// audit), image.tile_add/remove (UDIM tile CRUD, no tile state),
// cycles.use_shading_nodes (renderer toggle), image.read_
// viewlayers (no view layers). Survived as territory:
// image.sample -> texture_sample_report (declared UVs, not a
// mouse), image.project_apply -> texture_tile_repair +
// reference_plane_declare (image onto geometry, measured),
// image.resize -> texture_resize_solve (declared budget,
// area-average, refusal by name), image.convert_to_mesh_plane
// -> reference_plane_declare, image.new/unpack -> texture
// census (stored bytes judged, not file verbs).
//
// Model honesty: texel measurement decodes PNG only (the real
// decoder); JPEG textures are named undecodable-by-design, never
// guessed. Sampling is nearest + bilinear on decoded RGBA8 with
// declared wrap/clamp. Energy report is a stated approximation
// (linearized albedo luminance, dielectric F0 0.04 x specular
// factor, metallic F0 = albedo), not a BRDF integral. Resize is
// area-average downscale only; upscale is refused by name.
// Reference plane is a ground (XZ) plane with authored UVs at
// the texture's real aspect. No Scene layout change.
//
// Read-only: material_census_report, material_compare_report,
//   texture_census_report, texture_sample_report,
//   texture_histogram_report, texture_tileability_report,
//   material_energy_report, render_readiness_report,
//   material_domain_audit.
// Mutating: material_transfer, material_variant_synthesize,
//   texture_resize_solve, texture_tile_repair,
//   reference_plane_declare, material_domain_repair_pass.

#include <nlohmann/json.hpp>
#include <string>

namespace kiln {

struct Scene;

struct MaterialDomainResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

MaterialDomainResult material_census_report_op(const Scene& s, const nlohmann::json& op);
MaterialDomainResult material_compare_report_op(const Scene& s, const nlohmann::json& op);
MaterialDomainResult texture_census_report_op(const Scene& s, const nlohmann::json& op);
MaterialDomainResult texture_sample_report_op(const Scene& s, const nlohmann::json& op);
MaterialDomainResult texture_histogram_report_op(const Scene& s, const nlohmann::json& op);
MaterialDomainResult texture_tileability_report_op(const Scene& s, const nlohmann::json& op);
MaterialDomainResult material_energy_report_op(const Scene& s, const nlohmann::json& op);
MaterialDomainResult render_readiness_report_op(const Scene& s, const nlohmann::json& op);
MaterialDomainResult material_domain_audit_op(const Scene& s, const nlohmann::json& op);
MaterialDomainResult material_transfer_op(Scene& s, const nlohmann::json& op);
MaterialDomainResult material_variant_synthesize_op(Scene& s, const nlohmann::json& op);
MaterialDomainResult texture_resize_solve_op(Scene& s, const nlohmann::json& op);
MaterialDomainResult texture_tile_repair_op(Scene& s, const nlohmann::json& op);
MaterialDomainResult reference_plane_declare_op(Scene& s, const nlohmann::json& op);
MaterialDomainResult material_domain_repair_pass_op(Scene& s, const nlohmann::json& op);
// v8 slice 10 — materials/rendering round 2 (extends v7 slice 13).
// Palette/slot judgement over the material store, mip-chain and
// contrast measurement on decoded PNG texels, a stated-model
// render cost estimate with drivers named; texture blur/levels
// solves write new named textures with before/after statistics,
// material_blend_synthesize blends two materials at a declared t
// with the resulting parameters measured. Candidates struck
// again in TODO.md: material.copy/paste/new and texture.new as
// bare CRUD/clipboard verbs (transfer/variant/blend/census own
// the territory, measured), image.project_apply/edit (external
// editor round-trip; tile repair + reference plane own image-
// onto-geometry, measured).
MaterialDomainResult material_palette_report_op(const Scene& s, const nlohmann::json& op);
MaterialDomainResult material_slot_report_op(const Scene& s, const nlohmann::json& op);
MaterialDomainResult texture_mipmap_report_op(const Scene& s, const nlohmann::json& op);
MaterialDomainResult texture_contrast_report_op(const Scene& s, const nlohmann::json& op);
MaterialDomainResult render_cost_report_op(const Scene& s, const nlohmann::json& op);
MaterialDomainResult texture_blur_solve_op(Scene& s, const nlohmann::json& op);
MaterialDomainResult texture_levels_solve_op(Scene& s, const nlohmann::json& op);
MaterialDomainResult material_blend_synthesize_op(Scene& s, const nlohmann::json& op);

}  // namespace kiln
