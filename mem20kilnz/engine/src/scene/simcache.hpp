#pragma once

// v7 slice 6 — physics & simulation caches domain (second
// audit-domain slice).
//
// Jesse, Dec 15, 2026: slices 5-15 write native AI-only, real,
// meaningful tools in the domains found by the Blender gap audit
// (645 real gaps, 26 domains; physics & simulation caches held 25
// of the top-200). Not Blender's tools — the domain, filled with
// Kilnz instruments: declared intent, measured result, audit/repair.
//
// Candidates inspected and struck (recorded in TODO.md evidence):
// ptcache.add/remove, fluid.free_*, dpaint toggles, rigidbody
// object_add/remove, boid.rule_add — cache CRUD and UI toggles
// whose conversion would be rebranding. The bake verbs
// (ptcache.bake*, fluid.bake_*, dpaint.bake) survive only as the
// measurable territory underneath: a cache an agent can trust
// needs a hash chain over its frames, a source fingerprint so
// staleness is measured not guessed, replay verification against
// the live solver state, frame-level diffing, a memory budget,
// and repair that truncates corruption or re-bakes staleness with
// before/after numbers. rigidbody.mass_calculate survives as
// mass properties measured from the real mesh (signed volume,
// tetra centroid) times declared density. The composed domain
// audit/repair judges caches and solver state together.
//
// Model honesty: a cache frame stores flattened solver state —
// debris piece world origins, water heightfield heights, cloth
// target vertex positions — quantized to 1e-6 for hashing
// (FNV-1a chain, each frame hashes the previous). Energy is
// measured per kind (debris KE+PE from declared density and
// measured piece volume; water 0.5*sum(v^2)+0.5*g*sum(h^2) over
// the grid, g=9.81 stated; cloth sum of squared displacement
// from rest, a stated proxy, not joules). Momentum is debris
// only; other kinds report null, named. Baking steps the real
// solver where it is steppable (water), captures pre/post where
// the solver is one-shot (debris settle, cloth drape) and says
// so. Inertia uses the solid-box formula on measured bounds —
// stated approximation, not a tensor integral.
//
// Scene layout changed (sim_caches), serialized in scene JSON so
// save/load, undo and the journal round-trip it; deploy needs a
// clean rebuild.
//
// Read-only: sim_cache_list, sim_cache_inspect,
//   sim_cache_integrity_report, sim_cache_staleness_report,
//   sim_cache_frame_report, sim_cache_compare,
//   sim_cache_replay_verify, solver_state_audit,
//   mass_property_report, momentum_energy_report,
//   sim_budget_report, physics_domain_audit.
// Mutating: sim_cache_bake, sim_cache_repair, sim_cache_prune,
//   physics_domain_repair_pass.

#include <cstdint>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

struct Scene;

/// One captured solver state. `values` is the flattened state
/// (kind-dependent, see header). `hash` chains: FNV-1a over the
/// previous frame's hash, quantized t and quantized values.
struct SimCacheFrame {
    double t = 0;
    uint64_t hash = 0;
    double energy = 0;
    bool has_momentum = false;
    double momentum[3] = {0, 0, 0};
    std::vector<double> values;
};

/// A named simulation cache bound to a solver body by kind+source.
struct SimCache {
    std::string name;
    std::string kind;    // debris | water | cloth
    std::string source;  // destruction/water/cloth body name
    std::string solver;  // stated solver identity at bake time
    double dt = 0;       // seconds per frame (0 = one-shot capture)
    uint64_t source_fingerprint = 0;  // source state hash at bake end
    std::vector<SimCacheFrame> frames;
};

nlohmann::json sim_caches_to_json(const std::vector<SimCache>& caches);
void sim_caches_from_json(const nlohmann::json& j,
                          std::vector<SimCache>& caches);

struct SimCacheResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

SimCacheResult sim_cache_list_op(const Scene& s, const nlohmann::json& op);
SimCacheResult sim_cache_inspect_op(const Scene& s, const nlohmann::json& op);
SimCacheResult sim_cache_integrity_report_op(const Scene& s, const nlohmann::json& op);
SimCacheResult sim_cache_staleness_report_op(const Scene& s, const nlohmann::json& op);
SimCacheResult sim_cache_frame_report_op(const Scene& s, const nlohmann::json& op);
SimCacheResult sim_cache_compare_op(const Scene& s, const nlohmann::json& op);
SimCacheResult sim_cache_replay_verify_op(const Scene& s, const nlohmann::json& op);
SimCacheResult solver_state_audit_op(const Scene& s, const nlohmann::json& op);
SimCacheResult mass_property_report_op(const Scene& s, const nlohmann::json& op);
SimCacheResult momentum_energy_report_op(const Scene& s, const nlohmann::json& op);
SimCacheResult sim_budget_report_op(const Scene& s, const nlohmann::json& op);
SimCacheResult physics_domain_audit_op(const Scene& s, const nlohmann::json& op);
SimCacheResult sim_cache_bake_op(Scene& s, const nlohmann::json& op);
SimCacheResult sim_cache_repair_op(Scene& s, const nlohmann::json& op);
SimCacheResult sim_cache_prune_op(Scene& s, const nlohmann::json& op);
SimCacheResult physics_domain_repair_pass_op(Scene& s, const nlohmann::json& op);
// v8 slice 9 — physics/caches round 2 (extends v7 slice 6).
SimCacheResult sim_cache_coverage_report_op(const Scene& s, const nlohmann::json& op);
SimCacheResult sim_cache_storage_estimate_op(const Scene& s, const nlohmann::json& op);
SimCacheResult sim_cache_determinism_report_op(const Scene& s, const nlohmann::json& op);
SimCacheResult sim_cache_temporal_report_op(const Scene& s, const nlohmann::json& op);
SimCacheResult fluid_stage_audit_op(const Scene& s, const nlohmann::json& op);
SimCacheResult dynamic_paint_audit_op(const Scene& s, const nlohmann::json& op);
SimCacheResult physics_round2_audit_op(const Scene& s, const nlohmann::json& op);
SimCacheResult rigidbody_keyframe_bake_solve_op(Scene& s, const nlohmann::json& op);

}  // namespace kiln
