#pragma once

// Family G — Novel geometry intelligence (P13 slice 7, v3.0).
//
// Analysis and self-repair that mesh editors do not do. Every op
// measures the live scene and reports the measurement; the repairing
// ops (canonicalize, silhouette_decimate, lod_autorepair,
// symmetry_repair, pack_feedback, retopo_agent, and budget_allocate
// with `apply`) change the scene and push undo like any other
// mutating op. The rest are read-only.
//
// What this is NOT, stated the same way Families A–F state their
// limits:
//
// - There is no vision model, no learned geometry model, and no GPU
//   in the engine. `geo_rig_from_image` reads a PNG's silhouette
//   (foreground pixels against the corner background colour) and
//   proposes a rig from measured silhouette proportions — limb
//   positions are row-width minima, not a pose estimate. It never
//   claims to see a pose. A silhouette it cannot segment is refused
//   with the reason, never guessed.
// - `geo_engine_breakage` and the Unity parts of `geo_health_score`
//   are fixed, documented rule tables over measured scene values
//   (vertex counts, texture dimensions, UV presence, scale, material
//   counts). There is no Unity install and no target-engine SDK on
//   this host; the tables predict what Unity's documented importer
//   does, they do not run that importer. The tables are in geo.cpp
//   and in docs/RPC.md.
// - A "generation" is not involved here: the geo ops measure and
//   repair what is in the scene. Where a check needs a threshold
//   (spike factor, symmetry tolerance, silhouette IoU, health
//   weights) the threshold is a named default in the op's
//   parameters, reported in the result, and overridable by the
//   caller — never a hidden constant.
// - `geo_cost_per_pixel`, `geo_budget_allocate` and
//   `geo_detail_allocate` measure visibility with a real software
//   rasterizer (orthographic, 64x64, six axis views, z-buffered):
//   a triangle is visible when it covers at least one pixel. The
//   views are axis-aligned, not a camera path, and the resolution
//   is reported in the result so the numbers can be argued with.
// - `geo_silhouette_decimate` does not freeze silhouette edges in
//   the QEM solver (the solver takes no freeze set). It decimates,
//   measures the silhouette IoU of the result against the original
//   from the same six views, and backs off to a gentler ratio until
//   the IoU meets the caller's threshold or the ratio floor is
//   reached. The ratio it settled on and the IoU it measured are
//   both reported.
// - `geo_mesh_diff` compares two meshes by name. Distances are
//   nearest-vertex distances in world space; when the vertex
//   product exceeds 200,000 the distance sample is capped and the
//   cap is reported, never silently passed.
// - `geo_symmetry_repair` only moves vertices that have a mirror
//   counterpart within tolerance. Unmatched vertices are left
//   alone and counted, never invented: enforcing symmetry must not
//   hallucinate geometry.
// - `geo_pack_feedback` packs UV charts into a grid and re-measures
//   overlap with `uv_quality` each iteration. A chart whose own
//   measured overlap is over the threshold is split into single-face
//   units before packing: a per-chart affine move cannot fix overlap
//   inside a chart (a uv_box cube's faces all cover the same square
//   inside one chart), only between charts. A chart that already
//   packs cleanly stays whole, so a good unwrap is not shredded.
// - `geo_retopo_agent` re-runs `retopo` at adjusted targets and
//   keeps the best attempt by measured score: volume error, plus
//   twice the aspect excess over the limit, plus ten times the
//   volume error over the limit. The volume penalty matters: without
//   it the first attempt (8.4% error, aspect 3) beat the second
//   (4.5% error, aspect 14) although only the second met the limit.
//   Like `retopo` itself, the output has no UVs, skin weights, LOD
//   levels or modifier stack, and says so.
// - `geo_lod_autorepair` rebuilds a repaired LOD level's corner
//   attributes from computed normals: a filled face has no authored
//   UVs, so a repaired level that carried UVs reports
//   `uvs_rebuilt: false` and drops its corner attributes rather
//   than writing placeholder UVs. A level that had no UVs keeps
//   none and reports the same.

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

struct Scene;
struct Document;

/// Result of one geo op: ok/message plus structured data. ops.cpp
/// converts this into an OpResult; the geo module never touches the
/// dispatcher, so it cannot create an op-surface drift on its own.
struct GeoResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

// G01 — describe a mesh in words: what it is, what's odd about it.
GeoResult geo_explain_op(Scene& scene, const nlohmann::json& op);
// G02 — full defect census by class, with locations.
GeoResult geo_defect_survey_op(Scene& scene, const nlohmann::json& op);
// G03 — semantic diff between two meshes.
GeoResult geo_mesh_diff_op(Scene& scene, const nlohmann::json& op);
// G04 — align two meshes into a shared shape space (centre, uniform
// scale to unit longest edge, principal-axis alignment). Mutating.
GeoResult geo_canonicalize_op(Scene& scene, const nlohmann::json& op);
// G05 — report where curvature is concentrated.
GeoResult geo_curvature_budget_op(Scene& scene, const nlohmann::json& op);
// G06 — which feature of the model costs which triangles.
GeoResult geo_poly_attribution_op(Scene& scene, const nlohmann::json& op);
// G07 — cost-per-visible-pixel analysis.
GeoResult geo_cost_per_pixel_op(Scene& scene, const nlohmann::json& op);
// G08 — decimate to preserve outline, not uniform area. Mutating.
GeoResult geo_silhouette_decimate_op(Scene& scene, const nlohmann::json& op);
// G09 — detect and fix holes and flips in generated LODs. Mutating.
GeoResult geo_lod_autorepair_op(Scene& scene, const nlohmann::json& op);
// G10 — detect an asset's real symmetry plane.
GeoResult geo_symmetry_detect_op(Scene& scene, const nlohmann::json& op);
// G11 — enforce detected symmetry. Mutating.
GeoResult geo_symmetry_repair_op(Scene& scene, const nlohmann::json& op);
// G12 — spikes, pinches, self-intersection, flipped normals.
GeoResult geo_anomaly_op(Scene& scene, const nlohmann::json& op);
// G13 — one asset health number, with itemised reasons.
GeoResult geo_health_score_op(Scene& scene, const nlohmann::json& op);
// G14 — spend a triangle budget where it is visible. Reports a
// plan; applies it only with `"apply": true`. Mutating when applied.
GeoResult geo_budget_allocate_op(Scene& scene, const nlohmann::json& op);
// G15 — spend texels where they are seen.
GeoResult geo_detail_allocate_op(Scene& scene, const nlohmann::json& op);
// G16 — predict exactly what Unity will complain about.
GeoResult geo_engine_breakage_op(Scene& scene, const nlohmann::json& op);
// G17 — UV packing that iterates on measured overlap. Mutating.
GeoResult geo_pack_feedback_op(Scene& scene, const nlohmann::json& op);
// G18 — propose a rig and bone map from a single reference image.
GeoResult geo_rig_from_image_op(Scene& scene, const nlohmann::json& op);
// G19 — quad retopology driven by measured defect feedback. Mutating.
GeoResult geo_retopo_agent_op(Scene& scene, const nlohmann::json& op);
// G20 — emit an agent-readable complexity map.
GeoResult geo_complexity_map_op(Scene& scene, const nlohmann::json& op);

}  // namespace kiln
