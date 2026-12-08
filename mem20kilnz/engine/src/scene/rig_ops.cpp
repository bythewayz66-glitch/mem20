#include "../scene/scene.hpp"

#include <algorithm>
#include <cmath>
#include <map>

namespace kiln {
namespace {

/// Rotation matrix for a right-handed rotation of `ang` radians about `axis`.
Mat4 axis_angle(Vec3 axis, float ang) {
    axis = normalize(axis);
    const float c = std::cos(ang), s = std::sin(ang), t = 1.0f - c;
    const float x = axis.x, y = axis.y, z = axis.z;
    Mat4 m = Mat4::identity();
    m.at(0, 0) = t * x * x + c;
    m.at(0, 1) = t * x * y - s * z;
    m.at(0, 2) = t * x * z + s * y;
    m.at(1, 0) = t * x * y + s * z;
    m.at(1, 1) = t * y * y + c;
    m.at(1, 2) = t * y * z - s * x;
    m.at(2, 0) = t * x * z - s * y;
    m.at(2, 1) = t * y * z + s * x;
    m.at(2, 2) = t * z * z + c;
    return m;
}

/// First bone child of `bone`, or -1. The child a two-bone solve is aiming
/// through is the one that matters, not an arbitrary sibling.
int first_bone_child(const Scene& s, int bone) {
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i)
        if (s.nodes[static_cast<size_t>(i)].parent == bone &&
            s.nodes[static_cast<size_t>(i)].type == NodeType::Bone)
            return i;
    return -1;
}

// Pose a bone so the direction to its child points along `world_dir`,
// expressed as the pose delta that the bone's own rest rotation already
// implies.
//
// The direction is the child bone's offset in this bone's local frame —
// NOT a fixed axis. The old code aimed the bone's local +X at the target,
// which is only the child direction for the arm chains (UpperArm's child
// sits at +X). A leg's child sits at -Y and the spine's at +Y, so aiming
// +X at a leg target rotated the leg 90 degrees off and the foot landed
// near the hip instead of the target (measured Dec 8, 2026: ik to the
// foot's own rest position put it at (-0.02, 0.851, -0.771)). A bone
// with no child falls back to +X.
//
// The rotation applied is the smallest one that takes the current child
// direction onto `world_dir`, so the twist is preserved as much as
// possible. The bone's local matrix is rest * pose, and the parent world
// already includes every ancestor's pose. Inverting the parent's world
// and the bone's own rest rotation leaves exactly the delta to store.
bool aim_bone(Scene& s, int bone, Vec3 world_dir, int child) {
    if (bone < 0 || bone >= static_cast<int>(s.nodes.size())) return false;
    if (length(world_dir) < 1e-9f) return false;
    const Node& n = s.nodes[static_cast<size_t>(bone)];
    Vec3 local_dir{1, 0, 0};
    if (child >= 0 && child < static_cast<int>(s.nodes.size())) {
        Vec3 off = s.nodes[static_cast<size_t>(child)].translation;
        if (length(off) > 1e-9f) local_dir = normalize(off);
    }
    Mat4 W = s.world_matrix(bone);
    Mat4 R_cur = mat_rotation_part(W);
    Vec3 cur_fwd = mat_column(R_cur, 0) * local_dir.x +
                   mat_column(R_cur, 1) * local_dir.y +
                   mat_column(R_cur, 2) * local_dir.z;
    Vec3 want = normalize(world_dir);
    Vec3 axis = cross(cur_fwd, want);
    float slen = length(axis);
    float c = dot(cur_fwd, want);
    Mat4 R_new = R_cur;
    if (slen > 1e-6f) {
        R_new = mul(axis_angle(axis / slen, std::atan2(slen, c)), R_cur);
    } else if (c < 0.0f) {
        Vec3 alt{1, 0, 0};
        if (std::fabs(dot(cur_fwd, alt)) > 0.9f) alt = Vec3{0, 1, 0};
        R_new = mul(axis_angle(normalize(cross(cur_fwd, alt)), 3.14159265f), R_cur);
    } else {
        return true;  // already pointing at the target
    }
    int parent = n.parent;
    Mat4 P = parent >= 0 && parent != bone ? s.world_matrix(parent) : Mat4::identity();
    Mat4 L_new = mul(invert_affine(P), R_new);
    Mat4 R_rest_local = mat_rotation_part(trs(n.translation, n.rotation_deg, n.scale));
    Mat4 R_pose = mul(invert_affine(R_rest_local), mat_rotation_part(L_new));
    s.nodes[static_cast<size_t>(bone)].pose_rot = mat_to_euler_xyz(R_pose);
    return true;
}

/// Solve a bone's pose_loc / pose_rot so its world matrix equals `desired`.
/// `weight` blends from the current pose (0) to the solved pose (1).
void set_bone_world(Scene& s, int bone, const Mat4& desired, float weight) {
    if (bone < 0 || bone >= static_cast<int>(s.nodes.size())) return;
    Node& n = s.nodes[static_cast<size_t>(bone)];
    int parent = n.parent;
    Mat4 P = parent >= 0 && parent != bone ? s.world_matrix(parent) : Mat4::identity();
    Mat4 L = mul(invert_affine(P), desired);
    Vec3 loc_t{ L.at(0, 3), L.at(1, 3), L.at(2, 3) };
    Mat4 R_rest = mat_rotation_part(trs(n.translation, n.rotation_deg, n.scale));
    Mat4 R_pose = mul(invert_affine(R_rest), mat_rotation_part(L));
    Vec3 pose_loc = transform_point(invert_affine(R_rest), loc_t - n.translation);
    Vec3 pose_rot = mat_to_euler_xyz(R_pose);
    if (weight >= 1.0f) {
        n.pose_loc = pose_loc;
        n.pose_rot = pose_rot;
    } else if (weight > 0.0f) {
        n.pose_loc = n.pose_loc + (pose_loc - n.pose_loc) * weight;
        n.pose_rot = n.pose_rot + (pose_rot - n.pose_rot) * weight;
    }
}

Vec3 bone_world_origin(const Scene& s, int bone) {
    return transform_point(s.world_matrix(bone), {0, 0, 0});
}

bool is_ik_tip(const Scene& s, int bone) {
    if (bone < 0 || bone >= static_cast<int>(s.nodes.size())) return false;
    const std::string& n = s.nodes[static_cast<size_t>(bone)].name;
    if (n.rfind("Hand.", 0) != 0 && n.rfind("Foot.", 0) != 0) return false;
    int mid = s.nodes[static_cast<size_t>(bone)].parent;
    if (mid < 0) return false;
    int root = s.nodes[static_cast<size_t>(mid)].parent;
    return root >= 0 && s.nodes[static_cast<size_t>(root)].type == NodeType::Bone;
}

}  // namespace

int apply_constraints(Scene& s, int* skipped_out) {
    int applied = 0, skipped = 0;
    for (const Constraint& c : s.constraints) {
        int target = s.find_node(c.target);
        int source = s.find_node(c.source);
        if (target < 0 || source < 0 ||
            s.nodes[static_cast<size_t>(target)].type != NodeType::Bone) {
            ++skipped;
            continue;
        }
        float w = std::max(0.0f, std::min(1.0f, c.weight));
        Mat4 SW = s.world_matrix(source);
        if (c.type == ConstraintType::Aim) {
            Vec3 from = bone_world_origin(s, target);
            Vec3 to = bone_world_origin(s, source);
            Vec3 dir = to - from;
            if (length(dir) < 1e-9f) { ++skipped; continue; }
            Vec3 before = s.nodes[static_cast<size_t>(target)].pose_rot;
            if (!aim_bone(s, target, normalize(dir), first_bone_child(s, target))) {
                ++skipped;
                continue;
            }
            if (w < 1.0f) {
                Vec3 after = s.nodes[static_cast<size_t>(target)].pose_rot;
                s.nodes[static_cast<size_t>(target)].pose_rot = before + (after - before) * w;
            }
            ++applied;
            continue;
        }
        // Parent / Point / Orient all solve through the bone's world matrix.
        Mat4 cur = s.world_matrix(target);
        Mat4 desired = cur;
        if (c.type == ConstraintType::Parent) {
            desired = SW;
        } else if (c.type == ConstraintType::Point) {
            desired.at(0, 3) = SW.at(0, 3);
            desired.at(1, 3) = SW.at(1, 3);
            desired.at(2, 3) = SW.at(2, 3);
        } else {  // Orient: keep our translation, take the source rotation.
            Mat4 R = mat_rotation_part(SW);
            for (int r = 0; r < 3; ++r)
                for (int col = 0; col < 3; ++col) desired.at(r, col) = R.at(r, col);
        }
        set_bone_world(s, target, desired, w);
        ++applied;
    }
    if (skipped_out) *skipped_out = skipped;
    return applied;
}

int build_control_rig(Scene& s, const std::string& mode) {
    const bool fk = mode == "fk" || mode == "both";
    const bool ik = mode == "ik" || mode == "both";
    if (!fk && !ik) return -1;
    int created = 0;
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i) {
        if (s.nodes[static_cast<size_t>(i)].type != NodeType::Bone) continue;
        const std::string& bn = s.nodes[static_cast<size_t>(i)].name;
        bool want = fk;
        if (ik && (bn == "Hips" || bn == "Head" || bn.rfind("Hand.", 0) == 0 ||
                   bn.rfind("Foot.", 0) == 0 || bn.rfind("WingTip.", 0) == 0 ||
                   bn == "TailTip"))
            want = true;
        if (!want) continue;
        const std::string cn = "CTRL_" + bn;
        if (s.find_node(cn) >= 0) continue;
        Node c;
        c.type = NodeType::Empty;
        c.name = cn;
        c.translation = bone_world_origin(s, i);
        c.rotation_deg = mat_to_euler_xyz(mat_rotation_part(s.world_matrix(i)));
        c.parent = -1;
        s.add_node(std::move(c));
        ++created;
    }
    return created;
}

bool drive_control(Scene& s, const std::string& control, Vec3 translation,
                   bool has_translation, Vec3 rotation_deg, bool has_rotation) {
    int ci = s.find_node(control);
    if (ci < 0) return false;
    const std::string& cn = s.nodes[static_cast<size_t>(ci)].name;
    if (cn.rfind("CTRL_", 0) != 0) return false;
    const std::string bone_name = cn.substr(5);
    int bone = s.find_node(bone_name);
    if (bone < 0 || s.nodes[static_cast<size_t>(bone)].type != NodeType::Bone)
        return false;
    if (has_translation) s.nodes[static_cast<size_t>(ci)].translation = translation;
    if (has_rotation) s.nodes[static_cast<size_t>(ci)].rotation_deg = rotation_deg;
    if (is_ik_tip(s, bone)) {
        if (!has_translation) return false;
        // An IK tip follows the control's position; its rotation is left
        // alone, because two-bone IK solves position, not orientation.
        return ik_two_bone(s, bone, translation);
    }
    Mat4 desired = s.world_matrix(bone);
    if (has_translation) {
        desired.at(0, 3) = translation.x;
        desired.at(1, 3) = translation.y;
        desired.at(2, 3) = translation.z;
    }
    if (has_rotation) {
        Mat4 R = mat_rotation_part(trs({0, 0, 0}, rotation_deg, {1, 1, 1}));
        for (int r = 0; r < 3; ++r)
            for (int col = 0; col < 3; ++col) desired.at(r, col) = R.at(r, col);
    }
    set_bone_world(s, bone, desired, 1.0f);
    return true;
}

bool foot_plant(Scene& s, const std::string& target, float ground, float* residual_out) {
    std::vector<int> feet;
    if (target == "feet" || target == "all") {
        for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i)
            if (s.nodes[static_cast<size_t>(i)].type == NodeType::Bone &&
                s.nodes[static_cast<size_t>(i)].name.rfind("Foot.", 0) == 0)
                feet.push_back(i);
    } else {
        int i = s.find_node(target);
        if (i >= 0 && s.nodes[static_cast<size_t>(i)].type == NodeType::Bone)
            feet.push_back(i);
    }
    if (feet.empty()) return false;
    float worst = 0.0f;
    for (int f : feet) {
        if (!is_ik_tip(s, f)) return false;
        Vec3 p = bone_world_origin(s, f);
        if (!ik_two_bone(s, f, Vec3{p.x, ground, p.z})) return false;
        float res = std::fabs(bone_world_origin(s, f).y - ground);
        worst = std::max(worst, res);
    }
    if (residual_out) *residual_out = worst;
    return worst <= 0.01f;
}

bool ik_two_bone(Scene& s, int tip, Vec3 target_world) {
    if (tip < 0 || tip >= static_cast<int>(s.nodes.size())) return false;
    if (s.nodes[static_cast<size_t>(tip)].type != NodeType::Bone) return false;
    int mid = s.nodes[static_cast<size_t>(tip)].parent;
    if (mid < 0 || mid >= static_cast<int>(s.nodes.size())) return false;
    if (s.nodes[static_cast<size_t>(mid)].type != NodeType::Bone) return false;
    int root = s.nodes[static_cast<size_t>(mid)].parent;
    if (root < 0 || root >= static_cast<int>(s.nodes.size())) return false;
    if (s.nodes[static_cast<size_t>(root)].type != NodeType::Bone) return false;

    Vec3 p_root = transform_point(s.world_matrix(root), {0, 0, 0});
    Vec3 p_mid = transform_point(s.world_matrix(mid), {0, 0, 0});
    Vec3 p_tip = transform_point(s.world_matrix(tip), {0, 0, 0});

    Vec3 u = p_mid - p_root;
    Vec3 v = p_tip - p_mid;
    float L1 = length(u), L2 = length(v);
    if (L1 < 1e-6f || L2 < 1e-6f) return false;

    Vec3 to_target = target_world - p_root;
    float d = length(to_target);
    const float kEps = 1e-4f;
    float dmin = std::abs(L1 - L2) + kEps;
    float dmax = L1 + L2 - kEps;
    if (d < dmin) d = dmin;
    if (d > dmax) d = dmax;
    if (dmax <= dmin) return false;

    float cos_a1 = (L1 * L1 + d * d - L2 * L2) / (2.0f * L1 * d);
    float a1 = std::acos(std::max(-1.0f, std::min(1.0f, cos_a1)));

    // The new root direction must sit at angle a1 from the root->target
    // line, in the bend plane, on the same side as the current mid. The
    // old code rotated the current segment direction by a1, which puts
    // the new direction at a1 from the OLD direction instead of from the
    // target line — it only worked when the two angles nearly coincided
    // (a nearly straight leg aimed at its own rest position), and missed
    // by 0.15-0.53 elsewhere (measured Dec 8, 2026). Rotating the current
    // direction toward the target by (theta - a1), where theta is the
    // angle between the current direction and the target line, lands it
    // exactly at a1 from the target line.
    Vec3 u_norm = normalize(u);
    Vec3 t_norm = normalize(to_target);
    float theta = std::acos(std::max(-1.0f, std::min(1.0f, dot(u_norm, t_norm))));
    Vec3 axis = cross(u_norm, t_norm);
    if (length(axis) < 0.05f) {
        // Target lies along the leg, so the bend plane is undefined by
        // the target: keep the current bend side if the chain is bent,
        // otherwise bend toward world +Z (forward for a character
        // facing +Z).
        axis = cross(u_norm, normalize(v));
        if (length(axis) < 1e-3f) {
            Vec3 alt{0, 0, 1};
            if (std::abs(dot(u_norm, alt)) > 0.9f) alt = Vec3{0, 1, 0};
            axis = cross(u_norm, alt);
        }
    }
    axis = normalize(axis);
    Vec3 new_dir = rotate_around(u_norm, Vec3{0, 0, 0}, axis, theta - a1);
    if (length(new_dir) < 1e-9f) return false;
    new_dir = normalize(new_dir);

    if (!aim_bone(s, root, new_dir, mid)) return false;

    Vec3 p_mid_new = p_root + new_dir * L1;
    Vec3 want_mid_to_tip = target_world - p_mid_new;
    if (length(want_mid_to_tip) < 1e-6f) {
        Vec3 alt{0, 0, 1};
        if (std::abs(dot(new_dir, alt)) > 0.9f) alt = Vec3{0, 1, 0};
        want_mid_to_tip = cross(new_dir, alt);
    }
    return aim_bone(s, mid, normalize(want_mid_to_tip), tip);
}

}  // namespace kiln
