#pragma once

// v5 slice 4 — model-quality refinement (Jesse, Dec 12, 2026:
// "something that helps you directly improve the final 3d model,
// meaningful additions or changes that will make you better at
// making better models, via kilnz").
//
// Designed from real sculpt pain (axolotl/mallard/zebra lessons:
// seams between pieces, contour flow breaks, proportion drift,
// asymmetry, lumpy surfaces). Each op measures before/after with a
// named formula, moves geometry by bounded deterministic steps, and
// refuses by name when its input cannot support the work. Nothing
// living has seams: multi-piece sculpts should read as one form.
//
//   refine_seam_report    part-boundary seam census + visibility
//                         (mean normal angle across nearest
//                         cross-part vertex pairs). Read-only.
//   refine_seam_blend     fair across part boundaries so pieces
//                         read as one form.
//   refine_contour_smooth tangent-plane smoothing: contour flow
//                         improves, silhouette/volume preserved.
//   refine_proportions    bounded scale correction toward
//                         observation ratios, error measured.
//   refine_symmetry       mirror-deviation measurement + bounded
//                         correction, protected parts excluded.
//   refine_fair           Taubin fairing, curvature variance and
//                         volume measured, volume preservable.
//   refine_silhouette     push/pull toward a reference silhouette,
//                         IoU measured before/after.
//   refine_pass           the orchestrated refinement loop: seam,
//                         contour, fair, symmetry, proportions in
//                         bounded iterations, composite metrics.
//
// Overlaps named honestly: smooth/sculpt brushes move vertices
// without measurement; beauty_form/beauty_critique measure without
// moving; lens_contour/lens_ghost show flow/silhouette without
// correcting. These ops close the loop: measure, move boundedly,
// re-measure, report the delta.

#include <nlohmann/json.hpp>
#include <string>

namespace kiln {

struct Scene;

struct RefineResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

RefineResult refine_seam_report_op(Scene& scene, const nlohmann::json& op);
RefineResult refine_seam_blend_op(Scene& scene, const nlohmann::json& op);
RefineResult refine_contour_smooth_op(Scene& scene, const nlohmann::json& op);
RefineResult refine_proportions_op(Scene& scene, const nlohmann::json& op);
RefineResult refine_symmetry_op(Scene& scene, const nlohmann::json& op);
RefineResult refine_fair_op(Scene& scene, const nlohmann::json& op);
RefineResult refine_silhouette_op(Scene& scene, const nlohmann::json& op);
RefineResult refine_pass_op(Scene& scene, const nlohmann::json& op);

}  // namespace kiln
