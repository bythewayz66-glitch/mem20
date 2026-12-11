#include "physics.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <set>
#include <utility>

namespace kiln {
namespace {

bool finite_d(double v) { return std::isfinite(v); }
bool finite_v(DVec3 v) { return finite_d(v.x) && finite_d(v.y) && finite_d(v.z); }
const double kPi = 3.14159265358979323846;

}  // namespace

DQuat dquat_mul(DQuat a, DQuat b) {
    return {a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
            a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
            a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w};
}

DQuat dquat_normalize(DQuat q) {
    const double l = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    if (l <= 0.0) return {};
    return {q.w / l, q.x / l, q.y / l, q.z / l};
}

DVec3 dquat_rotate(DQuat q, DVec3 v) {
    const DVec3 u{q.x, q.y, q.z};
    return v + dcross(u, dcross(u, v) + v * q.w) * 2.0;
}

DQuat dquat_from_euler_deg(DVec3 deg) {
    const double hx = deg.x * kPi / 360.0, hy = deg.y * kPi / 360.0,
                 hz = deg.z * kPi / 360.0;
    const DQuat qx{std::cos(hx), std::sin(hx), 0, 0};
    const DQuat qy{std::cos(hy), 0, std::sin(hy), 0};
    const DQuat qz{std::cos(hz), 0, 0, std::sin(hz)};
    // XYZ intrinsic order, matching the glTF exporter's euler code:
    // q = qx * qy * qz in the exporter's component formula.
    return dquat_normalize(dquat_mul(dquat_mul(qx, qy), qz));
}

DVec3 dquat_to_euler_deg(DQuat q) {
    q = dquat_normalize(q);
    // Rotation matrix of q, then XYZ euler extraction:
    // R = Rx * Ry * Rz, so R[0][2] = sin(y) in this convention's
    // matrix layout (row-major, v' = R v).
    const double r02 = 2.0 * (q.x * q.z + q.w * q.y);
    const double r12 = 2.0 * (q.y * q.z - q.w * q.x);
    const double r22 = 1.0 - 2.0 * (q.x * q.x + q.y * q.y);
    const double r01 = 2.0 * (q.x * q.y - q.w * q.z);
    const double r00 = 1.0 - 2.0 * (q.y * q.y + q.z * q.z);
    const double sy = std::max(-1.0, std::min(1.0, r02));
    const double y = std::asin(sy);
    double x, z;
    if (std::abs(std::cos(y)) > 1e-9) {
        x = std::atan2(-r12, r22);
        z = std::atan2(-r01, r00);
    } else {
        // Gimbal lock: fold z into x.
        const double r10 = 2.0 * (q.x * q.y + q.w * q.z);
        const double r11 = 1.0 - 2.0 * (q.x * q.x + q.z * q.z);
        x = std::atan2(r10, r11);
        z = 0.0;
    }
    const double to_deg = 180.0 / kPi;
    return {x * to_deg, y * to_deg, z * to_deg};
}

// ---------------------------------------------------------------------------
// Force fields
// ---------------------------------------------------------------------------

bool force_field_validate(const ForceField& f, std::string& err) {
    static const char* kinds[] = {"gravity", "wind",   "wind_drag",
                                  "drag",    "vortex", "attractor"};
    bool known = false;
    for (const char* k : kinds) known = known || f.kind == k;
    if (!known) {
        err = "unknown force field kind '" + f.kind +
              "' (gravity, wind, wind_drag, drag, vortex, attractor)";
        return false;
    }
    if (!finite_v(f.vector) || !finite_v(f.center) || !finite_v(f.axis) ||
        !finite_d(f.strength) || !finite_d(f.radius)) {
        err = "force field '" + f.kind + "' has a non-finite value";
        return false;
    }
    if (f.radius < 0.0) {
        err = "force field radius must be >= 0";
        return false;
    }
    if (f.kind == "vortex" && dlen(f.axis) < 1e-12) {
        err = "vortex axis must be non-zero";
        return false;
    }
    return true;
}

DVec3 force_field_accel(const ForceField& f, DVec3 p, DVec3 v) {
    if (f.radius > 0.0 && dlen(p - f.center) > f.radius) return {0, 0, 0};
    if (f.kind == "gravity" || f.kind == "wind") return f.vector;
    if (f.kind == "wind_drag") return (f.vector - v) * f.strength;
    if (f.kind == "drag") return v * (-f.strength);
    if (f.kind == "attractor") {
        const DVec3 d = f.center - p;
        const double dist = dlen(d);
        if (dist < 1e-12) return {0, 0, 0};
        return d / dist * (f.strength / (1.0 + dist * dist));
    }
    if (f.kind == "vortex") {
        const DVec3 axis = dnorm(f.axis);
        const DVec3 r = p - f.center;
        const DVec3 r_perp = r - axis * ddot(r, axis);
        const double dist = dlen(r_perp);
        if (dist < 1e-12) return {0, 0, 0};
        const DVec3 tangent = dcross(axis, r_perp) / dist;
        return tangent * (f.strength / (1.0 + dist));
    }
    return {0, 0, 0};
}

DVec3 physics_accel(const std::vector<ForceField>& fields, DVec3 gravity,
                    DVec3 p, DVec3 v) {
    DVec3 a = gravity;
    for (const ForceField& f : fields) a += force_field_accel(f, p, v);
    return a;
}

namespace {

// ---------------------------------------------------------------------------
// Rigid body internals
// ---------------------------------------------------------------------------

struct BodyState {
    RigidBody b;
    double inv_mass = 0.0;
    DVec3 inv_inertia_local{0, 0, 0};  ///< diagonal, body frame
};

DVec3 inertia_diag(const RigidBody& b) {
    if (b.shape == "sphere") {
        const double i = 0.4 * b.mass * b.radius * b.radius;
        return {i, i, i};
    }
    const double hx = b.half_extents.x, hy = b.half_extents.y,
                 hz = b.half_extents.z;
    const double k = b.mass / 3.0;  // (1/12) m (2h)^2 sums
    return {k * (hy * hy + hz * hz), k * (hx * hx + hz * hz),
            k * (hx * hx + hy * hy)};
}

/// World-frame inverse inertia applied to a vector:
/// R * diag(inv) * R^T * v.
DVec3 apply_inv_inertia(const BodyState& s, DVec3 v) {
    if (s.inv_mass == 0.0) return {0, 0, 0};
    const DQuat q = s.b.orientation;
    const DQuat qc{q.w, -q.x, -q.y, -q.z};
    DVec3 local = dquat_rotate(qc, v);
    local = {local.x * s.inv_inertia_local.x,
             local.y * s.inv_inertia_local.y,
             local.z * s.inv_inertia_local.z};
    return dquat_rotate(q, local);
}

DVec3 point_velocity(const BodyState& s, DVec3 point) {
    return s.b.velocity +
           dcross(s.b.angular_velocity, point - s.b.position);
}

struct Contact {
    int a = -1;
    int b = -1;              ///< -1 = plane/static
    DVec3 normal{0, 1, 0};   ///< from a toward b (plane: out of plane)
    DVec3 point{0, 0, 0};
    double penetration = 0.0;
    double restitution = 0.5;
    double friction = 0.5;
};

std::vector<DVec3> box_corners(const RigidBody& b) {
    std::vector<DVec3> out;
    for (int i = 0; i < 8; ++i) {
        const DVec3 local{(i & 1 ? 1.0 : -1.0) * b.half_extents.x,
                          (i & 2 ? 1.0 : -1.0) * b.half_extents.y,
                          (i & 4 ? 1.0 : -1.0) * b.half_extents.z};
        out.push_back(b.position + dquat_rotate(b.orientation, local));
    }
    return out;
}

DVec3 box_support(const RigidBody& b, DVec3 dir_world) {
    const DQuat qc{b.orientation.w, -b.orientation.x, -b.orientation.y,
                   -b.orientation.z};
    const DVec3 d = dquat_rotate(qc, dir_world);
    const DVec3 local{(d.x >= 0 ? 1.0 : -1.0) * b.half_extents.x,
                      (d.y >= 0 ? 1.0 : -1.0) * b.half_extents.y,
                      (d.z >= 0 ? 1.0 : -1.0) * b.half_extents.z};
    return b.position + dquat_rotate(b.orientation, local);
}

double box_radius_along(const RigidBody& b, DVec3 dir_world) {
    const DQuat qc{b.orientation.w, -b.orientation.x, -b.orientation.y,
                   -b.orientation.z};
    const DVec3 d = dquat_rotate(qc, dir_world);
    return std::abs(d.x) * b.half_extents.x +
           std::abs(d.y) * b.half_extents.y +
           std::abs(d.z) * b.half_extents.z;
}

void combine_material(double ra, double fa, double rb, double fb,
                      double& rest, double& fric) {
    rest = ra * rb;
    fric = std::sqrt(std::max(0.0, fa * fb));
}

void detect_plane_contacts(const std::vector<BodyState>& states,
                           const std::vector<PhysPlane>& planes,
                           std::vector<Contact>& out) {
    for (size_t i = 0; i < states.size(); ++i) {
        const RigidBody& b = states[i].b;
        if (states[i].inv_mass == 0.0) continue;
        for (const PhysPlane& pl : planes) {
            const DVec3 n = dnorm(pl.normal);
            double rest, fric;
            combine_material(b.restitution, b.friction, pl.restitution,
                             pl.friction, rest, fric);
            if (b.shape == "sphere") {
                const double dist = ddot(n, b.position) - pl.offset;
                if (dist < b.radius) {
                    Contact c;
                    c.a = static_cast<int>(i);
                    c.normal = n;
                    c.point = b.position - n * b.radius;
                    c.penetration = b.radius - dist;
                    c.restitution = rest;
                    c.friction = fric;
                    out.push_back(c);
                }
            } else {
                for (const DVec3& corner : box_corners(b)) {
                    const double dist = ddot(n, corner) - pl.offset;
                    if (dist < 0.0) {
                        Contact c;
                        c.a = static_cast<int>(i);
                        c.normal = n;
                        c.point = corner;
                        c.penetration = -dist;
                        c.restitution = rest;
                        c.friction = fric;
                        out.push_back(c);
                    }
                }
            }
        }
    }
}

bool sphere_box_contact(const RigidBody& sphere, const RigidBody& box,
                        DVec3& normal_from_sphere, DVec3& point,
                        double& penetration) {
    const DQuat qc{box.orientation.w, -box.orientation.x, -box.orientation.y,
                   -box.orientation.z};
    const DVec3 local = dquat_rotate(qc, sphere.position - box.position);
    const DVec3 clamped{
        std::max(-box.half_extents.x, std::min(box.half_extents.x, local.x)),
        std::max(-box.half_extents.y, std::min(box.half_extents.y, local.y)),
        std::max(-box.half_extents.z, std::min(box.half_extents.z, local.z))};
    const DVec3 delta = local - clamped;
    const double dist = dlen(delta);
    if (dist > sphere.radius) return false;
    if (dist > 1e-12) {
        // Normal points from box surface toward sphere centre;
        // contact normal (a=sphere toward b=box) is its negation.
        const DVec3 n_local = delta / dist;
        normal_from_sphere = -dquat_rotate(box.orientation, n_local);
        point = box.position + dquat_rotate(box.orientation, clamped);
        penetration = sphere.radius - dist;
        return true;
    }
    // Centre inside the box: exit along the shallowest local axis.
    const double dx = box.half_extents.x - std::abs(local.x);
    const double dy = box.half_extents.y - std::abs(local.y);
    const double dz = box.half_extents.z - std::abs(local.z);
    DVec3 n_local{0, 0, 0};
    double depth = dx;
    n_local = {local.x >= 0 ? 1.0 : -1.0, 0, 0};
    if (dy < depth) { depth = dy; n_local = {0, local.y >= 0 ? 1.0 : -1.0, 0}; }
    if (dz < depth) { depth = dz; n_local = {0, 0, local.z >= 0 ? 1.0 : -1.0}; }
    normal_from_sphere = -dquat_rotate(box.orientation, n_local);
    point = sphere.position;
    penetration = depth + sphere.radius;
    return true;
}

bool box_box_contact(const RigidBody& a, const RigidBody& b, DVec3& normal,
                     DVec3& point, double& penetration) {
    // Separating axis test over both boxes' face axes and edge
    // cross products; the minimum-overlap axis is the contact
    // normal. One contact point: midpoint of the two support
    // points along that axis.
    std::vector<DVec3> axes;
    for (int i = 0; i < 3; ++i) {
        DVec3 e{0, 0, 0};
        if (i == 0) e.x = 1; else if (i == 1) e.y = 1; else e.z = 1;
        axes.push_back(dquat_rotate(a.orientation, e));
        axes.push_back(dquat_rotate(b.orientation, e));
    }
    const size_t face_axes = axes.size();
    for (size_t i = 0; i < 3; ++i)
        for (size_t j = 0; j < 3; ++j) {
            const DVec3 c = dcross(axes[i * 2], axes[j * 2 + 1]);
            if (dlen(c) > 1e-9) axes.push_back(dnorm(c));
        }
    (void)face_axes;
    const DVec3 delta = b.position - a.position;
    double best_overlap = std::numeric_limits<double>::max();
    DVec3 best_axis{0, 1, 0};
    for (DVec3 axis : axes) {
        axis = dnorm(axis);
        const double ra = box_radius_along(a, axis);
        const double rb = box_radius_along(b, axis);
        const double dist = std::abs(ddot(delta, axis));
        const double overlap = ra + rb - dist;
        if (overlap < 0.0) return false;
        if (overlap < best_overlap) {
            best_overlap = overlap;
            best_axis = ddot(delta, axis) >= 0 ? axis : -axis;
        }
    }
    normal = best_axis;
    penetration = best_overlap;
    point = (box_support(a, normal) + box_support(b, -normal)) * 0.5;
    return true;
}

void detect_pair_contacts(const std::vector<BodyState>& states,
                          std::vector<Contact>& out) {
    const size_t n = states.size();
    for (size_t i = 0; i < n; ++i) {
        for (size_t j = i + 1; j < n; ++j) {
            if (states[i].inv_mass == 0.0 && states[j].inv_mass == 0.0)
                continue;
            const RigidBody& a = states[i].b;
            const RigidBody& b = states[j].b;
            Contact c;
            c.a = static_cast<int>(i);
            c.b = static_cast<int>(j);
            combine_material(a.restitution, a.friction, b.restitution,
                             b.friction, c.restitution, c.friction);
            bool hit = false;
            if (a.shape == "sphere" && b.shape == "sphere") {
                const DVec3 delta = b.position - a.position;
                const double dist = dlen(delta);
                const double rsum = a.radius + b.radius;
                if (dist < rsum) {
                    hit = true;
                    c.normal = dist > 1e-12 ? delta / dist : DVec3{0, 1, 0};
                    c.penetration = rsum - dist;
                    c.point = a.position + c.normal * (a.radius - c.penetration * 0.5);
                }
            } else if (a.shape == "sphere" && b.shape == "box") {
                hit = sphere_box_contact(a, b, c.normal, c.point, c.penetration);
            } else if (a.shape == "box" && b.shape == "sphere") {
                DVec3 n_from_sphere;
                hit = sphere_box_contact(b, a, n_from_sphere, c.point,
                                         c.penetration);
                c.normal = -n_from_sphere;
            } else {
                hit = box_box_contact(a, b, c.normal, c.point, c.penetration);
            }
            if (hit) out.push_back(c);
        }
    }
}

/// Effective inverse mass along a direction at a contact point,
/// including the rotational term.
double contact_inv_mass(const BodyState& s, DVec3 point, DVec3 dir) {
    if (s.inv_mass == 0.0) return 0.0;
    const DVec3 r = point - s.b.position;
    const DVec3 rot = dcross(apply_inv_inertia(s, dcross(r, dir)), r);
    return s.inv_mass + ddot(dir, rot);
}

void apply_impulse(BodyState& s, DVec3 impulse, DVec3 point) {
    if (s.inv_mass == 0.0) return;
    s.b.velocity += impulse * s.inv_mass;
    const DVec3 r = point - s.b.position;
    s.b.angular_velocity += apply_inv_inertia(s, dcross(r, impulse));
}

void solve_contact(std::vector<BodyState>& states, const Contact& c,
                   int& impulse_count) {
    BodyState& A = states[static_cast<size_t>(c.a)];
    const bool has_b = c.b >= 0;
    // Positional correction first (split by inverse mass, full
    // correction for the deepest contact each iteration).
    const double inv_a = A.inv_mass;
    const double inv_b = has_b ? states[static_cast<size_t>(c.b)].inv_mass : 0.0;
    const double inv_sum = inv_a + inv_b;
    if (inv_sum <= 0.0) return;
    if (c.penetration > 0.0) {
        // Normal points from a toward b (or out of the plane for
        // b < 0, where a is pushed along +normal).
        const DVec3 push = c.normal * c.penetration;
        if (has_b) {
            A.b.position -= push * (inv_a / inv_sum);
            states[static_cast<size_t>(c.b)].b.position +=
                push * (inv_b / inv_sum);
        } else {
            A.b.position += push;
        }
    }
    // Separation velocity along the normal. For a pair the normal
    // points from a toward b, so separation is (v_b - v_a) . n.
    // For a plane the normal points out of the plane toward a, so
    // separation is v_a . n. Either way approach is negative.
    DVec3 rel;
    if (has_b) {
        rel = point_velocity(states[static_cast<size_t>(c.b)], c.point) -
              point_velocity(A, c.point);
    } else {
        rel = point_velocity(A, c.point);
    }
    const double vn = ddot(rel, c.normal);
    // Restitution only above a resting threshold, or a body on the
    // ground micro-bounces forever instead of settling.
    const double rest = vn < -0.5 ? c.restitution : 0.0;
    double jn = 0.0;
    if (vn < 0.0) {
        const double denom =
            contact_inv_mass(A, c.point, c.normal) +
            (has_b ? contact_inv_mass(states[static_cast<size_t>(c.b)],
                                       c.point, c.normal)
                   : 0.0);
        if (denom > 0.0) {
            jn = -(1.0 + rest) * vn / denom;
            const DVec3 impulse = c.normal * jn;
            // Impulse on b is +jn*n, on a is -jn*n. For a plane,
            // a receives +jn*n (out of the plane).
            if (has_b) {
                apply_impulse(A, -impulse, c.point);
                apply_impulse(states[static_cast<size_t>(c.b)], impulse,
                              c.point);
            } else {
                apply_impulse(A, impulse, c.point);
            }
            ++impulse_count;
        }
    }
    // Coulomb friction: cancel tangential relative velocity up to
    // mu * jn. Recompute rel after the normal impulse.
    if (jn > 0.0 && c.friction > 0.0) {
        if (has_b) {
            rel = point_velocity(states[static_cast<size_t>(c.b)], c.point) -
                  point_velocity(A, c.point);
        } else {
            rel = point_velocity(A, c.point);
        }
        const DVec3 tangent_vel = rel - c.normal * ddot(rel, c.normal);
        const double t_speed = dlen(tangent_vel);
        if (t_speed > 1e-12) {
            const DVec3 tangent = tangent_vel / t_speed;
            const double denom =
                contact_inv_mass(A, c.point, tangent) +
                (has_b ? contact_inv_mass(states[static_cast<size_t>(c.b)],
                                           c.point, tangent)
                       : 0.0);
            if (denom > 0.0) {
                double jt = -t_speed / denom;
                const double max_jt = c.friction * jn;
                jt = std::max(-max_jt, std::min(max_jt, jt));
                const DVec3 impulse = tangent * jt;
                if (has_b) {
                    apply_impulse(A, -impulse, c.point);
                    apply_impulse(states[static_cast<size_t>(c.b)], impulse,
                                  c.point);
                } else {
                    apply_impulse(A, impulse, c.point);
                }
            }
        }
    }
}

double body_energy(const BodyState& s, DVec3 gravity) {
    const double m = s.b.mass;
    double e = 0.5 * m * ddot(s.b.velocity, s.b.velocity);
    const DVec3 inertia = inertia_diag(s.b);
    const DQuat qc{s.b.orientation.w, -s.b.orientation.x,
                   -s.b.orientation.y, -s.b.orientation.z};
    const DVec3 w_local = dquat_rotate(qc, s.b.angular_velocity);
    e += 0.5 * (inertia.x * w_local.x * w_local.x +
                inertia.y * w_local.y * w_local.y +
                inertia.z * w_local.z * w_local.z);
    e += -m * ddot(gravity, s.b.position);  // potential, zero at origin
    return e;
}

}  // namespace

bool rigid_validate(const RigidSpec& spec, std::string& err) {
    if (spec.bodies.empty()) {
        err = "rigid simulation needs at least one body";
        return false;
    }
    if (spec.bodies.size() > 256) {
        err = "rigid simulation is capped at 256 bodies";
        return false;
    }
    if (!(spec.dt > 0.0) || spec.dt > 0.1 || !finite_d(spec.dt)) {
        err = "dt must be in (0, 0.1]";
        return false;
    }
    if (spec.steps < 1 || spec.steps > 200000) {
        err = "steps must be in 1..200000";
        return false;
    }
    if (static_cast<double>(spec.steps) *
            static_cast<double>(spec.bodies.size()) >
        4000000.0) {
        err = "steps*bodies exceeds the 4,000,000 body-step budget";
        return false;
    }
    if (spec.solver_iterations < 1 || spec.solver_iterations > 64) {
        err = "solver_iterations must be in 1..64";
        return false;
    }
    if (!finite_v(spec.gravity)) {
        err = "gravity must be finite";
        return false;
    }
    std::set<std::string> names;
    for (const RigidBody& b : spec.bodies) {
        if (b.name.empty()) {
            err = "every rigid body needs a name";
            return false;
        }
        if (!names.insert(b.name).second) {
            err = "duplicate rigid body name '" + b.name + "'";
            return false;
        }
        if (b.shape != "sphere" && b.shape != "box") {
            err = "body '" + b.name + "' shape must be sphere or box";
            return false;
        }
        if (!finite_v(b.position) || !finite_v(b.velocity) ||
            !finite_v(b.angular_velocity)) {
            err = "body '" + b.name + "' has a non-finite state";
            return false;
        }
        if (!b.is_static && !(b.mass > 0.0)) {
            err = "body '" + b.name + "' mass must be positive";
            return false;
        }
        if (b.shape == "sphere" && !(b.radius > 0.0)) {
            err = "body '" + b.name + "' radius must be positive";
            return false;
        }
        if (b.shape == "box" &&
            !(b.half_extents.x > 0 && b.half_extents.y > 0 &&
              b.half_extents.z > 0)) {
            err = "body '" + b.name + "' half_extents must be positive";
            return false;
        }
        if (b.restitution < 0.0 || b.restitution > 1.0 || b.friction < 0.0) {
            err = "body '" + b.name +
                  "' restitution must be in [0,1] and friction >= 0";
            return false;
        }
    }
    for (const PhysPlane& p : spec.planes) {
        if (dlen(p.normal) < 1e-12 || !finite_d(p.offset)) {
            err = "a collision plane has a zero normal or bad offset";
            return false;
        }
    }
    for (const ForceField& f : spec.fields)
        if (!force_field_validate(f, err)) return false;
    for (const RigidConstraint& c : spec.constraints) {
        if (c.kind != "distance" && c.kind != "spring") {
            err = "constraint kind must be distance or spring";
            return false;
        }
        if (c.a < 0 || c.a >= static_cast<int>(spec.bodies.size()) ||
            c.b >= static_cast<int>(spec.bodies.size())) {
            err = "constraint body index out of range";
            return false;
        }
        if (!(c.rest_length > 0.0)) {
            err = "constraint rest_length must be positive";
            return false;
        }
    }
    return true;
}

bool rigid_simulate(const RigidSpec& spec, RigidResult& out, std::string& err) {
    if (!rigid_validate(spec, err)) return false;
    std::vector<BodyState> states;
    for (const RigidBody& b : spec.bodies) {
        BodyState s;
        s.b = b;
        s.b.orientation = dquat_normalize(b.orientation);
        if (!b.is_static) {
            s.inv_mass = 1.0 / b.mass;
            const DVec3 inertia = inertia_diag(b);
            s.inv_inertia_local = {1.0 / inertia.x, 1.0 / inertia.y,
                                   1.0 / inertia.z};
        }
        states.push_back(s);
    }
    auto total_energy = [&]() {
        double e = 0.0;
        for (const BodyState& s : states)
            if (s.inv_mass > 0.0) e += body_energy(s, spec.gravity);
        return e;
    };
    auto total_momentum = [&]() {
        DVec3 p{0, 0, 0};
        for (const BodyState& s : states)
            if (s.inv_mass > 0.0) p += s.b.velocity * s.b.mass;
        return dlen(p);
    };
    out = RigidResult{};
    out.energy_initial = total_energy();
    out.momentum_initial = total_momentum();

    auto record = [&](int step) {
        if (spec.sample_every <= 0) return;
        if (step % spec.sample_every != 0 && step != spec.steps) return;
        RigidSample sample;
        sample.step = step;
        sample.time = step * spec.dt;
        for (const BodyState& s : states) {
            sample.positions.push_back(s.b.position);
            sample.euler_deg.push_back(dquat_to_euler_deg(s.b.orientation));
        }
        out.samples.push_back(std::move(sample));
    };
    record(0);

    // Spring forces as accelerations, evaluated at a state snapshot.
    auto spring_accels = [&](const std::vector<BodyState>& st) {
        std::vector<DVec3> acc(st.size(), DVec3{0, 0, 0});
        for (const RigidConstraint& c : spec.constraints) {
            if (c.kind != "spring") continue;
            const DVec3 pa = st[static_cast<size_t>(c.a)].b.position;
            const DVec3 pb = c.b >= 0
                                 ? st[static_cast<size_t>(c.b)].b.position
                                 : c.anchor;
            const DVec3 va = st[static_cast<size_t>(c.a)].b.velocity;
            const DVec3 vb = c.b >= 0
                                 ? st[static_cast<size_t>(c.b)].b.velocity
                                 : DVec3{0, 0, 0};
            const DVec3 delta = pb - pa;
            const double dist = dlen(delta);
            if (dist < 1e-12) continue;
            const DVec3 dir = delta / dist;
            const double stretch = dist - c.rest_length;
            const double rel_speed = ddot(vb - va, dir);
            const double force =
                c.stiffness * stretch + c.damping * rel_speed;
            const DVec3 f = dir * force;
            acc[static_cast<size_t>(c.a)] +=
                f * st[static_cast<size_t>(c.a)].inv_mass;
            if (c.b >= 0)
                acc[static_cast<size_t>(c.b)] -=
                    f * st[static_cast<size_t>(c.b)].inv_mass;
        }
        return acc;
    };

    const double dt = spec.dt;
    for (int step = 1; step <= spec.steps; ++step) {
        const std::vector<DVec3> spring0 = spring_accels(states);
        std::vector<DVec3> a0(states.size());
        for (size_t i = 0; i < states.size(); ++i) {
            if (states[i].inv_mass == 0.0) continue;
            a0[i] = physics_accel(spec.fields, spec.gravity,
                                  states[i].b.position, states[i].b.velocity) +
                    spring0[i];
            states[i].b.position +=
                states[i].b.velocity * dt + a0[i] * (0.5 * dt * dt);
            // Orientation: q += 0.5 * omega_quat * q * dt, normalized.
            const DVec3 w = states[i].b.angular_velocity;
            if (dlen(w) > 0.0) {
                const DQuat wq{0, w.x, w.y, w.z};
                const DQuat dq = dquat_mul(wq, states[i].b.orientation);
                DQuat q = states[i].b.orientation;
                q.w += 0.5 * dt * dq.w;
                q.x += 0.5 * dt * dq.x;
                q.y += 0.5 * dt * dq.y;
                q.z += 0.5 * dt * dq.z;
                states[i].b.orientation = dquat_normalize(q);
            }
        }
        const std::vector<DVec3> spring1 = spring_accels(states);
        for (size_t i = 0; i < states.size(); ++i) {
            if (states[i].inv_mass == 0.0) continue;
            const DVec3 v_pred = states[i].b.velocity + a0[i] * dt;
            const DVec3 a1 =
                physics_accel(spec.fields, spec.gravity,
                              states[i].b.position, v_pred) +
                spring1[i];
            states[i].b.velocity += (a0[i] + a1) * (0.5 * dt);
            if (states[i].b.linear_damping > 0.0)
                states[i].b.velocity =
                    states[i].b.velocity *
                    std::exp(-states[i].b.linear_damping * dt);
            if (states[i].b.angular_damping > 0.0)
                states[i].b.angular_velocity =
                    states[i].b.angular_velocity *
                    std::exp(-states[i].b.angular_damping * dt);
        }
        // Contacts and distance constraints, iterated.
        for (int iter = 0; iter < spec.solver_iterations; ++iter) {
            std::vector<Contact> contacts;
            detect_plane_contacts(states, spec.planes, contacts);
            detect_pair_contacts(states, contacts);
            for (const Contact& c : contacts) {
                if (iter == 0)
                    out.max_penetration =
                        std::max(out.max_penetration, c.penetration);
                solve_contact(states, c, out.contacts);
            }
            for (const RigidConstraint& c : spec.constraints) {
                if (c.kind != "distance") continue;
                BodyState& A = states[static_cast<size_t>(c.a)];
                const DVec3 pb = c.b >= 0
                                     ? states[static_cast<size_t>(c.b)].b.position
                                     : c.anchor;
                const double inv_a = A.inv_mass;
                const double inv_b =
                    c.b >= 0 ? states[static_cast<size_t>(c.b)].inv_mass : 0.0;
                const double inv_sum = inv_a + inv_b;
                if (inv_sum <= 0.0) continue;
                const DVec3 delta = A.b.position - pb;
                const double dist = dlen(delta);
                if (dist < 1e-12) continue;
                const DVec3 dir = delta / dist;
                const double error = dist - c.rest_length;
                A.b.position -= dir * (error * inv_a / inv_sum);
                if (c.b >= 0)
                    states[static_cast<size_t>(c.b)].b.position +=
                        dir * (error * inv_b / inv_sum);
                // Remove the radial relative velocity: the rod
                // neither stretches nor compresses.
                const DVec3 vb = c.b >= 0
                                     ? states[static_cast<size_t>(c.b)].b.velocity
                                     : DVec3{0, 0, 0};
                const double radial = ddot(A.b.velocity - vb, dir);
                A.b.velocity -= dir * (radial * inv_a / inv_sum);
                if (c.b >= 0)
                    states[static_cast<size_t>(c.b)].b.velocity +=
                        dir * (radial * inv_b / inv_sum);
            }
        }
        record(step);
    }
    for (const BodyState& s : states) out.bodies.push_back(s.b);
    out.energy_final = total_energy();
    out.momentum_final = total_momentum();
    return true;
}

// ---------------------------------------------------------------------------
// PBD core (cloth + soft)
// ---------------------------------------------------------------------------

namespace {

struct PbdConstraint {
    int a = -1;
    int b = -1;
    double rest = 0.0;
    double stiffness = 1.0;  ///< 0..1 projection fraction
};

struct PbdSystem {
    std::vector<DVec3> pos;
    std::vector<DVec3> prev;
    std::vector<DVec3> vel;
    std::vector<char> pinned;
    std::vector<PbdConstraint> constraints;
    std::vector<PhysCollider> colliders;
    std::vector<ForceField> fields;
    DVec3 gravity{0, -9.81, 0};
    double damping = 0.02;
    double thickness = 0.0;
    // Soft-body volume constraint; disabled when faces is empty.
    std::vector<std::vector<uint32_t>> faces;
    double target_volume = 0.0;
    double volume_stiffness = 1.0;
};

double collider_clearance(const PhysCollider& c, DVec3 p) {
    if (c.kind == "sphere") return dlen(p - c.center) - c.radius;
    return ddot(dnorm(c.normal), p) - c.offset;
}

void pbd_collide(PbdSystem& s) {
    for (size_t i = 0; i < s.pos.size(); ++i) {
        if (s.pinned[i]) continue;
        for (const PhysCollider& c : s.colliders) {
            if (c.kind == "sphere") {
                const DVec3 delta = s.pos[i] - c.center;
                const double dist = dlen(delta);
                const double want = c.radius + s.thickness;
                if (dist < want) {
                    const DVec3 n =
                        dist > 1e-12 ? delta / dist : DVec3{0, 1, 0};
                    s.pos[i] = c.center + n * want;
                    // Friction: pull the previous position toward
                    // the contact so tangential velocity is damped
                    // by the friction fraction.
                    if (c.friction > 0.0) {
                        const DVec3 tangential =
                            (s.pos[i] - s.prev[i]) -
                            n * ddot(s.pos[i] - s.prev[i], n);
                        s.prev[i] += tangential * std::min(1.0, c.friction);
                    }
                }
            } else {
                const DVec3 n = dnorm(c.normal);
                const double dist = ddot(n, s.pos[i]) - c.offset;
                if (dist < s.thickness) {
                    s.pos[i] += n * (s.thickness - dist);
                    if (c.friction > 0.0) {
                        const DVec3 tangential =
                            (s.pos[i] - s.prev[i]) -
                            n * ddot(s.pos[i] - s.prev[i], n);
                        s.prev[i] += tangential * std::min(1.0, c.friction);
                    }
                }
            }
        }
    }
}

void pbd_step(PbdSystem& s, double dt, int iterations) {
    for (size_t i = 0; i < s.pos.size(); ++i) {
        if (s.pinned[i]) {
            s.prev[i] = s.pos[i];
            s.vel[i] = {0, 0, 0};
            continue;
        }
        const DVec3 a =
            physics_accel(s.fields, s.gravity, s.pos[i], s.vel[i]);
        s.vel[i] = (s.vel[i] + a * dt) * (1.0 - s.damping);
        s.prev[i] = s.pos[i];
        s.pos[i] += s.vel[i] * dt;
    }
    for (int iter = 0; iter < iterations; ++iter) {
        // Alternate the Gauss-Seidel sweep direction: a fixed
        // order biases the sheet toward one side, which is enough
        // to walk a draped cloth off a sphere it should rest on.
        const bool reverse = (iter % 2) == 1;
        for (size_t ci = 0; ci < s.constraints.size(); ++ci) {
            const PbdConstraint& c =
                s.constraints[reverse ? s.constraints.size() - 1 - ci : ci];
            const bool pa = s.pinned[static_cast<size_t>(c.a)];
            const bool pb = s.pinned[static_cast<size_t>(c.b)];
            if (pa && pb) continue;
            DVec3& xa = s.pos[static_cast<size_t>(c.a)];
            DVec3& xb = s.pos[static_cast<size_t>(c.b)];
            const DVec3 delta = xb - xa;
            const double dist = dlen(delta);
            if (dist < 1e-12) continue;
            const double diff = (dist - c.rest) / dist * c.stiffness;
            if (!pa && !pb) {
                xa += delta * (0.5 * diff);
                xb -= delta * (0.5 * diff);
            } else if (pa) {
                xb -= delta * diff;
            } else {
                xa += delta * diff;
            }
        }
        if (!s.faces.empty() && s.volume_stiffness > 0.0) {
            // Volume constraint C = V - V_target. Gradient at a
            // vertex is (1/3) sum of incident face area-vectors;
            // the projection is lambda = -C / sum |grad|^2 over
            // free vertices, scaled by the stiffness fraction.
            const double volume = mesh_signed_volume(s.pos, s.faces);
            const double cval = volume - s.target_volume;
            if (std::abs(cval) > 1e-12) {
                std::vector<DVec3> grad(s.pos.size(), DVec3{0, 0, 0});
                for (const auto& face : s.faces) {
                    if (face.size() < 3) continue;
                    for (size_t k = 1; k + 1 < face.size(); ++k) {
                        const uint32_t i0 = face[0], i1 = face[k],
                                       i2 = face[k + 1];
                        const DVec3 p0 = s.pos[i0], p1 = s.pos[i1],
                                    p2 = s.pos[i2];
                        grad[i0] += dcross(p1, p2) / 6.0;
                        grad[i1] += dcross(p2, p0) / 6.0;
                        grad[i2] += dcross(p0, p1) / 6.0;
                    }
                }
                double denom = 0.0;
                for (size_t i = 0; i < s.pos.size(); ++i)
                    if (!s.pinned[i]) denom += ddot(grad[i], grad[i]);
                if (denom > 1e-18) {
                    const double lambda =
                        -cval / denom * s.volume_stiffness;
                    for (size_t i = 0; i < s.pos.size(); ++i)
                        if (!s.pinned[i]) s.pos[i] += grad[i] * lambda;
                }
            }
        }
        pbd_collide(s);
    }
    for (size_t i = 0; i < s.pos.size(); ++i) {
        if (s.pinned[i]) continue;
        s.vel[i] = (s.pos[i] - s.prev[i]) / dt;
    }
    // Velocity-level collider friction: a particle resting on a
    // collider loses the friction fraction of its tangential
    // velocity and any inward normal velocity. Position-level
    // friction alone lets constraint motion re-inject tangential
    // velocity every step, and a draped cloth walks off its sphere.
    for (size_t i = 0; i < s.pos.size(); ++i) {
        if (s.pinned[i]) continue;
        for (const PhysCollider& c : s.colliders) {
            DVec3 n{0, 1, 0};
            double clearance = 0.0;
            if (c.kind == "sphere") {
                const DVec3 delta = s.pos[i] - c.center;
                const double dist = dlen(delta);
                n = dist > 1e-12 ? delta / dist : DVec3{0, 1, 0};
                clearance = dist - c.radius;
            } else {
                n = dnorm(c.normal);
                clearance = ddot(n, s.pos[i]) - c.offset;
            }
            if (clearance <= s.thickness + 1e-6) {
                const double vn = ddot(s.vel[i], n);
                if (vn < 0.0) s.vel[i] -= n * vn;
                const DVec3 tangential = s.vel[i] - n * ddot(s.vel[i], n);
                s.vel[i] -= tangential * std::min(1.0, c.friction);
            }
        }
    }
}

PbdResult pbd_finish(const PbdSystem& s, double volume_initial,
                     std::vector<std::vector<DVec3>> samples,
                     std::vector<int> sample_steps) {
    PbdResult out;
    out.positions = s.pos;
    out.samples = std::move(samples);
    out.sample_steps = std::move(sample_steps);
    out.constraints = static_cast<int>(s.constraints.size());
    double max_err = 0.0;
    for (const PbdConstraint& c : s.constraints) {
        if (c.rest <= 0.0) continue;
        const double dist =
            dlen(s.pos[static_cast<size_t>(c.b)] -
                 s.pos[static_cast<size_t>(c.a)]);
        max_err = std::max(max_err, std::abs(dist - c.rest) / c.rest);
    }
    out.max_constraint_error = max_err;
    double speed_sum = 0.0;
    int free_count = 0;
    out.bounds_min = s.pos.empty() ? DVec3{0, 0, 0} : s.pos[0];
    out.bounds_max = out.bounds_min;
    DVec3 centroid{0, 0, 0};
    for (size_t i = 0; i < s.pos.size(); ++i) {
        centroid += s.pos[i];
        out.bounds_min = {std::min(out.bounds_min.x, s.pos[i].x),
                          std::min(out.bounds_min.y, s.pos[i].y),
                          std::min(out.bounds_min.z, s.pos[i].z)};
        out.bounds_max = {std::max(out.bounds_max.x, s.pos[i].x),
                          std::max(out.bounds_max.y, s.pos[i].y),
                          std::max(out.bounds_max.z, s.pos[i].z)};
        if (!s.pinned[i]) {
            const double speed = dlen(s.vel[i]);
            speed_sum += speed;
            out.max_speed = std::max(out.max_speed, speed);
            ++free_count;
        }
    }
    if (!s.pos.empty())
        out.centroid = centroid / static_cast<double>(s.pos.size());
    out.mean_speed = free_count > 0 ? speed_sum / free_count : 0.0;
    double clearance = std::numeric_limits<double>::max();
    for (const DVec3& p : s.pos)
        for (const PhysCollider& c : s.colliders)
            clearance = std::min(clearance, collider_clearance(c, p));
    out.min_collider_clearance =
        clearance == std::numeric_limits<double>::max() ? 0.0 : clearance;
    out.volume_initial = volume_initial;
    out.volume_final =
        s.faces.empty() ? 0.0 : mesh_signed_volume(s.pos, s.faces);
    return out;
}

bool pbd_common_validate(double dt, int steps, int iterations, double damping,
                         const std::vector<ForceField>& fields,
                         const std::vector<PhysCollider>& colliders,
                         std::string& err) {
    if (!(dt > 0.0) || dt > 0.1) {
        err = "dt must be in (0, 0.1]";
        return false;
    }
    if (steps < 1 || steps > 200000) {
        err = "steps must be in 1..200000";
        return false;
    }
    if (iterations < 1 || iterations > 200) {
        err = "iterations must be in 1..200";
        return false;
    }
    if (damping < 0.0 || damping >= 1.0) {
        err = "damping must be in [0, 1)";
        return false;
    }
    for (const ForceField& f : fields)
        if (!force_field_validate(f, err)) return false;
    for (const PhysCollider& c : colliders) {
        if (c.kind != "plane" && c.kind != "sphere") {
            err = "collider kind must be plane or sphere";
            return false;
        }
        if (c.kind == "plane" && dlen(c.normal) < 1e-12) {
            err = "plane collider normal must be non-zero";
            return false;
        }
        if (c.kind == "sphere" && !(c.radius > 0.0)) {
            err = "sphere collider radius must be positive";
            return false;
        }
    }
    return true;
}

}  // namespace

double mesh_signed_volume(const std::vector<DVec3>& positions,
                          const std::vector<std::vector<uint32_t>>& faces) {
    double volume = 0.0;
    for (const auto& face : faces) {
        if (face.size() < 3) continue;
        for (size_t k = 1; k + 1 < face.size(); ++k) {
            const DVec3 p0 = positions[face[0]];
            const DVec3 p1 = positions[face[k]];
            const DVec3 p2 = positions[face[k + 1]];
            volume += ddot(p0, dcross(p1, p2)) / 6.0;
        }
    }
    return volume;
}

bool cloth_validate(const ClothSpec& spec, std::string& err) {
    if (spec.nx < 2 || spec.ny < 2 || spec.nx > 128 || spec.ny > 128) {
        err = "cloth nx and ny must be in 2..128";
        return false;
    }
    if (!(spec.spacing > 0.0)) {
        err = "cloth spacing must be positive";
        return false;
    }
    if (dlen(spec.axis_u) < 1e-12 || dlen(spec.axis_v) < 1e-12) {
        err = "cloth axes must be non-zero";
        return false;
    }
    if (static_cast<double>(spec.steps) * spec.nx * spec.ny > 20000000.0) {
        err = "cloth steps*particles exceeds the 20,000,000 budget";
        return false;
    }
    const int count = spec.nx * spec.ny;
    for (int pin : spec.pins)
        if (pin < 0 || pin >= count) {
            err = "cloth pin index out of range";
            return false;
        }
    return pbd_common_validate(spec.dt, spec.steps, spec.iterations,
                               spec.damping, spec.fields, spec.colliders,
                               err);
}

bool cloth_simulate(const ClothSpec& spec, PbdResult& out, std::string& err) {
    if (!cloth_validate(spec, err)) return false;
    PbdSystem s;
    const DVec3 u = dnorm(spec.axis_u);
    const DVec3 v = dnorm(spec.axis_v);
    s.pos.reserve(static_cast<size_t>(spec.nx * spec.ny));
    for (int j = 0; j < spec.ny; ++j)
        for (int i = 0; i < spec.nx; ++i)
            s.pos.push_back(spec.origin + u * (i * spec.spacing) +
                            v * (j * spec.spacing));
    s.prev = s.pos;
    s.vel.assign(s.pos.size(), DVec3{0, 0, 0});
    s.pinned.assign(s.pos.size(), 0);
    for (int pin : spec.pins) s.pinned[static_cast<size_t>(pin)] = 1;
    auto idx = [&](int i, int j) { return j * spec.nx + i; };
    auto add = [&](int a, int b, double stiffness) {
        const double rest =
            dlen(s.pos[static_cast<size_t>(b)] - s.pos[static_cast<size_t>(a)]);
        s.constraints.push_back({a, b, rest, stiffness});
    };
    for (int j = 0; j < spec.ny; ++j) {
        for (int i = 0; i < spec.nx; ++i) {
            if (i + 1 < spec.nx) add(idx(i, j), idx(i + 1, j), 1.0);
            if (j + 1 < spec.ny) add(idx(i, j), idx(i, j + 1), 1.0);
            if (i + 1 < spec.nx && j + 1 < spec.ny) {
                add(idx(i, j), idx(i + 1, j + 1), 1.0);      // shear
                add(idx(i + 1, j), idx(i, j + 1), 1.0);      // shear
            }
            if (i + 2 < spec.nx) add(idx(i, j), idx(i + 2, j), 0.5);  // bend
            if (j + 2 < spec.ny) add(idx(i, j), idx(i, j + 2), 0.5);  // bend
        }
    }
    s.colliders = spec.colliders;
    s.fields = spec.fields;
    s.gravity = spec.gravity;
    s.damping = spec.damping;
    s.thickness = spec.thickness;
    std::vector<std::vector<DVec3>> samples;
    std::vector<int> sample_steps;
    if (spec.sample_every > 0) {
        samples.push_back(s.pos);
        sample_steps.push_back(0);
    }
    for (int step = 1; step <= spec.steps; ++step) {
        pbd_step(s, spec.dt, spec.iterations);
        if (spec.sample_every > 0 &&
            (step % spec.sample_every == 0 || step == spec.steps)) {
            samples.push_back(s.pos);
            sample_steps.push_back(step);
        }
    }
    out = pbd_finish(s, 0.0, std::move(samples), std::move(sample_steps));
    return true;
}

bool soft_validate(const SoftSpec& spec, std::string& err) {
    if (spec.positions.size() < 4 || spec.faces.empty()) {
        err = "soft body needs a closed mesh (positions and faces)";
        return false;
    }
    if (spec.positions.size() > 20000) {
        err = "soft body is capped at 20000 vertices";
        return false;
    }
    if (static_cast<double>(spec.steps) *
            static_cast<double>(spec.positions.size()) >
        20000000.0) {
        err = "soft steps*vertices exceeds the 20,000,000 budget";
        return false;
    }
    for (const DVec3& p : spec.positions)
        if (!finite_v(p)) {
            err = "soft body has a non-finite vertex";
            return false;
        }
    for (const auto& face : spec.faces) {
        if (face.size() < 3) {
            err = "soft body face has fewer than 3 vertices";
            return false;
        }
        for (uint32_t vi : face)
            if (vi >= spec.positions.size()) {
                err = "soft body face index out of range";
                return false;
            }
    }
    for (int pin : spec.pins)
        if (pin < 0 || pin >= static_cast<int>(spec.positions.size())) {
            err = "soft body pin index out of range";
            return false;
        }
    if (spec.pressure <= -1.0 || !finite_d(spec.pressure)) {
        err = "pressure must be > -1 (target volume stays positive)";
        return false;
    }
    if (spec.volume_stiffness < 0.0 || spec.volume_stiffness > 1.0 ||
        spec.edge_stiffness < 0.0 || spec.edge_stiffness > 1.0) {
        err = "volume_stiffness and edge_stiffness must be in [0, 1]";
        return false;
    }
    const double volume = mesh_signed_volume(spec.positions, spec.faces);
    if (std::abs(volume) < 1e-12) {
        err = "soft body mesh encloses no volume (not a closed solid)";
        return false;
    }
    return pbd_common_validate(spec.dt, spec.steps, spec.iterations,
                               spec.damping, spec.fields, spec.colliders,
                               err);
}

bool soft_simulate(const SoftSpec& spec, PbdResult& out, std::string& err) {
    if (!soft_validate(spec, err)) return false;
    PbdSystem s;
    s.pos = spec.positions;
    s.prev = s.pos;
    s.vel.assign(s.pos.size(), DVec3{0, 0, 0});
    s.pinned.assign(s.pos.size(), 0);
    for (int pin : spec.pins) s.pinned[static_cast<size_t>(pin)] = 1;
    std::set<std::pair<uint32_t, uint32_t>> edges;
    for (const auto& face : spec.faces) {
        for (size_t k = 0; k < face.size(); ++k) {
            const uint32_t a = face[k];
            const uint32_t b = face[(k + 1) % face.size()];
            if (a != b)
                edges.insert({std::min(a, b), std::max(a, b)});
        }
    }
    for (const auto& e : edges) {
        const double rest = dlen(s.pos[e.second] - s.pos[e.first]);
        if (rest > 0.0)
            s.constraints.push_back({static_cast<int>(e.first),
                                     static_cast<int>(e.second), rest,
                                     spec.edge_stiffness});
    }
    s.faces = spec.faces;
    const double volume0 = mesh_signed_volume(s.pos, s.faces);
    s.target_volume = volume0 * (1.0 + spec.pressure);
    s.volume_stiffness = spec.volume_stiffness;
    s.colliders = spec.colliders;
    s.fields = spec.fields;
    s.gravity = spec.gravity;
    s.damping = spec.damping;
    s.thickness = spec.thickness;
    std::vector<std::vector<DVec3>> samples;
    std::vector<int> sample_steps;
    if (spec.sample_every > 0) {
        samples.push_back(s.pos);
        sample_steps.push_back(0);
    }
    for (int step = 1; step <= spec.steps; ++step) {
        pbd_step(s, spec.dt, spec.iterations);
        if (spec.sample_every > 0 &&
            (step % spec.sample_every == 0 || step == spec.steps)) {
            samples.push_back(s.pos);
            sample_steps.push_back(step);
        }
    }
    out = pbd_finish(s, volume0, std::move(samples), std::move(sample_steps));
    return true;
}

// ---------------------------------------------------------------------------
// Particles
// ---------------------------------------------------------------------------

namespace {

struct SplitMix64 {
    uint64_t state;
    explicit SplitMix64(uint64_t seed) : state(seed) {}
    uint64_t next() {
        uint64_t z = (state += 0x9e3779b97f4a7c15ULL);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
        return z ^ (z >> 31);
    }
    double uniform() {  // [0, 1)
        return static_cast<double>(next() >> 11) *
               (1.0 / 9007199254740992.0);
    }
};

struct Particle {
    DVec3 pos{0, 0, 0};
    DVec3 vel{0, 0, 0};
    double age = 0.0;
    double lifetime = 1.0;
    bool alive = true;
};

}  // namespace

bool particles_validate(const ParticleSpec& spec, std::string& err) {
    if (!(spec.dt > 0.0) || spec.dt > 0.1) {
        err = "dt must be in (0, 0.1]";
        return false;
    }
    if (spec.steps < 1 || spec.steps > 200000) {
        err = "steps must be in 1..200000";
        return false;
    }
    if (dlen(spec.direction) < 1e-12) {
        err = "emitter direction must be non-zero";
        return false;
    }
    if (spec.rate < 0.0 || spec.burst < 0 || spec.speed < 0.0) {
        err = "rate, burst and speed must be >= 0";
        return false;
    }
    if (!(spec.lifetime > 0.0)) {
        err = "lifetime must be positive";
        return false;
    }
    if (spec.spread_deg < 0.0 || spec.spread_deg > 180.0 ||
        spec.speed_spread < 0.0 || spec.speed_spread > 1.0 ||
        spec.lifetime_spread < 0.0 || spec.lifetime_spread > 1.0) {
        err = "spread_deg must be in [0,180], spreads in [0,1]";
        return false;
    }
    if (spec.max_particles < 1 || spec.max_particles > 100000) {
        err = "max_particles must be in 1..100000";
        return false;
    }
    const double expected =
        spec.burst + spec.rate * spec.dt * spec.steps;
    if (expected > spec.max_particles) {
        err = "emitter would exceed max_particles (" +
              std::to_string(spec.max_particles) +
              "); raise max_particles or lower rate/steps";
        return false;
    }
    if (static_cast<double>(spec.steps) * std::max(1.0, expected) >
        50000000.0) {
        err = "particle steps*count exceeds the 50,000,000 budget";
        return false;
    }
    if (spec.restitution < 0.0 || spec.restitution > 1.0 ||
        spec.friction < 0.0 || spec.drag < 0.0) {
        err = "restitution must be in [0,1], friction and drag >= 0";
        return false;
    }
    for (const ForceField& f : spec.fields)
        if (!force_field_validate(f, err)) return false;
    for (const PhysPlane& p : spec.planes)
        if (dlen(p.normal) < 1e-12) {
            err = "a bounce plane has a zero normal";
            return false;
        }
    return true;
}

bool particles_simulate(const ParticleSpec& spec, ParticleResult& out,
                        std::string& err) {
    if (!particles_validate(spec, err)) return false;
    SplitMix64 rng(spec.seed);
    const DVec3 dir = dnorm(spec.direction);
    // Orthonormal basis around the emission direction.
    const DVec3 helper =
        std::abs(dir.y) < 0.9 ? DVec3{0, 1, 0} : DVec3{1, 0, 0};
    const DVec3 tangent = dnorm(dcross(helper, dir));
    const DVec3 bitangent = dcross(dir, tangent);
    const double cos_spread = std::cos(spec.spread_deg * kPi / 180.0);

    std::vector<Particle> particles;
    auto emit = [&](int count) {
        for (int i = 0; i < count; ++i) {
            Particle p;
            p.pos = spec.origin;
            // Uniform direction in the cone: cos(theta) uniform in
            // [cos(spread), 1], azimuth uniform.
            const double cos_theta =
                1.0 - rng.uniform() * (1.0 - cos_spread);
            const double sin_theta =
                std::sqrt(std::max(0.0, 1.0 - cos_theta * cos_theta));
            const double phi = rng.uniform() * 2.0 * kPi;
            const DVec3 d = dir * cos_theta +
                            (tangent * std::cos(phi) +
                             bitangent * std::sin(phi)) *
                                sin_theta;
            const double speed_factor =
                1.0 + (rng.uniform() * 2.0 - 1.0) * spec.speed_spread;
            p.vel = d * (spec.speed * speed_factor);
            const double life_factor =
                1.0 + (rng.uniform() * 2.0 - 1.0) * spec.lifetime_spread;
            p.lifetime = spec.lifetime * life_factor;
            particles.push_back(p);
        }
    };

    out = ParticleResult{};
    emit(spec.burst);
    double accumulator = 0.0;
    auto record_alive = [&](int step) {
        if (spec.sample_every <= 0) return;
        if (step % spec.sample_every != 0 && step != spec.steps) return;
        int alive = 0;
        for (const Particle& p : particles)
            if (p.alive) ++alive;
        out.alive_samples.push_back({step, alive});
    };
    auto record_history = [&](int step) {
        if (!spec.record_history) return;
        const int every = spec.sample_every > 0 ? spec.sample_every : 1;
        if (step % every != 0 && step != spec.steps) return;
        out.history_steps.push_back(step);
        // History rows are per particle; particles emitted later
        // get backfilled rows marked not-alive at their origin.
        if (out.history.size() < particles.size()) {
            const size_t prior_samples = out.history_steps.size() - 1;
            while (out.history.size() < particles.size()) {
                out.history.push_back(
                    std::vector<DVec3>(prior_samples, spec.origin));
                out.history_alive.push_back(
                    std::vector<char>(prior_samples, 0));
            }
        }
        for (size_t i = 0; i < particles.size(); ++i) {
            out.history[i].push_back(particles[i].pos);
            out.history_alive[i].push_back(particles[i].alive ? 1 : 0);
        }
    };
    record_alive(0);
    record_history(0);

    for (int step = 1; step <= spec.steps; ++step) {
        accumulator += spec.rate * spec.dt;
        const int to_emit = static_cast<int>(std::floor(accumulator));
        accumulator -= to_emit;
        if (to_emit > 0) emit(to_emit);
        for (Particle& p : particles) {
            if (!p.alive) continue;
            p.age += spec.dt;
            if (p.age >= p.lifetime) {
                p.alive = false;
                continue;
            }
            DVec3 a = physics_accel(spec.fields, spec.gravity, p.pos, p.vel);
            a -= p.vel * spec.drag;
            p.pos += p.vel * spec.dt + a * (0.5 * spec.dt * spec.dt);
            const DVec3 v_pred = p.vel + a * spec.dt;
            DVec3 a1 =
                physics_accel(spec.fields, spec.gravity, p.pos, v_pred);
            a1 -= v_pred * spec.drag;
            p.vel += (a + a1) * (0.5 * spec.dt);
            for (const PhysPlane& plane : spec.planes) {
                const DVec3 n = dnorm(plane.normal);
                const double dist = ddot(n, p.pos) - plane.offset;
                if (dist < 0.0) {
                    p.pos -= n * dist;
                    const double vn = ddot(p.vel, n);
                    if (vn < 0.0) {
                        const double rest =
                            spec.restitution * plane.restitution;
                        p.vel -= n * ((1.0 + rest) * vn);
                        const DVec3 tangential =
                            p.vel - n * ddot(p.vel, n);
                        const double mu =
                            std::sqrt(std::max(0.0, spec.friction *
                                                        plane.friction));
                        p.vel -= tangential * std::min(1.0, mu);
                    }
                }
            }
        }
        record_alive(step);
        record_history(step);
    }

    out.emitted = static_cast<int>(particles.size());
    DVec3 mean{0, 0, 0};
    bool first = true;
    uint64_t hash = 1469598103934665603ULL;
    auto mix = [&](uint64_t v) {
        hash ^= v;
        hash *= 1099511628211ULL;
    };
    for (const Particle& p : particles) {
        if (!p.alive) {
            ++out.dead;
            continue;
        }
        ++out.alive;
        out.positions.push_back(p.pos);
        out.velocities.push_back(p.vel);
        mean += p.pos;
        if (first) {
            out.bounds_min = p.pos;
            out.bounds_max = p.pos;
            first = false;
        } else {
            out.bounds_min = {std::min(out.bounds_min.x, p.pos.x),
                              std::min(out.bounds_min.y, p.pos.y),
                              std::min(out.bounds_min.z, p.pos.z)};
            out.bounds_max = {std::max(out.bounds_max.x, p.pos.x),
                              std::max(out.bounds_max.y, p.pos.y),
                              std::max(out.bounds_max.z, p.pos.z)};
        }
        mix(static_cast<uint64_t>(
            std::llround(p.pos.x * 1000000.0) + 0x9e3779b97f4a7c15ULL));
        mix(static_cast<uint64_t>(
            std::llround(p.pos.y * 1000000.0) + 0x9e3779b97f4a7c15ULL));
        mix(static_cast<uint64_t>(
            std::llround(p.pos.z * 1000000.0) + 0x9e3779b97f4a7c15ULL));
    }
    if (out.alive > 0) out.mean_position = mean / out.alive;
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%016llx",
                  static_cast<unsigned long long>(hash));
    out.hash = buf;
    return true;
}

}  // namespace kiln
