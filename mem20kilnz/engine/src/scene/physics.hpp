#pragma once

/// Physics (v4.0 P12): rigid bodies, cloth, soft bodies, particles,
/// collision and force fields, on the CPU with fixed-step
/// deterministic integration.
///
/// What already existed before this slice, and is NOT rebuilt here:
/// collision-proxy naming/enclosure checks (Family F gate_*),
/// procedural motion plans and gaits (Family I), voxel fields and
/// sculpt displacement (P10), and the clip machinery (P6). None of
/// that integrates dynamics: there was no gravity, no contact
/// response, no cloth, no particles. This file builds those gaps.
///
/// Design, honestly scoped for a CPU asset factory:
/// - Double precision throughout the solvers; scene data stays
///   float, simulation state does not accumulate float error.
/// - Fixed dt, seeded particles: the same spec always produces the
///   same trajectory, bit for bit, on this host.
/// - Rigid bodies are spheres and oriented boxes with mass,
///   inertia tensors, angular velocity, restitution and Coulomb
///   friction. Contacts: sphere-sphere, sphere-box, box-box (SAT),
///   and every shape against planes. Box-box face contacts build a
///   manifold by clipping the incident face against the reference
///   face (up to 8 points; v4.5 slice 5), box-plane uses one point
///   per penetrating corner, and sphere contacts are single-point
///   by geometry. Sequential impulses with positional correction
///   split across manifold points. Stacks of boxes rest stably;
///   mesh-mesh collision and CCD remain outside its scope and are
///   named as such in the docs.
/// - Cloth and soft bodies share a position-based-dynamics (PBD)
///   particle core: distance constraints (structural/shear/bend
///   for cloth, mesh edges for soft), plane/sphere colliders, and
///   for soft bodies a volume constraint whose target volume is
///   the pressure model (target = rest * (1 + pressure)).
/// - Particles are an emitter with rate/burst, cone spread,
///   lifetime, drag, force fields and plane bounce, seeded by a
///   splitmix64 stream so a seed replays exactly.
/// - Force fields are analytic accelerations: gravity/wind
///   (constant vector), wind-drag (toward a wind velocity),
///   vortex, attractor/repulsor and linear drag, each with an
///   optional radius cutoff. Evaluable at a point, which is how
///   the tests measure them against their definitions.
///
/// Simulations are pure functions of their spec: the ops run them
/// and either report measurements or bake the result into the
/// scene (clip tracks for rigid bodies and particles, morph-target
/// shape keys plus a weights clip for cloth/soft), so a simulation
/// ships in a GLB instead of dying in the op result. The journal
/// records the spec, so replay re-runs the same simulation.

#include "../core/math.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace kiln {

struct DVec3 {
    double x = 0, y = 0, z = 0;
    DVec3() = default;
    DVec3(double x_, double y_, double z_) : x(x_), y(y_), z(z_) {}
    explicit DVec3(Vec3 v) : x(v.x), y(v.y), z(v.z) {}
    Vec3 to_vec3() const {
        return {static_cast<float>(x), static_cast<float>(y),
                static_cast<float>(z)};
    }
    DVec3 operator+(DVec3 o) const { return {x + o.x, y + o.y, z + o.z}; }
    DVec3 operator-(DVec3 o) const { return {x - o.x, y - o.y, z - o.z}; }
    DVec3 operator-() const { return {-x, -y, -z}; }
    DVec3 operator*(double s) const { return {x * s, y * s, z * s}; }
    DVec3 operator/(double s) const { return {x / s, y / s, z / s}; }
    DVec3& operator+=(DVec3 o) { x += o.x; y += o.y; z += o.z; return *this; }
    DVec3& operator-=(DVec3 o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
};
inline DVec3 operator*(double s, DVec3 v) { return v * s; }
inline double ddot(DVec3 a, DVec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline DVec3 dcross(DVec3 a, DVec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z,
            a.x * b.y - a.y * b.x};
}
inline double dlen(DVec3 v) { return std::sqrt(ddot(v, v)); }
inline DVec3 dnorm(DVec3 v) {
    const double l = dlen(v);
    return l > 1e-300 ? v / l : DVec3{0, 0, 0};
}

/// Orientation quaternion, w first. Identity is (1, 0, 0, 0).
struct DQuat {
    double w = 1, x = 0, y = 0, z = 0;
};
DQuat dquat_mul(DQuat a, DQuat b);
DQuat dquat_normalize(DQuat q);
DVec3 dquat_rotate(DQuat q, DVec3 v);
DQuat dquat_from_euler_deg(DVec3 deg);
/// XYZ euler degrees for a quaternion, matching the scene's
/// rotation_deg convention (the glTF exporter's euler order).
DVec3 dquat_to_euler_deg(DQuat q);

// ---------------------------------------------------------------------------
// Force fields
// ---------------------------------------------------------------------------

/// One analytic acceleration field. Kinds:
/// - "gravity" / "wind": constant `vector` acceleration.
/// - "wind_drag": drag * (vector - velocity), vector is the wind
///   velocity and strength is the drag coefficient (1/s).
/// - "drag": -strength * velocity.
/// - "vortex": tangential around `axis` through `center`:
///   strength * normalize(cross(axis, r_perp)) / (1 + |r_perp|),
///   where r_perp is the component of (p - center) across the axis.
/// - "attractor": strength * normalize(center - p) / (1 + d^2).
///   Negative strength repels.
/// `radius` > 0 cuts the field off beyond that distance from
/// `center` (a hard cutoff, documented, not smoothed).
struct ForceField {
    std::string kind = "gravity";
    DVec3 vector{0, -9.81, 0};
    DVec3 center{0, 0, 0};
    DVec3 axis{0, 1, 0};
    double strength = 1.0;
    double radius = 0.0;
};

bool force_field_validate(const ForceField& f, std::string& err);
/// Acceleration of one field at a point with a velocity. Exact by
/// definition; the tests measure the closed forms.
DVec3 force_field_accel(const ForceField& f, DVec3 p, DVec3 v);
/// Sum of every field plus the uniform gravity vector.
DVec3 physics_accel(const std::vector<ForceField>& fields, DVec3 gravity,
                    DVec3 p, DVec3 v);

// ---------------------------------------------------------------------------
// Rigid bodies
// ---------------------------------------------------------------------------

struct RigidBody {
    std::string name;
    std::string shape = "sphere";  ///< "sphere" or "box"
    DVec3 position{0, 0, 0};
    DVec3 velocity{0, 0, 0};
    DQuat orientation{};
    DVec3 angular_velocity{0, 0, 0};  ///< rad/s, world frame
    double mass = 1.0;
    bool is_static = false;
    double radius = 0.5;              ///< sphere
    DVec3 half_extents{0.5, 0.5, 0.5};  ///< box
    double restitution = 0.5;
    double friction = 0.5;
    double linear_damping = 0.0;   ///< 1/s, exponential
    double angular_damping = 0.0;
};

/// Half-space n.x >= offset. The ground is normal (0,1,0),
/// offset 0. Restitution/friction combine with the body's by
/// product (restitution) and geometric mean (friction).
struct PhysPlane {
    DVec3 normal{0, 1, 0};
    double offset = 0.0;
    double restitution = 0.5;
    double friction = 0.5;
};

/// A centre-to-centre constraint. "distance" is a rigid rod
/// (position projection + radial velocity removal — the pendulum);
/// "spring" is a Hooke force with damping. `b` < 0 anchors to the
/// fixed `anchor` point instead of a second body.
struct RigidConstraint {
    std::string kind = "distance";
    int a = -1;
    int b = -1;
    DVec3 anchor{0, 0, 0};
    double rest_length = 1.0;
    double stiffness = 100.0;  ///< spring k, N/m
    double damping = 0.0;      ///< spring damping, N.s/m
};

struct RigidSpec {
    std::vector<RigidBody> bodies;
    std::vector<PhysPlane> planes;
    std::vector<ForceField> fields;
    std::vector<RigidConstraint> constraints;
    DVec3 gravity{0, -9.81, 0};
    double dt = 1.0 / 240.0;
    int steps = 240;
    int sample_every = 0;  ///< 0 = no trajectory samples
    int solver_iterations = 10;  // v4.5 slice 5: stacks need the iterations
};

struct RigidSample {
    int step = 0;
    double time = 0.0;
    std::vector<DVec3> positions;
    std::vector<DVec3> euler_deg;
};

struct RigidResult {
    std::vector<RigidBody> bodies;  ///< final state
    std::vector<RigidSample> samples;
    int contacts = 0;               ///< contact impulses applied
    double max_penetration = 0.0;   ///< deepest overlap seen pre-correction
    double energy_initial = 0.0;    ///< kinetic + gravity potential
    double energy_final = 0.0;
    double momentum_initial = 0.0;  ///< |sum m v|
    double momentum_final = 0.0;
};

bool rigid_validate(const RigidSpec& spec, std::string& err);
/// Velocity-Verlet integration, sequential-impulse contacts with
/// restitution/friction and positional correction, distance
/// constraints projected each solver iteration. Deterministic.
bool rigid_simulate(const RigidSpec& spec, RigidResult& out, std::string& err);

// ---------------------------------------------------------------------------
// Cloth and soft bodies (shared PBD particle core)
// ---------------------------------------------------------------------------

struct PhysCollider {
    std::string kind = "plane";  ///< "plane" or "sphere"
    DVec3 normal{0, 1, 0};
    double offset = 0.0;
    DVec3 center{0, 0, 0};
    double radius = 0.5;
    double friction = 0.5;
};

struct ClothSpec {
    int nx = 11;  ///< particles along u
    int ny = 11;  ///< particles along v
    double spacing = 0.1;
    DVec3 origin{0, 1, 0};       ///< particle (0,0)
    DVec3 axis_u{1, 0, 0};
    DVec3 axis_v{0, -1, 0};
    std::vector<int> pins;       ///< particle indices held fixed
    DVec3 gravity{0, -9.81, 0};
    std::vector<ForceField> fields;
    std::vector<PhysCollider> colliders;
    double dt = 1.0 / 60.0;
    int steps = 120;
    int iterations = 20;
    double damping = 0.02;       ///< velocity kept fraction loss per step
    double thickness = 0.0;      ///< collider clearance
    int sample_every = 0;
};

struct SoftSpec {
    std::vector<DVec3> positions;          ///< closed mesh vertices
    std::vector<std::vector<uint32_t>> faces;
    std::vector<int> pins;
    double pressure = 0.0;       ///< target volume = rest * (1 + pressure)
    double volume_stiffness = 1.0;  ///< 0..1 projection strength
    double edge_stiffness = 1.0;    ///< 0..1 projection strength
    DVec3 gravity{0, -9.81, 0};
    std::vector<ForceField> fields;
    std::vector<PhysCollider> colliders;
    double dt = 1.0 / 60.0;
    int steps = 120;
    int iterations = 20;
    double damping = 0.02;
    double thickness = 0.0;
    int sample_every = 0;
};

struct PbdResult {
    std::vector<DVec3> positions;   ///< final
    std::vector<std::vector<DVec3>> samples;  ///< per sampled step, incl. initial
    std::vector<int> sample_steps;
    double max_constraint_error = 0.0;  ///< max |dist-rest|/rest, final
    double mean_speed = 0.0;
    double max_speed = 0.0;
    DVec3 bounds_min{0, 0, 0};
    DVec3 bounds_max{0, 0, 0};
    DVec3 centroid{0, 0, 0};
    double min_collider_clearance = 0.0;  ///< signed; >= -thickness when held out
    double volume_initial = 0.0;  ///< soft only
    double volume_final = 0.0;
    int constraints = 0;
};

bool cloth_validate(const ClothSpec& spec, std::string& err);
bool cloth_simulate(const ClothSpec& spec, PbdResult& out, std::string& err);
bool soft_validate(const SoftSpec& spec, std::string& err);
bool soft_simulate(const SoftSpec& spec, PbdResult& out, std::string& err);
/// Signed volume of a closed triangle mesh (divergence theorem).
double mesh_signed_volume(const std::vector<DVec3>& positions,
                          const std::vector<std::vector<uint32_t>>& faces);

// ---------------------------------------------------------------------------
// Particles
// ---------------------------------------------------------------------------

struct ParticleSpec {
    DVec3 origin{0, 0, 0};
    DVec3 direction{0, 1, 0};
    double speed = 3.0;
    double speed_spread = 0.0;   ///< fraction, uniform in [1-s, 1+s]
    double spread_deg = 15.0;    ///< cone half-angle
    double rate = 60.0;          ///< particles per second
    int burst = 0;               ///< emitted at t=0
    int max_particles = 10000;
    double lifetime = 2.0;
    double lifetime_spread = 0.0;  ///< fraction
    DVec3 gravity{0, -9.81, 0};
    std::vector<ForceField> fields;
    double drag = 0.0;           ///< 1/s linear drag
    std::vector<PhysPlane> planes;  ///< bounce planes
    double restitution = 0.5;
    double friction = 0.5;
    double dt = 1.0 / 60.0;
    int steps = 120;
    uint64_t seed = 1;
    int sample_every = 0;
    bool record_history = false;  ///< per-particle sampled positions (bake)
};

struct ParticleResult {
    int emitted = 0;
    int alive = 0;
    int dead = 0;
    std::vector<DVec3> positions;   ///< alive at end
    std::vector<DVec3> velocities;
    std::vector<std::pair<int, int>> alive_samples;  ///< (step, alive)
    /// history[particle][sample] with alive flags, when recorded.
    std::vector<std::vector<DVec3>> history;
    std::vector<std::vector<char>> history_alive;
    std::vector<int> history_steps;
    DVec3 bounds_min{0, 0, 0};
    DVec3 bounds_max{0, 0, 0};
    DVec3 mean_position{0, 0, 0};
    std::string hash;  ///< FNV-1a over quantized final positions
};

bool particles_validate(const ParticleSpec& spec, std::string& err);
bool particles_simulate(const ParticleSpec& spec, ParticleResult& out,
                        std::string& err);

}  // namespace kiln
