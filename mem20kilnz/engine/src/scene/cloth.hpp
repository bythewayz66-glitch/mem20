#pragma once

// v5 slice 15 — cloth & soft-body quality.
//
// Physics (v4.0 P12) simulates cloth/soft grids and bakes them.
// This slice is the quality layer an agent needs around that: a
// declared cloth/soft/membrane body bound to a real mesh with its
// rest shape snapshotted, stretch/shear/wrinkle measured against
// rest, a drape run on the actual mesh vertices (position-based
// dynamics over mesh edges, sphere-approx collider from the named
// collider part's world bbox, ground plane) that reports iterations
// and residual and REFUSES by name on non-convergence instead of
// faking a settle, soft-body volume preservation scored, collision
// clearance/interpenetration measured per vertex and repaired, and
// membrane tension/flutter scored for wings/ears/fins.
//
// Own design, agent-native: Blender has cloth sim settings for
// humans; it has no op that gates a garment on measured stretch,
// names the interpenetrating vertices, refuses an unconverged drape,
// or scores a wing membrane's flutter risk. Every op measures with
// a stated model, mutating ops report before/after, unsupported
// inputs refuse by name.
//
// Measurement model (stated, deterministic): stretch is per-edge
// |len-rest|/rest over unique mesh edges; shear is per-triangle
// corner-angle change vs rest (degrees); wrinkle wavelength is the
// mean spacing of sign changes of discrete mean curvature along
// mesh edges, amplitude the mean |curvature| x mean edge length.
// Volume is the divergence-theorem signed volume (closed meshes;
// open meshes report volume_valid=false, never a fake number).
// Clearance is signed distance to the collider sphere (bbox centre,
// mean half-extent radius) minus declared thickness; negative =
// interpenetration, depth reported. Membrane tension is mean edge
// strain x declared tension; flutter risk combines tension, area,
// aspect and wind speed in a stated formula.
//
// v8 slice 1 — cloth self-collision: nonadjacent (graph distance
// > 2) vertex-vertex and vertex-triangle proximity measured
// against separation = 2*thickness (declared thickness model),
// penetration named per worst pair, position-based Gauss-Seidel
// resolution with pins/edge/ground/collider constraints, and
// self-collision projection inside cloth_drape_run (default on).
// Proximity model, not continuous collision detection.
//
// Read-only: cloth_body_list, cloth_body_inspect,
//   cloth_quality_report, cloth_stretch_report, cloth_shear_report,
//   cloth_wrinkle_report, cloth_drape_report, soft_body_volume,
//   soft_body_report, collision_clearance, membrane_tension,
//   membrane_flutter_report, cloth_compare, cloth_audit, cloth_gate,
//   cloth_self_collision_report.
// Mutating: cloth_body_create, cloth_body_remove, cloth_body_set,
//   cloth_preset_apply, cloth_pin_set, cloth_drape_run,
//   cloth_relax, soft_squash, soft_inflate, collision_repair,
//   membrane_tension_set, cloth_copy, cloth_repair_pass,
//   cloth_self_collision_resolve.

#include "../core/math.hpp"

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

struct Scene;

/// One declared cloth/soft/membrane body. `rest_positions` is the
/// mesh-local snapshot taken at creation (the quality baseline);
/// if the mesh vertex count later changes, quality ops refuse by
/// name (rest mismatch) rather than measuring against the wrong rest.
struct ClothBody {
    std::string name;
    /// cloth | soft | membrane
    std::string kind = "cloth";
    std::string target;    ///< mesh node the body is bound to
    std::string collider;  ///< mesh node treated as sphere collider, "" = ground only
    double stiffness = 0.9;        // 0..1 edge constraint projection
    double shear_stiffness = 0.5;  // 0..1
    double bend_stiffness = 0.2;   // 0..1 (reported; drape uses edge+volume)
    double damping = 0.02;         // velocity loss per step 0..0.9
    double thickness = 0.01;       // clearance kept from collider/ground
    double pressure = 0.0;         // soft: target volume = rest*(1+pressure)
    double gravity = -9.81;
    /// none | top | corners | bottom
    std::string pin_mode = "none";
    double tension = 0.5;          // membrane declared tension 0..1
    double wind_speed = 0.0;       // membrane flutter input
    double ground_y = 0.0;
    bool enabled = true;
    std::vector<Vec3> rest_positions;
    double rest_volume = 0.0;
    bool rest_volume_valid = false;
    // Last drape run record (cloth_drape_report reads this).
    bool has_drape = false;
    bool drape_converged = false;
    int drape_steps = 0;
    int drape_iterations = 0;
    double drape_residual = 0.0;
    double drape_max_stretch = 0.0;
};

struct ClothResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

nlohmann::json cloth_bodies_to_json(const std::vector<ClothBody>& bodies);
void cloth_bodies_from_json(const nlohmann::json& j,
                            std::vector<ClothBody>& bodies);

ClothResult cloth_body_list_op(Scene& s, const nlohmann::json& op);
ClothResult cloth_body_inspect_op(Scene& s, const nlohmann::json& op);
ClothResult cloth_quality_report_op(Scene& s, const nlohmann::json& op);
ClothResult cloth_stretch_report_op(Scene& s, const nlohmann::json& op);
ClothResult cloth_shear_report_op(Scene& s, const nlohmann::json& op);
ClothResult cloth_wrinkle_report_op(Scene& s, const nlohmann::json& op);
ClothResult cloth_drape_report_op(Scene& s, const nlohmann::json& op);
ClothResult soft_body_volume_op(Scene& s, const nlohmann::json& op);
ClothResult soft_body_report_op(Scene& s, const nlohmann::json& op);
ClothResult collision_clearance_op(Scene& s, const nlohmann::json& op);
ClothResult membrane_tension_op(Scene& s, const nlohmann::json& op);
ClothResult membrane_flutter_report_op(Scene& s, const nlohmann::json& op);
ClothResult cloth_compare_op(Scene& s, const nlohmann::json& op);
ClothResult cloth_audit_op(Scene& s, const nlohmann::json& op);
ClothResult cloth_gate_op(Scene& s, const nlohmann::json& op);
ClothResult cloth_body_create_op(Scene& s, const nlohmann::json& op);
ClothResult cloth_body_remove_op(Scene& s, const nlohmann::json& op);
ClothResult cloth_body_set_op(Scene& s, const nlohmann::json& op);
ClothResult cloth_preset_apply_op(Scene& s, const nlohmann::json& op);
ClothResult cloth_pin_set_op(Scene& s, const nlohmann::json& op);
ClothResult cloth_drape_run_op(Scene& s, const nlohmann::json& op);
ClothResult cloth_relax_op(Scene& s, const nlohmann::json& op);
ClothResult soft_squash_op(Scene& s, const nlohmann::json& op);
ClothResult soft_inflate_op(Scene& s, const nlohmann::json& op);
ClothResult collision_repair_op(Scene& s, const nlohmann::json& op);
ClothResult membrane_tension_set_op(Scene& s, const nlohmann::json& op);
ClothResult cloth_copy_op(Scene& s, const nlohmann::json& op);
ClothResult cloth_repair_pass_op(Scene& s, const nlohmann::json& op);
ClothResult cloth_self_collision_report_op(Scene& s,
                                           const nlohmann::json& op);
ClothResult cloth_self_collision_resolve_op(Scene& s,
                                            const nlohmann::json& op);

}  // namespace kiln
