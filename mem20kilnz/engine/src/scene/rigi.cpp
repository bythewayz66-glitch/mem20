// Family I — Rigging and animation intelligence (P13 slice 9, v3.0).
//
// See rigi.hpp for the stated limits. The module works on the live
// Scene through the same public kernel functions the older rig ops use
// (add_bone, rig_biped, build_control_rig, ik_two_bone, foot_plant,
// weight_cleanup, rig_check, apply_frame, sample_clip, import_mocap);
// it adds measurement and synthesis on top, never a second rig model.

#include "rigi.hpp"

#include "../core/math.hpp"
#include "../io/assimp_io.hpp"
#include "scene.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <sstream>

namespace kiln {
namespace {

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------

std::string jstr(const nlohmann::json& j, const char* key, const std::string& def = "") {
    return j.contains(key) && j[key].is_string() ? j[key].get<std::string>() : def;
}

double jnum(const nlohmann::json& j, const char* key, double def) {
    return j.contains(key) && j[key].is_number() ? j[key].get<double>() : def;
}

bool jbool(const nlohmann::json& j, const char* key, bool def) {
    return j.contains(key) && j[key].is_boolean() ? j[key].get<bool>() : def;
}

Vec3 jvec3(const nlohmann::json& j, const char* key, Vec3 def = {}) {
    if (!j.contains(key) || !j[key].is_array() || j[key].size() < 3) return def;
    return {j[key][0].get<float>(), j[key][1].get<float>(), j[key][2].get<float>()};
}

std::string lower_str(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

RigiResult fail_result(const std::string& message) {
    RigiResult r;
    r.ok = false;
    r.message = message;
    return r;
}

RigiResult ok_result(const std::string& message, nlohmann::json data) {
    RigiResult r;
    r.ok = true;
    r.message = message;
    r.data = std::move(data);
    return r;
}

// ---------------------------------------------------------------------------
// Bone helpers
// ---------------------------------------------------------------------------

/// Bones in the subtree rooted at `root` (root itself first, BFS order),
// as node indices. A root that is not a bone still works: the walk
// follows bone children only.
std::vector<int> collect_bones(const Scene& s, int root) {
    std::vector<int> out;
    if (root < 0 || root >= static_cast<int>(s.nodes.size())) return out;
    std::vector<int> queue{root};
    std::set<int> seen;
    while (!queue.empty()) {
        const int i = queue.front();
        queue.erase(queue.begin());
        if (seen.count(i)) continue;
        seen.insert(i);
        if (s.nodes[static_cast<size_t>(i)].type == NodeType::Bone) out.push_back(i);
        for (int k = 0; k < static_cast<int>(s.nodes.size()); ++k)
            if (s.nodes[static_cast<size_t>(k)].parent == i) queue.push_back(k);
    }
    return out;
}

/// World-space origin of a node (translation column of its world matrix).
Vec3 world_pos(const Scene& s, int idx) {
    return mat_column(s.world_matrix(idx), 3);
}

/// Rest world-space origin (no pose applied).
Vec3 rest_pos(const Scene& s, int idx) {
    return mat_column(s.rest_matrix(idx), 3);
}

/// Bones under `root` whose name contains "foot" (case-insensitive).
std::vector<int> foot_bones(const Scene& s, int root) {
    std::vector<int> out;
    for (int i : collect_bones(s, root)) {
        const std::string n = lower_str(s.nodes[static_cast<size_t>(i)].name);
        if (n.find("foot") != std::string::npos) out.push_back(i);
    }
    return out;
}

/// Full pose snapshot: every node's transform and pose, plus the frame
/// and the active clip, so an analysis op can apply frames freely and
/// restore the scene exactly.
struct PoseSnapshot {
    int frame = 1;
    int active_clip = -1;
    std::vector<Vec3> translation, rotation_deg, scale, pose_rot, pose_loc;
};

PoseSnapshot snapshot_pose(const Scene& s) {
    PoseSnapshot snap;
    snap.frame = s.frame;
    snap.active_clip = s.active_clip;
    for (const Node& n : s.nodes) {
        snap.translation.push_back(n.translation);
        snap.rotation_deg.push_back(n.rotation_deg);
        snap.scale.push_back(n.scale);
        snap.pose_rot.push_back(n.pose_rot);
        snap.pose_loc.push_back(n.pose_loc);
    }
    return snap;
}

void restore_pose(Scene& s, const PoseSnapshot& snap) {
    s.frame = snap.frame;
    s.active_clip = snap.active_clip;
    for (size_t i = 0; i < s.nodes.size() && i < snap.translation.size(); ++i) {
        Node& n = s.nodes[i];
        n.translation = snap.translation[i];
        n.rotation_deg = snap.rotation_deg[i];
        n.scale = snap.scale[i];
        n.pose_rot = snap.pose_rot[i];
        n.pose_loc = snap.pose_loc[i];
    }
}

/// Zero every bone pose (rest pose) on the live scene.
void zero_pose(Scene& s) {
    for (auto& n : s.nodes)
        if (n.type == NodeType::Bone) {
            n.pose_rot = {0, 0, 0};
            n.pose_loc = {0, 0, 0};
        }
}

/// Pose-only snapshot: just the bone pose deltas, frame and active clip.
/// I03 (stance conversion) uses this one, because it rewrites node
/// translations as part of the conversion and a full snapshot restore
/// would silently undo that structural change.
struct PoseOnlySnapshot {
    int frame = 1;
    int active_clip = -1;
    std::vector<Vec3> pose_rot, pose_loc;
};

PoseOnlySnapshot snapshot_pose_only(const Scene& s) {
    PoseOnlySnapshot snap;
    snap.frame = s.frame;
    snap.active_clip = s.active_clip;
    for (const Node& n : s.nodes) {
        snap.pose_rot.push_back(n.pose_rot);
        snap.pose_loc.push_back(n.pose_loc);
    }
    return snap;
}

void restore_pose_only(Scene& s, const PoseOnlySnapshot& snap) {
    s.frame = snap.frame;
    s.active_clip = snap.active_clip;
    for (size_t i = 0; i < s.nodes.size() && i < snap.pose_rot.size(); ++i) {
        Node& n = s.nodes[i];
        n.pose_rot = snap.pose_rot[i];
        n.pose_loc = snap.pose_loc[i];
    }
}

/// Insert or replace one key on a clip track, keeping keys sorted.
void set_key(Clip& c, const std::string& node, Channel ch, int frame, Vec3 value,
             Interp interp = Interp::Linear) {
    Track* t = c.track_for(node, ch);
    if (!t) {
        Track nt;
        nt.node = node;
        nt.channel = ch;
        c.tracks.push_back(std::move(nt));
        t = &c.tracks.back();
    }
    for (auto& k : t->keys)
        if (k.frame == frame) {
            k.value = value;
            k.interp = interp;
            return;
        }
    t->keys.push_back(Keyframe{frame, value, interp, {0, 0, 0}, {0, 0, 0}});
    c.sort_keys();
}

/// Evaluate one track at a frame; 0 when the track does not exist.
Vec3 eval_track_or_zero(const Clip& c, const std::string& node, Channel ch, int frame) {
    const Track* t = c.track_for(node, ch);
    if (!t || t->keys.empty()) return {0, 0, 0};
    std::vector<std::pair<std::string, ClipSample>> samples;
    sample_clip(c, frame, samples);
    for (const auto& kv : samples) {
        if (kv.first != node) continue;
        if (ch == Channel::Location) return kv.second.location;
        if (ch == Channel::Rotation) return kv.second.rotation_deg;
        return kv.second.scale;
    }
    return {0, 0, 0};
}

/// Create a clip with a unique name; nullptr when the name is taken.
Clip* create_clip(Scene& s, const std::string& name, float fps) {
    if (s.clip_named(name)) return nullptr;
    Clip c;
    c.name = name;
    c.fps = fps;
    s.clips.push_back(std::move(c));
    s.active_clip = static_cast<int>(s.clips.size()) - 1;
    return &s.clips.back();
}

/// World rotation (orthonormal part) of a node, as a matrix.
Mat4 world_rot(const Scene& s, int idx) {
    return mat_rotation_part(s.world_matrix(idx));
}

/// Transpose of a rotation matrix = its inverse (bones use unit scale).
Mat4 rot_transpose(const Mat4& m) {
    Mat4 r = Mat4::identity();
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col) r.at(row, col) = m.at(col, row);
    return r;
}

/// Set a bone's pose rotation from a desired world rotation matrix:
/// pose = rest^-1 * parent_world^-1 * desired_world, converted to
/// XYZ Euler degrees. Bones carry unit scale, so the rotation parts
/// invert by transpose.
void set_bone_world_rot(Scene& s, int bone, const Mat4& desired_world_rot) {
    const Node& n = s.nodes[static_cast<size_t>(bone)];
    Mat4 parent_rot = Mat4::identity();
    if (n.parent >= 0) parent_rot = world_rot(s, n.parent);
    const Mat4 rest_rot = mat_rotation_part(trs({0, 0, 0}, n.rotation_deg, {1, 1, 1}));
    const Mat4 local = mul(mul(rot_transpose(rest_rot), rot_transpose(parent_rot)),
                           desired_world_rot);
    s.nodes[static_cast<size_t>(bone)].pose_rot = mat_to_euler_xyz(local);
}

/// Smallest rotation taking unit vector `from` onto unit vector `to`.
Mat4 rotation_between(Vec3 from, Vec3 to) {
    from = normalize(from);
    to = normalize(to);
    const float c = dot(from, to);
    const Vec3 axis = cross(from, to);
    const float slen = length(axis);
    if (slen < 1e-6f) {
        if (c < 0.0f) {
            Vec3 alt{1, 0, 0};
            if (std::fabs(dot(from, alt)) > 0.9f) alt = Vec3{0, 1, 0};
            const Vec3 a = normalize(cross(from, alt));
            const float ang = 3.14159265f;
            const float cc = std::cos(ang), ss = std::sin(ang), t = 1.0f - cc;
            Mat4 m = Mat4::identity();
            m.at(0, 0) = t * a.x * a.x + cc;
            m.at(0, 1) = t * a.x * a.y - ss * a.z;
            m.at(0, 2) = t * a.x * a.z + ss * a.y;
            m.at(1, 0) = t * a.y * a.x + ss * a.z;
            m.at(1, 1) = t * a.y * a.y + cc;
            m.at(1, 2) = t * a.y * a.z - ss * a.x;
            m.at(2, 0) = t * a.z * a.x - ss * a.y;
            m.at(2, 1) = t * a.z * a.y + ss * a.x;
            m.at(2, 2) = t * a.z * a.z + cc;
            return m;
        }
        return Mat4::identity();
    }
    const Vec3 a = axis / slen;
    const float ang = std::atan2(slen, c);
    const float cc = std::cos(ang), ss = std::sin(ang), t = 1.0f - cc;
    Mat4 m = Mat4::identity();
    m.at(0, 0) = t * a.x * a.x + cc;
    m.at(0, 1) = t * a.x * a.y - ss * a.z;
    m.at(0, 2) = t * a.x * a.z + ss * a.y;
    m.at(1, 0) = t * a.y * a.x + ss * a.z;
    m.at(1, 1) = t * a.y * a.y + cc;
    m.at(1, 2) = t * a.y * a.z - ss * a.x;
    m.at(2, 0) = t * a.z * a.x - ss * a.y;
    m.at(2, 1) = t * a.z * a.y + ss * a.x;
    m.at(2, 2) = t * a.z * a.z + cc;
    return m;
}

/// Sum of one vertex's skin weights. (rig.cpp has its own file-local
/// copy; this one is rigi's, same arithmetic.)
float skin_weight_sum(const SkinVert& sv) {
    float s = 0;
    for (int k = 0; k < 4; ++k) s += sv.w[k];
    return s;
}

bool skin_weight_is_zero(const SkinVert& sv) {
    for (int k = 0; k < 4; ++k)
        if (sv.w[k] > 1e-6f) return false;
    return true;
}

}  // namespace

// ---------------------------------------------------------------------------
// I01 — rig from measured proportions
// ---------------------------------------------------------------------------

RigiResult rig_from_proportions_op(Scene& scene, const nlohmann::json& op) {
    const double height = jnum(op, "height", 1.7);
    const double leg = jnum(op, "leg_length", 0.85);
    const double arm = jnum(op, "arm_length", 0.65);
    const double shoulder = jnum(op, "shoulder_width", 0.42);
    const double hip = jnum(op, "hip_width", 0.30);
    const double head_h = jnum(op, "head_height", 0.24);
    const std::string stance = lower_str(jstr(op, "stance", "plantigrade"));
    if (!(height > 0.5 && height < 3.0))
        return fail_result("rig_from_proportions: height must be between 0.5 and 3.0, got " +
                           std::to_string(height));
    if (!(leg > 0.1 && leg < height * 0.7))
        return fail_result("rig_from_proportions: leg_length must be between 0.1 and 70% of "
                           "height, got " + std::to_string(leg));
    if (!(arm > 0.1 && arm < height))
        return fail_result("rig_from_proportions: arm_length must be between 0.1 and height, got " +
                           std::to_string(arm));
    if (stance != "plantigrade" && stance != "digitigrade")
        return fail_result("rig_from_proportions: stance must be 'plantigrade' or 'digitigrade', got '" +
                           stance + "'");
    const float H = static_cast<float>(height);
    const float leg_len = static_cast<float>(leg);
    const float arm_len = static_cast<float>(arm);
    const float torso = H - leg_len - static_cast<float>(head_h);
    if (torso <= 0.1f)
        return fail_result("rig_from_proportions: height leaves no torso (height - leg_length - "
                           "head_height must exceed 0.1)");
    const float hw = static_cast<float>(hip) * 0.5f;
    const float sw = static_cast<float>(shoulder) * 0.5f;
    const bool digi = stance == "digitigrade";

    // Hips at leg height; torso stacked spine/chest/neck/head: the four
    // offsets sum to exactly the torso, so the head bone's top lands on
    // the requested height (offsets 0.30/0.30/0.25/0.15 of torso).
    const int hips = add_bone(scene, "Hips", -1, {0, leg_len, 0}, {0, 0, 0}, 0.18f);
    const int spine = add_bone(scene, "Spine", hips, {0, torso * 0.30f, 0}, {0, 0, 0}, torso * 0.30f);
    const int chest = add_bone(scene, "Chest", spine, {0, torso * 0.30f, 0}, {0, 0, 0}, torso * 0.30f);
    const int neck = add_bone(scene, "Neck", chest, {0, torso * 0.25f, 0}, {0, 0, 0}, torso * 0.25f);
    add_bone(scene, "Head", neck, {0, torso * 0.15f, 0}, {0, 0, 0},
             static_cast<float>(head_h));
    // Arms hang from the chest: shoulder out, then upper/forearm/hand.
    for (int side = 0; side < 2; ++side) {
        const float sx = side == 0 ? 1.0f : -1.0f;
        const std::string suf = side == 0 ? ".L" : ".R";
        const int sh = add_bone(scene, "Shoulder" + suf, chest, {sx * (sw - hw) * 0.5f + sx * hw * 0.5f, torso * 0.30f, 0},
                                {0, 0, 0}, 0.08f);
        const int ua = add_bone(scene, "UpperArm" + suf, sh, {sx * arm_len * 0.18f, 0, 0}, {0, 0, 0},
                                arm_len * 0.45f);
        const int fa = add_bone(scene, "Forearm" + suf, ua, {sx * arm_len * 0.45f, 0, 0}, {0, 0, 0},
                                arm_len * 0.40f);
        add_bone(scene, "Hand" + suf, fa, {sx * arm_len * 0.40f, 0, 0}, {0, 0, 0}, arm_len * 0.15f);
    }
    // Legs hang from the hips.
    for (int side = 0; side < 2; ++side) {
        const float sx = side == 0 ? 1.0f : -1.0f;
        const std::string suf = side == 0 ? ".L" : ".R";
        const int ul = add_bone(scene, "UpperLeg" + suf, hips, {sx * hw, -0.04f, 0}, {0, 0, 0},
                                leg_len * 0.50f);
        const int ll = add_bone(scene, "LowerLeg" + suf, ul, {0, -leg_len * 0.50f, 0}, {0, 0, 0},
                                leg_len * 0.45f);
        if (digi) {
            const int mt = add_bone(scene, "Metatarsal" + suf, ll, {0, -leg_len * 0.30f, 0.02f},
                                    {0, 0, 0}, leg_len * 0.10f);
            add_bone(scene, "Foot" + suf, mt, {0, -leg_len * 0.05f, 0.16f}, {0, 0, 0}, 0.14f);
        } else {
            add_bone(scene, "Foot" + suf, ll, {0, -leg_len * 0.45f, 0.06f}, {0, 0, 0}, 0.14f);
        }
    }
    scene.selection = hips;
    const std::vector<int> bones = collect_bones(scene, hips);
    float top = 0.0f;
    for (int i : bones)
        top = std::max(top, rest_pos(scene, i).y + scene.nodes[static_cast<size_t>(i)].bone_length);
    nlohmann::json d;
    d["root"] = "Hips";
    d["bones"] = static_cast<int>(bones.size());
    d["height"] = height;
    d["leg_length"] = leg;
    d["arm_length"] = arm;
    d["shoulder_width"] = shoulder;
    d["hip_width"] = hip;
    d["head_height"] = head_h;
    d["stance"] = stance;
    d["measured_height"] = top;
    return ok_result("built a " + std::to_string(bones.size()) + "-bone biped from proportions "
                     "(measured height " + std::to_string(top) + ", stance " + stance + ")",
                     d);
}

// ---------------------------------------------------------------------------
// I02 — rig family
// ---------------------------------------------------------------------------

namespace {

int rig_fish(Scene& s, int segments) {
    const int root = add_bone(s, "Spine", -1, {0, 0, 0}, {0, 0, 0}, 0.15f);
    int prev = root;
    for (int i = 1; i <= segments; ++i) {
        prev = add_bone(s, "Vertebra" + std::to_string(i), prev, {0, 0, -0.15f}, {0, 0, 0}, 0.15f);
    }
    add_bone(s, "TailFin", prev, {0, 0, -0.15f}, {0, 0, 0}, 0.20f);
    add_bone(s, "Dorsal", s.find_node("Vertebra3") >= 0 ? s.find_node("Vertebra3") : root,
             {0, 0.12f, 0}, {0, 0, 0}, 0.10f);
    const int v1 = s.find_node("Vertebra1");
    add_bone(s, "Fin.L", v1 >= 0 ? v1 : root, {0.12f, 0, 0}, {0, 0, 0}, 0.08f);
    add_bone(s, "Fin.R", v1 >= 0 ? v1 : root, {-0.12f, 0, 0}, {0, 0, 0}, 0.08f);
    s.selection = root;
    return root;
}

}  // namespace

RigiResult rig_family_op(Scene& scene, const nlohmann::json& op) {
    const std::string family = lower_str(jstr(op, "family", ""));
    if (family.empty())
        return fail_result("rig_family needs 'family': biped, quadruped, avian, insect, serpent or fish");
    const bool apose = jbool(op, "apose", false);
    int root = -1;
    std::string root_name;
    if (family == "biped") {
        root = rig_biped(scene, apose);
        root_name = "Hips";
    } else if (family == "quadruped") {
        root = rig_quadruped(scene);
        root_name = "Hips";
    } else if (family == "avian") {
        root = rig_avian(scene);
        root_name = "Hips";
    } else if (family == "insect") {
        root = rig_insect(scene);
        root_name = "Hips";
    } else if (family == "serpent") {
        root = rig_serpent(scene);
        root_name = "Hips";
    } else if (family == "fish") {
        const int segments = static_cast<int>(jnum(op, "segments", 6));
        if (segments < 2 || segments > 24)
            return fail_result("rig_family: fish 'segments' must be between 2 and 24, got " +
                               std::to_string(segments));
        root = rig_fish(scene, segments);
        root_name = "Spine";
    } else {
        return fail_result("rig_family: unknown family '" + family +
                           "'; use biped, quadruped, avian, insect, serpent or fish");
    }
    if (root < 0) return fail_result("rig_family: could not build a '" + family + "' rig");
    const std::vector<int> bones = collect_bones(scene, root);
    float min_y = 1e9f, max_y = -1e9f, min_z = 1e9f, max_z = -1e9f;
    for (int i : bones) {
        const Vec3 p = rest_pos(scene, i);
        min_y = std::min(min_y, p.y);
        max_y = std::max(max_y, p.y);
        min_z = std::min(min_z, p.z);
        max_z = std::max(max_z, p.z);
    }
    nlohmann::json d;
    d["family"] = family;
    d["root"] = root_name;
    d["bones"] = static_cast<int>(bones.size());
    d["height"] = max_y - min_y;
    d["span"] = max_z - min_z;
    d["apose"] = apose;
    return ok_result("built a " + family + " rig: " + std::to_string(bones.size()) +
                         " bones, height " + std::to_string(max_y - min_y) + ", span " +
                         std::to_string(max_z - min_z),
                     d);
}

// ---------------------------------------------------------------------------
// I03 — digitigrade / plantigrade stance conversion
// ---------------------------------------------------------------------------

RigiResult rig_digitigrade_op(Scene& scene, const nlohmann::json& op) {
    const std::string root_name = jstr(op, "root", "Hips");
    const std::string stance = lower_str(jstr(op, "stance", ""));
    if (stance != "digitigrade" && stance != "plantigrade")
        return fail_result("rig_digitigrade needs 'stance': 'digitigrade' or 'plantigrade'");
    const int root = scene.find_node(root_name);
    if (root < 0)
        return fail_result("rig_digitigrade: no bone node '" + root_name + "'");
    // Heel height before: lowest foot world y at rest. Pose-only
    // snapshot: the conversion rewrites foot translations, and a full
    // snapshot restore would silently undo that.
    const PoseOnlySnapshot snap = snapshot_pose_only(scene);
    zero_pose(scene);
    auto heel_height = [&]() {
        float h = 1e9f;
        for (int f : foot_bones(scene, root)) h = std::min(h, world_pos(scene, f).y);
        return h;
    };
    const float before = heel_height();
    int changed = 0;
    if (stance == "digitigrade") {
        for (int side = 0; side < 2; ++side) {
            const std::string suf = side == 0 ? ".L" : ".R";
            const int lower = scene.find_node("LowerLeg" + suf);
            const int foot = scene.find_node("Foot" + suf);
            if (lower < 0 || foot < 0) continue;
            if (scene.find_node("Metatarsal" + suf) >= 0) continue;  // already digitigrade
            const float ll = scene.nodes[static_cast<size_t>(lower)].bone_length;
            const int mt = add_bone(scene, "Metatarsal" + suf, lower, {0, -ll * 0.65f, 0.02f},
                                    {0, 0, 0}, ll * 0.25f);
            Node& fn = scene.nodes[static_cast<size_t>(foot)];
            fn.parent = mt;
            fn.translation = {0, -ll * 0.10f, 0.16f};
            ++changed;
        }
    } else {
        for (int side = 0; side < 2; ++side) {
            const std::string suf = side == 0 ? ".L" : ".R";
            const int lower = scene.find_node("LowerLeg" + suf);
            const int foot = scene.find_node("Foot" + suf);
            const int meta = scene.find_node("Metatarsal" + suf);
            if (lower < 0 || foot < 0 || meta < 0) continue;
            const float ll = scene.nodes[static_cast<size_t>(lower)].bone_length;
            Node& fn = scene.nodes[static_cast<size_t>(foot)];
            fn.parent = lower;
            fn.translation = {0, -ll, 0.06f};
            // remove_node_at re-parents children to -1 and shifts indices:
            // the foot is already re-parented, so it survives the removal.
            scene.remove_node_at(meta);
            ++changed;
        }
    }
    const float after = heel_height();
    restore_pose_only(scene, snap);
    if (changed == 0)
        return fail_result("rig_digitigrade: no leg chains converted (already '" + stance +
                           "', or no LowerLeg/Foot bones under '" + root_name + "')");
    nlohmann::json d;
    d["root"] = root_name;
    d["stance"] = stance;
    d["legs_converted"] = changed;
    d["heel_height_before"] = before;
    d["heel_height_after"] = after;
    d["heel_raise"] = after - before;
    return ok_result("converted " + std::to_string(changed) + " leg(s) to " + stance +
                         " stance (heel height " + std::to_string(before) + " -> " +
                         std::to_string(after) + ")",
                     d);
}

// ---------------------------------------------------------------------------
// I04 — facial rig from measured head bounds
// ---------------------------------------------------------------------------

RigiResult rig_facial_op(Scene& scene, const nlohmann::json& op) {
    const std::string root_name = jstr(op, "root", "Hips");
    const std::string mesh_name = jstr(op, "head_mesh", "");
    const int head = scene.find_node("Head");
    if (head < 0)
        return fail_result("rig_facial: no 'Head' bone in the scene; build a rig first");
    // Measure the head: mesh bounds when a head mesh is given, else the
    // Head bone's own length as the scale.
    float h = 0.0f, w = 0.0f, d = 0.0f;
    bool measured = false;
    if (!mesh_name.empty()) {
        const int mn = scene.find_node(mesh_name);
        if (mn < 0 || scene.nodes[static_cast<size_t>(mn)].mesh < 0)
            return fail_result("rig_facial: no mesh node '" + mesh_name + "'");
        const Mesh& m = scene.meshes[static_cast<size_t>(scene.nodes[static_cast<size_t>(mn)].mesh)];
        if (m.positions.empty())
            return fail_result("rig_facial: mesh '" + mesh_name + "' has no vertices");
        const Mat4 wm = scene.world_matrix(mn);
        // Measure in head-local space: invert the head bone's rigid
        // world transform (transpose rotation, -R^T * t) and apply it
        // to each world-space vertex, so a rotated head still measures
        // true height/width/depth instead of a world AABB.
        const Mat4 hw = scene.world_matrix(head);
        const Mat4 hr = rot_transpose(mat_rotation_part(hw));
        const Vec3 ht = mat_column(hw, 3);
        Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
        for (const Vec3& p : m.positions) {
            const Vec3 wp = mat_column(mul(wm, trs(p, {0, 0, 0}, {1, 1, 1})), 3);
            const Vec3 rel = wp - ht;
            const Vec3 lp{dot(mat_column(hr, 0), rel), dot(mat_column(hr, 1), rel),
                          dot(mat_column(hr, 2), rel)};
            lo.x = std::min(lo.x, lp.x);
            lo.y = std::min(lo.y, lp.y);
            lo.z = std::min(lo.z, lp.z);
            hi.x = std::max(hi.x, lp.x);
            hi.y = std::max(hi.y, lp.y);
            hi.z = std::max(hi.z, lp.z);
        }
        h = hi.y - lo.y;
        w = hi.x - lo.x;
        d = hi.z - lo.z;
        measured = h > 0.01f && w > 0.01f && d > 0.01f;
        if (!measured)
            return fail_result("rig_facial: head mesh '" + mesh_name +
                               "' measures degenerate bounds; use a real head mesh");
    }
    if (!measured) {
        const float L = scene.nodes[static_cast<size_t>(head)].bone_length;
        if (L <= 0.0f) return fail_result("rig_facial: Head bone has zero length and no head mesh given");
        h = 2.0f * L;
        w = 1.6f * L;
        d = 1.8f * L;
    }
    // Face root at the head, then features at measured fractions. Ears
    // are new here: rig_face builds no ear bones.
    const int face = add_bone(scene, "Face", head, {0, 0.10f, 0.10f}, {0, 0, 0}, 0.08f);
    auto add = [&](const std::string& name, Vec3 off, float len) {
        return add_bone(scene, name, face, off, {0, 0, 0}, len);
    };
    add("Jaw", {0, -0.45f * h, 0.25f * d}, 0.06f);
    add("Eye.L", {0.18f * w, 0.10f * h, 0.45f * d}, 0.02f);
    add("Eye.R", {-0.18f * w, 0.10f * h, 0.45f * d}, 0.02f);
    add("Brow.L", {0.20f * w, 0.28f * h, 0.42f * d}, 0.02f);
    add("Brow.R", {-0.20f * w, 0.28f * h, 0.42f * d}, 0.02f);
    add("Ear.L", {0.52f * w, 0.0f, 0.0f}, 0.05f);
    add("Ear.R", {-0.52f * w, 0.0f, 0.0f}, 0.05f);
    add("Nose", {0, -0.05f * h, 0.50f * d}, 0.03f);
    add("Mouth.L", {0.12f * w, -0.30f * h, 0.40f * d}, 0.02f);
    add("Mouth.R", {-0.12f * w, -0.30f * h, 0.40f * d}, 0.02f);
    scene.selection = face;
    const std::vector<int> bones = collect_bones(scene, face);
    nlohmann::json jd;
    jd["root"] = root_name;
    jd["face_bones"] = static_cast<int>(bones.size());
    jd["measured"] = measured;
    jd["head_height"] = h;
    jd["head_width"] = w;
    jd["head_depth"] = d;
    jd["head_mesh"] = mesh_name;
    return ok_result("built a " + std::to_string(bones.size()) +
                         "-bone facial rig from " + (measured ? "measured head-mesh bounds" : "head bone length") +
                         " (h " + std::to_string(h) + ", w " + std::to_string(w) + ", d " +
                         std::to_string(d) + ")",
                     jd);
}

// ---------------------------------------------------------------------------
// I05 — control rig over a deform rig
// ---------------------------------------------------------------------------

RigiResult rig_control_rig_op(Scene& scene, const nlohmann::json& op) {
    const std::string mode = lower_str(jstr(op, "mode", "auto"));
    if (mode != "auto" && mode != "fk" && mode != "ik" && mode != "both")
        return fail_result("rig_control_rig: mode must be 'auto', 'fk', 'ik' or 'both', got '" + mode + "'");
    int created = 0;
    nlohmann::json fk_list = nlohmann::json::array();
    nlohmann::json ik_list = nlohmann::json::array();
    if (mode == "auto") {
        // Auto selection: FK for the axial chain (hips, spine, head),
        // IK for the limb tips (hands, feet, wing tips, tail tip).
        // Mirrors build_control_rig's node construction so drive_control
        // works on the result unchanged.
        for (int i = 0; i < static_cast<int>(scene.nodes.size()); ++i) {
            if (scene.nodes[static_cast<size_t>(i)].type != NodeType::Bone) continue;
            const std::string& bn = scene.nodes[static_cast<size_t>(i)].name;
            bool want_fk = false, want_ik = false;
            if (bn == "Hips" || bn == "Spine" || bn == "Chest" || bn == "Neck" || bn == "Head" ||
                bn == "Tail" || bn.rfind("Vertebra", 0) == 0)
                want_fk = true;
            if (bn.rfind("Hand.", 0) == 0 || bn.rfind("Foot.", 0) == 0 ||
                bn.rfind("WingTip.", 0) == 0 || bn == "TailTip")
                want_ik = true;
            if (!want_fk && !want_ik) continue;
            const std::string cn = "CTRL_" + bn;
            if (scene.find_node(cn) >= 0) continue;
            Node c;
            c.type = NodeType::Empty;
            c.name = cn;
            c.translation = world_pos(scene, i);
            c.rotation_deg = mat_to_euler_xyz(mat_rotation_part(scene.world_matrix(i)));
            c.parent = -1;
            scene.add_node(std::move(c));
            ++created;
            if (want_fk) fk_list.push_back(cn);
            if (want_ik) ik_list.push_back(cn);
        }
    } else {
        const int n = build_control_rig(scene, mode);
        if (n < 0) return fail_result("rig_control_rig: unknown mode '" + mode + "'");
        created = n;
        for (int i = 0; i < static_cast<int>(scene.nodes.size()); ++i) {
            const Node& nd = scene.nodes[static_cast<size_t>(i)];
            if (nd.type != NodeType::Empty || nd.name.rfind("CTRL_", 0) != 0) continue;
            if (mode == "fk" || mode == "both") fk_list.push_back(nd.name);
            if (mode == "ik" || mode == "both") ik_list.push_back(nd.name);
        }
    }
    nlohmann::json d;
    d["mode"] = mode;
    d["controls_created"] = created;
    d["fk_controls"] = fk_list;
    d["ik_controls"] = ik_list;
    return ok_result("built " + std::to_string(created) + " control(s) in '" + mode + "' mode (" +
                         std::to_string(fk_list.size()) + " FK, " + std::to_string(ik_list.size()) +
                         " IK)",
                     d);
}

// ---------------------------------------------------------------------------
// I06 — infer a bone map between two unrelated rigs
// ---------------------------------------------------------------------------

namespace {

std::vector<std::string> bone_tokens(const std::string& name) {
    std::vector<std::string> toks;
    std::string cur;
    auto flush = [&]() {
        if (!cur.empty()) {
            toks.push_back(lower_str(cur));
            cur.clear();
        }
    };
    for (size_t i = 0; i < name.size(); ++i) {
        const char c = name[i];
        if (c == '_' || c == '.' || c == '-' || c == ' ') {
            flush();
            continue;
        }
        if (c >= 'A' && c <= 'Z' && !cur.empty() && !(cur.back() >= 'A' && cur.back() <= 'Z')) flush();
        cur += c;
    }
    flush();
    return toks;
}

std::string bone_role(const std::string& name) {
    const std::vector<std::string> t = bone_tokens(name);
    auto has = [&](const char* w) {
        for (const auto& tok : t)
            if (tok == w) return true;
        return false;
    };
    const bool left = has("l") || has("left");
    const bool right = has("r") || has("right");
    const std::string side = left ? "_L" : (right ? "_R" : "");
    if (has("hips") || has("pelvis")) return "hips";
    if (has("spine") || has("chest") || has("neck")) return "spine";
    if (has("head") || has("skull")) return "head";
    // Leg tokens are checked before arm tokens because "upper" appears
    // in both UpperLeg and UpperArm — only "upper" paired with "arm"
    // is an arm.
    if (has("leg") || has("upperleg") || has("thigh") || has("lowerleg") || has("shin") ||
        has("calf") || has("foot") || has("toe") || has("ankle") || has("knee") ||
        has("metatarsal") || has("heel"))
        return "leg" + side;
    if (has("shoulder") || has("upperarm") || has("forearm") || has("hand") ||
        has("finger") || has("thumb") || has("elbow") || has("wrist") ||
        (has("upper") && has("arm")))
        return "arm" + side;
    if (has("tail")) return "tail";
    if (has("wing")) return "wing" + side;
    if (has("jaw") || has("eye") || has("brow") || has("ear") || has("nose") || has("mouth") ||
        has("cheek") || has("face"))
        return "face";
    return "other";
}

int bone_depth(const Scene& s, int idx) {
    int depth = 0;
    int cur = idx;
    while (cur >= 0 && depth < 1000) {
        const int p = s.nodes[static_cast<size_t>(cur)].parent;
        if (p < 0 || p == cur) break;
        cur = p;
        ++depth;
    }
    return depth;
}

}  // namespace

struct MapEntry {
    std::string source;
    std::string target;
    double confidence = 0.0;
    std::string method;
};

/// Greedy bone matcher between two rigs: normalised-name tokens,
/// hierarchy depth, and bone-length ratio. Exact normalised names score
/// 1.0; everything else needs 0.45 to pair. Fills the unmatched lists.
std::vector<MapEntry> infer_map_entries(const Scene& scene, int si, int ti,
                                        std::vector<std::string>& unmatched_source,
                                        std::vector<std::string>& unmatched_target) {
    const std::vector<int> src = collect_bones(scene, si);
    const std::vector<int> dst = collect_bones(scene, ti);
    struct Scored {
        double score;
        std::string method;
        int s, t;
    };
    std::vector<Scored> pairs;
    for (int s : src) {
        const std::string sn = scene.nodes[static_cast<size_t>(s)].name;
        const std::vector<std::string> st = bone_tokens(sn);
        const std::set<std::string> sset(st.begin(), st.end());
        const float slen = scene.nodes[static_cast<size_t>(s)].bone_length;
        const int sdepth = bone_depth(scene, s);
        for (int t : dst) {
            const std::string tn = scene.nodes[static_cast<size_t>(t)].name;
            const std::vector<std::string> tt = bone_tokens(tn);
            const std::set<std::string> tset(tt.begin(), tt.end());
            double score = 0.0;
            std::string method;
            if (lower_str(sn) == lower_str(tn) || bone_tokens(sn) == tt) {
                score = 1.0;
                method = "exact";
            } else {
                size_t inter = 0;
                for (const auto& tok : sset)
                    if (tset.count(tok)) ++inter;
                const double jac = sset.empty() && tset.empty()
                                       ? 0.0
                                       : static_cast<double>(inter) /
                                             static_cast<double>(sset.size() + tset.size() - inter);
                const int tdepth = bone_depth(scene, t);
                const double depth_sim = 1.0 / (1.0 + std::abs(sdepth - tdepth));
                const float tlen = scene.nodes[static_cast<size_t>(t)].bone_length;
                const double len_sim =
                    (slen > 0.0f && tlen > 0.0f)
                        ? 1.0 - std::min(1.0, std::fabs(std::log(static_cast<double>(tlen) / slen)))
                        : 0.0;
                score = 0.55 * jac + 0.20 * depth_sim + 0.25 * len_sim;
                method = jac >= 0.5 ? "token" : "structural";
            }
            pairs.push_back({score, method, s, t});
        }
    }
    std::sort(pairs.begin(), pairs.end(), [](const Scored& a, const Scored& b) {
        if (a.score != b.score) return a.score > b.score;
        return a.s < b.s;
    });
    std::set<int> used_s, used_t;
    std::vector<MapEntry> map;
    for (const Scored& pr : pairs) {
        if (pr.score < 0.45) continue;
        if (used_s.count(pr.s) || used_t.count(pr.t)) continue;
        used_s.insert(pr.s);
        used_t.insert(pr.t);
        map.push_back({scene.nodes[static_cast<size_t>(pr.s)].name,
                       scene.nodes[static_cast<size_t>(pr.t)].name, pr.score, pr.method});
    }
    for (int s : src)
        if (!used_s.count(s)) unmatched_source.push_back(scene.nodes[static_cast<size_t>(s)].name);
    for (int t : dst)
        if (!used_t.count(t)) unmatched_target.push_back(scene.nodes[static_cast<size_t>(t)].name);
    return map;
}

RigiResult rig_map_infer_op(const Scene& scene, const nlohmann::json& op) {
    const std::string source = jstr(op, "source_root", "");
    const std::string target = jstr(op, "target_root", "");
    if (source.empty() || target.empty())
        return fail_result("rig_map_infer needs 'source_root' and 'target_root'");
    const int si = scene.find_node(source);
    const int ti = scene.find_node(target);
    if (si < 0) return fail_result("rig_map_infer: no bone node '" + source + "'");
    if (ti < 0) return fail_result("rig_map_infer: no bone node '" + target + "'");
    std::vector<std::string> unmatched_source, unmatched_target;
    const std::vector<MapEntry> map = infer_map_entries(scene, si, ti, unmatched_source, unmatched_target);
    if (collect_bones(scene, si).empty() || collect_bones(scene, ti).empty())
        return fail_result("rig_map_infer: one of the rigs has no bones under its root");
    nlohmann::json arr = nlohmann::json::array();
    nlohmann::json unmatched_src = nlohmann::json::array();
    nlohmann::json unmatched_dst = nlohmann::json::array();
    double conf_sum = 0.0;
    for (const MapEntry& e : map) {
        arr.push_back({{"source", e.source},
                       {"target", e.target},
                       {"confidence", e.confidence},
                       {"method", e.method},
                       {"role", bone_role(e.source)}});
        conf_sum += e.confidence;
    }
    for (const auto& n : unmatched_source) unmatched_src.push_back(n);
    for (const auto& n : unmatched_target) unmatched_dst.push_back(n);
    nlohmann::json d;
    d["source_root"] = source;
    d["target_root"] = target;
    d["map"] = arr;
    d["mapped"] = static_cast<int>(arr.size());
    d["mean_confidence"] = arr.empty() ? 0.0 : conf_sum / static_cast<double>(arr.size());
    d["unmatched_source"] = unmatched_src;
    d["unmatched_target"] = unmatched_dst;
    return ok_result("inferred " + std::to_string(arr.size()) + " bone map entries (" +
                         std::to_string(unmatched_src.size()) + " source bone(s) unmatched, " +
                         std::to_string(unmatched_dst.size()) + " target bone(s) unmatched)",
                     d);
}

// ---------------------------------------------------------------------------
// Shared foot-contact analysis (I07, I08, I14)
// ---------------------------------------------------------------------------

/// Sample foot world positions for every integer frame in [start, end]
/// of the active clip. Caller must snapshot/restore the pose.
std::map<int, std::vector<Vec3>> sample_feet(Scene& s, const std::vector<int>& feet,
                                             int start, int end) {
    std::map<int, std::vector<Vec3>> out;
    for (int f = start; f <= end; ++f) {
        apply_frame(s, f);
        std::vector<Vec3> pos;
        for (int fi : feet) pos.push_back(world_pos(s, fi));
        out[f] = pos;
    }
    return out;
}

/// Lowest rest foot height for a rig (feet at rest pose).
float rest_foot_height(const Scene& s, const std::vector<int>& feet) {
    float h = 1e9f;
    for (int fi : feet) h = std::min(h, rest_pos(s, fi).y);
    return h;
}

/// Ensure a root location key exists at the start of [start, end] with
/// the value the clip currently evaluates to there, so corrections
/// applied at interior frames stay local instead of leaking backwards
/// by clamping to the correction key. Deliberately start-only: an
/// anchor at `end` would force the root back to its pre-correction
/// value on the last frame and reintroduce the slide (or height error)
/// the correction just removed.
void ensure_root_track_bracket(Clip& c, const std::string& root, int start, int /*end*/) {
    const Vec3 vs = eval_track_or_zero(c, root, Channel::Location, start);
    set_key(c, root, Channel::Location, start, vs);
}

// ---------------------------------------------------------------------------
// I07 — retarget a clip with foot-contact preservation
// ---------------------------------------------------------------------------

RigiResult rig_retarget_op(Scene& scene, const nlohmann::json& op) {
    const std::string clip_name = jstr(op, "clip", "");
    const std::string source_root = jstr(op, "source_root", "");
    const std::string target_root = jstr(op, "target_root", "");
    if (clip_name.empty() || source_root.empty() || target_root.empty())
        return fail_result("rig_retarget needs 'clip', 'source_root' and 'target_root'");
    const Clip* src_clip = scene.clip_named(clip_name);
    if (!src_clip) return fail_result("rig_retarget: no clip '" + clip_name + "'");
    if (src_clip->tracks.empty())
        return fail_result("rig_retarget: clip '" + clip_name + "' has no tracks");
    const int si = scene.find_node(source_root);
    const int ti = scene.find_node(target_root);
    if (si < 0) return fail_result("rig_retarget: no bone node '" + source_root + "'");
    if (ti < 0) return fail_result("rig_retarget: no bone node '" + target_root + "'");
    // Bone map: supplied, or inferred the same way rig_map_infer does.
    std::map<std::string, std::string> bone_map;
    if (op.contains("map") && op["map"].is_object()) {
        for (auto it = op["map"].begin(); it != op["map"].end(); ++it)
            if (it.value().is_string()) bone_map[it.key()] = it.value().get<std::string>();
    } else {
        std::vector<std::string> us, ut;
        for (const MapEntry& e : infer_map_entries(scene, si, ti, us, ut))
            bone_map[e.source] = e.target;
    }
    if (bone_map.empty())
        return fail_result("rig_retarget: no bone map could be inferred or supplied");
    // Per-bone location scale: target bone length over source bone length.
    auto length_ratio = [&](const std::string& sb, const std::string& tb) {
        const int sidx = scene.find_node(sb);
        const int tidx = scene.find_node(tb);
        if (sidx < 0 || tidx < 0) return 1.0f;
        const float sl = scene.nodes[static_cast<size_t>(sidx)].bone_length;
        const float tl = scene.nodes[static_cast<size_t>(tidx)].bone_length;
        return sl > 0.0f ? tl / sl : 1.0f;
    };
    const std::string out_name = jstr(op, "out", clip_name + "_retargeted");
    if (scene.clip_named(out_name))
        return fail_result("rig_retarget: a clip named '" + out_name + "' already exists");
    // Copy the source clip before create_clip: push_back can reallocate
    // scene.clips and invalidate the src_clip pointer.
    const Clip src_copy = *src_clip;
    Clip* out = create_clip(scene, out_name, src_copy.fps);
    if (!out) return fail_result("rig_retarget: could not create clip '" + out_name + "'");
    const int start = src_copy.start();
    const int end = src_copy.end();
    int mapped = 0, dropped = 0;
    for (const Track& t : src_copy.tracks) {
        auto it = bone_map.find(t.node);
        if (it == bone_map.end()) {
            ++dropped;
            continue;
        }
        ++mapped;
        for (const Keyframe& k : t.keys) {
            Vec3 v = k.value;
            if (t.channel == Channel::Location) v = v * length_ratio(t.node, it->second);
            set_key(*out, it->second, t.channel, k.frame, v, k.interp);
        }
    }
    if (mapped == 0) {
        scene.clips.pop_back();
        scene.active_clip = scene.find_clip(clip_name);
        return fail_result("rig_retarget: no track of clip '" + clip_name + "' mapped onto '" +
                           target_root + "'");
    }
    // Foot-contact preservation: find planted frames in the source clip,
    // then correct the target root's height at those frames.
    const PoseSnapshot snap = snapshot_pose(scene);
    const std::vector<int> src_feet = foot_bones(scene, si);
    const std::vector<int> tgt_feet = foot_bones(scene, ti);
    int contact_frames = 0, corrected = 0;
    double max_correction = 0.0;
    if (!src_feet.empty() && !tgt_feet.empty()) {
        const float src_rest = rest_foot_height(scene, src_feet);
        const float tgt_rest = rest_foot_height(scene, tgt_feet);
        const int src_idx = scene.find_clip(clip_name);
        const int out_idx = scene.find_clip(out_name);
        scene.active_clip = src_idx;
        const std::map<int, std::vector<Vec3>> src_pos = sample_feet(scene, src_feet, start, end);
        std::map<int, double> deltas;
        scene.active_clip = out_idx;
        for (int f = start; f <= end; ++f) {
            float src_min = 1e9f;
            for (const Vec3& p : src_pos.at(f)) src_min = std::min(src_min, p.y);
            if (src_min > src_rest + 0.03f) continue;  // foot not planted
            ++contact_frames;
            apply_frame(scene, f);
            float tgt_min = 1e9f;
            for (int fi : tgt_feet) tgt_min = std::min(tgt_min, world_pos(scene, fi).y);
            const double delta = static_cast<double>(tgt_rest - tgt_min);
            if (std::fabs(delta) > 0.001) deltas[f] = delta;
        }
        if (!deltas.empty()) {
            ensure_root_track_bracket(*out, target_root, start, end);
            // Original root locations, captured before any correction key
            // is written: evaluating inside the loop would read back
            // earlier corrections (interpolated) and double-count them
            // when the root track is sparse.
            std::map<int, Vec3> orig_root;
            for (int f = start; f <= end; ++f)
                orig_root[f] = eval_track_or_zero(*out, target_root, Channel::Location, f);
            for (const auto& kv : deltas) {
                const Vec3 cur = orig_root[kv.first];
                set_key(*out, target_root, Channel::Location, kv.first,
                        {cur.x, cur.y + static_cast<float>(kv.second), cur.z});
                ++corrected;
                max_correction = std::max(max_correction, std::fabs(kv.second));
            }
        }
    }
    restore_pose(scene, snap);
    nlohmann::json d;
    d["clip"] = clip_name;
    d["out"] = out_name;
    d["source_root"] = source_root;
    d["target_root"] = target_root;
    d["tracks_mapped"] = mapped;
    d["tracks_dropped"] = dropped;
    d["contact_frames"] = contact_frames;
    d["frames_corrected"] = corrected;
    d["max_correction"] = max_correction;
    return ok_result("retargeted '" + clip_name + "' onto '" + target_root + "' as '" + out_name +
                         "' (" + std::to_string(mapped) + " tracks mapped, " +
                         std::to_string(dropped) + " dropped, " + std::to_string(contact_frames) +
                         " planted frames, " + std::to_string(corrected) + " corrected, max " +
                         std::to_string(max_correction) + ")",
                     d);
}

// ---------------------------------------------------------------------------
// I08 — detect and remove foot sliding
// ---------------------------------------------------------------------------

namespace {

struct SlideAnalysis {
    nlohmann::json per_foot = nlohmann::json::array();
    double max_slide = 0.0;
    double total_slide = 0.0;
    int slide_frames = 0;
    int contact_frames = 0;
};

// Analyse foot sliding in the active clip. Caller snapshots/restores.
SlideAnalysis analyse_slide(Scene& s, const std::vector<int>& feet, float rest_y,
                             float threshold, float slide_threshold, int start, int end) {
    SlideAnalysis a;
    const std::map<int, std::vector<Vec3>> pos = sample_feet(s, feet, start, end);
    for (size_t fi = 0; fi < feet.size(); ++fi) {
        const std::string name = s.nodes[static_cast<size_t>(feet[fi])].name;
        double max_slide = 0.0, total = 0.0;
        int slide_frames = 0, contact_frames = 0;
        Vec3 prev{0, 0, 0};
        bool prev_contact = false;
        for (int f = start; f <= end; ++f) {
            const Vec3 p = pos.at(f)[fi];
            const bool contact = p.y <= rest_y + threshold;
            if (contact) ++contact_frames;
            if (contact && prev_contact) {
                const double dx = static_cast<double>(p.x - prev.x);
                const double dz = static_cast<double>(p.z - prev.z);
                const double d = std::sqrt(dx * dx + dz * dz);
                if (d > slide_threshold) {
                    ++slide_frames;
                    total += d;
                    max_slide = std::max(max_slide, d);
                }
            }
            prev = p;
            prev_contact = contact;
        }
        a.per_foot.push_back({{"foot", name},
                              {"max_slide", max_slide},
                              {"total_slide", total},
                              {"slide_frames", slide_frames},
                              {"contact_frames", contact_frames}});
        a.max_slide = std::max(a.max_slide, max_slide);
        a.total_slide += total;
        a.slide_frames += slide_frames;
        a.contact_frames += contact_frames;
    }
    return a;
}

/// Forward declaration: defined in the next anonymous-namespace block
/// (I13's cleanup section), used here by rig_foot_slide_op.
int remove_slide(Scene& s, Clip& clip, const std::string& root_name,
                 const std::vector<int>& feet, float rest_y, float threshold,
                 float slide_threshold, int start, int end);

}  // namespace

RigiResult rig_foot_slide_op(Scene& scene, const nlohmann::json& op) {
    const std::string clip_name = jstr(op, "clip", "");
    const std::string root_name = jstr(op, "root", "Hips");
    const float threshold = static_cast<float>(jnum(op, "threshold", 0.03));
    const float slide_threshold = static_cast<float>(jnum(op, "slide_threshold", 0.005));
    const bool apply = jbool(op, "apply", false);
    Clip* clip = clip_name.empty() ? scene.active() : scene.clip_named(clip_name);
    if (!clip)
        return fail_result("rig_foot_slide: no clip '" + clip_name + "' (and no active clip)");
    if (clip->tracks.empty())
        return fail_result("rig_foot_slide: clip '" + clip->name + "' has no tracks");
    const int root = scene.find_node(root_name);
    if (root < 0) return fail_result("rig_foot_slide: no bone node '" + root_name + "'");
    const std::vector<int> feet = foot_bones(scene, root);
    if (feet.empty())
        return fail_result("rig_foot_slide: no foot bones under '" + root_name + "'");
    const int start = clip->start();
    const int end = clip->end();
    const float rest_y = rest_foot_height(scene, feet);
    const PoseSnapshot snap = snapshot_pose(scene);
    const int clip_idx = scene.find_clip(clip->name);
    scene.active_clip = clip_idx;
    SlideAnalysis before = analyse_slide(scene, feet, rest_y, threshold, slide_threshold, start, end);
    double max_slide_after = before.max_slide;
    double total_after = before.total_slide;
    int corrected_frames = 0;
    if (apply) {
        // Shift the root location keys to cancel each slide event (shared
        // remove_slide: corrections accumulate per frame, hold through
        // later root keys, and release when the foot lifts).
        corrected_frames = remove_slide(scene, *clip, root_name, feet, rest_y, threshold,
                                        slide_threshold, start, end);
        const SlideAnalysis after = analyse_slide(scene, feet, rest_y, threshold, slide_threshold,
                                                  start, end);
        max_slide_after = after.max_slide;
        total_after = after.total_slide;
    }
    restore_pose(scene, snap);
    nlohmann::json d;
    d["clip"] = clip->name;
    d["root"] = root_name;
    d["threshold"] = threshold;
    d["applied"] = apply;
    d["per_foot"] = before.per_foot;
    d["max_slide_before"] = before.max_slide;
    d["total_slide_before"] = before.total_slide;
    d["slide_frames"] = before.slide_frames;
    d["contact_frames"] = before.contact_frames;
    d["max_slide_after"] = max_slide_after;
    d["total_slide_after"] = total_after;
    d["frames_corrected"] = corrected_frames;
    if (!apply)
        return ok_result("clip '" + clip->name + "': max foot slide " +
                             std::to_string(before.max_slide) + " over " +
                             std::to_string(before.slide_frames) + " frame(s), " +
                             std::to_string(before.contact_frames) +
                             " contact frame(s); not applied (pass \"apply\": true to remove it)",
                         d);
    return ok_result("clip '" + clip->name + "': foot slide " + std::to_string(before.max_slide) +
                         " -> " + std::to_string(max_slide_after) + " (max), " +
                         std::to_string(before.total_slide) + " -> " + std::to_string(total_after) +
                         " (total), " + std::to_string(corrected_frames) + " frame(s) corrected",
                     d);
}

// ---------------------------------------------------------------------------
// I09 — plant and align a character onto ground geometry
// ---------------------------------------------------------------------------

RigiResult rig_ground_align_op(Scene& scene, const nlohmann::json& op) {
    const std::string root_name = jstr(op, "root", "Hips");
    const std::string mesh_name = jstr(op, "ground_mesh", "");
    const float plane_y = static_cast<float>(jnum(op, "ground_y", 0.0));
    const int root = scene.find_node(root_name);
    if (root < 0) return fail_result("rig_ground_align: no bone node '" + root_name + "'");
    const std::vector<int> feet = foot_bones(scene, root);
    if (feet.empty())
        return fail_result("rig_ground_align: no foot bones under '" + root_name + "'");
    // Ground height under each foot.
    std::vector<float> ground_y;
    if (!mesh_name.empty()) {
        const int mn = scene.find_node(mesh_name);
        if (mn < 0 || scene.nodes[static_cast<size_t>(mn)].mesh < 0)
            return fail_result("rig_ground_align: no mesh node '" + mesh_name + "'");
        const Mesh& m = scene.meshes[static_cast<size_t>(scene.nodes[static_cast<size_t>(mn)].mesh)];
        if (m.positions.empty() || m.faces.empty())
            return fail_result("rig_ground_align: mesh '" + mesh_name + "' has no faces");
        const Mat4 wm = scene.world_matrix(mn);
        std::vector<Vec3> wp;
        wp.reserve(m.positions.size());
        for (const Vec3& p : m.positions)
            wp.push_back(mat_column(mul(wm, trs(p, {0, 0, 0}, {1, 1, 1})), 3));
        for (int fi : feet) {
            const Vec3 fp = world_pos(scene, fi);
            float best = -1e9f;
            bool found = false;
            for (const Face& f : m.faces) {
                if (f.v.size() < 3) continue;
                for (size_t k = 1; k + 1 < f.v.size(); ++k) {
                    const Vec3 a = wp[f.v[0]], b = wp[f.v[k]], c = wp[f.v[k + 1]];
                    // Point-in-triangle in xz, then interpolate y.
                    const float d = (b.z - c.z) * (a.x - c.x) + (c.x - b.x) * (a.z - c.z);
                    if (std::fabs(d) < 1e-12f) continue;
                    const float l1 = ((b.z - c.z) * (fp.x - c.x) + (c.x - b.x) * (fp.z - c.z)) / d;
                    const float l2 = ((c.z - a.z) * (fp.x - c.x) + (a.x - c.x) * (fp.z - c.z)) / d;
                    const float l3 = 1.0f - l1 - l2;
                    if (l1 < -1e-6f || l2 < -1e-6f || l3 < -1e-6f) continue;
                    const float y = l1 * a.y + l2 * b.y + l3 * c.y;
                    if (y <= fp.y + 1e-6f && y > best) {
                        best = y;
                        found = true;
                    }
                }
            }
            if (!found)
                return fail_result("rig_ground_align: no ground under foot '" +
                                   scene.nodes[static_cast<size_t>(fi)].name + "' in mesh '" +
                                   mesh_name + "'");
            ground_y.push_back(best);
        }
    } else {
        for (size_t i = 0; i < feet.size(); ++i) ground_y.push_back(plane_y);
    }
    const PoseSnapshot snap = snapshot_pose(scene);
    auto residual = [&]() {
        float worst = 0.0f;
        for (size_t i = 0; i < feet.size(); ++i)
            worst = std::max(worst, std::fabs(world_pos(scene, feet[i]).y - ground_y[i]));
        return worst;
    };
    const float residual_before = residual();
    // Vertical plant: lower/raise the root so the lowest foot touches.
    float min_clearance = 1e9f;
    for (size_t i = 0; i < feet.size(); ++i)
        min_clearance = std::min(min_clearance, world_pos(scene, feet[i]).y - ground_y[i]);
    Node& hips = scene.nodes[static_cast<size_t>(root)];
    hips.pose_loc.y -= min_clearance;
    const float offset = -min_clearance;
    // Tilt: slope between the two most x-separated feet. Try both signs
    // and keep the one with the smaller residual, so a sign error in the
    // tilt convention cannot make the plant worse.
    float tilt_deg = 0.0f;
    std::string tilt_note = "single foot: no tilt defined";
    if (feet.size() >= 2) {
        size_t a = 0, b = 1;
        float widest = 0.0f;
        for (size_t i = 0; i < feet.size(); ++i)
            for (size_t k = i + 1; k < feet.size(); ++k) {
                const float dx = std::fabs(world_pos(scene, feet[i]).x - world_pos(scene, feet[k]).x);
                if (dx > widest) {
                    widest = dx;
                    a = i;
                    b = k;
                }
            }
        if (widest > 1e-6f) {
            const float slope = (ground_y[b] - ground_y[a]) /
                                (world_pos(scene, feet[b]).x - world_pos(scene, feet[a]).x);
            const float ang = std::atan(slope);
            const float base_rot = hips.pose_rot.z;
            hips.pose_rot.z = base_rot + ang * 180.0f / 3.14159265f;
            const float r_plus = residual();
            hips.pose_rot.z = base_rot - ang * 180.0f / 3.14159265f;
            const float r_minus = residual();
            if (r_plus <= r_minus) {
                hips.pose_rot.z = base_rot + ang * 180.0f / 3.14159265f;
                tilt_deg = ang * 180.0f / 3.14159265f;
            } else {
                tilt_deg = -ang * 180.0f / 3.14159265f;
            }
            tilt_note = "tilt from measured slope between feet";
        } else {
            tilt_note = "feet share one x: no tilt defined";
        }
    }
    const float residual_after = residual();
    // The pose change is the op's effect: keep it, but restore the frame.
    scene.frame = snap.frame;
    nlohmann::json per_foot = nlohmann::json::array();
    for (size_t i = 0; i < feet.size(); ++i)
        per_foot.push_back({{"foot", scene.nodes[static_cast<size_t>(feet[i])].name},
                            {"ground_y", ground_y[i]},
                            {"foot_y_after", world_pos(scene, feet[i]).y}});
    nlohmann::json d;
    d["root"] = root_name;
    d["ground"] = mesh_name.empty() ? ("plane y=" + std::to_string(plane_y)) : ("mesh '" + mesh_name + "'");
    d["vertical_offset"] = offset;
    d["tilt_deg"] = tilt_deg;
    d["tilt_note"] = tilt_note;
    d["residual_before"] = residual_before;
    d["residual_after"] = residual_after;
    d["per_foot"] = per_foot;
    return ok_result("planted '" + root_name + "' on the ground (offset " + std::to_string(offset) +
                         ", tilt " + std::to_string(tilt_deg) + " deg, residual " +
                         std::to_string(residual_before) + " -> " + std::to_string(residual_after) + ")",
                     d);
}

// ---------------------------------------------------------------------------
// I10–I13 shared helpers
// ---------------------------------------------------------------------------

namespace {

/// Rotation matrix for a right-handed rotation of `ang` radians about
/// unit `axis`.
Mat4 axis_angle_mat(Vec3 axis, float ang) {
    axis = normalize(axis);
    const float c = std::cos(ang), s = std::sin(ang), t = 1.0f - c;
    Mat4 m = Mat4::identity();
    m.at(0, 0) = t * axis.x * axis.x + c;
    m.at(0, 1) = t * axis.x * axis.y - s * axis.z;
    m.at(0, 2) = t * axis.x * axis.z + s * axis.y;
    m.at(1, 0) = t * axis.y * axis.x + s * axis.z;
    m.at(1, 1) = t * axis.y * axis.y + c;
    m.at(1, 2) = t * axis.y * axis.z - s * axis.x;
    m.at(2, 0) = t * axis.z * axis.x - s * axis.y;
    m.at(2, 1) = t * axis.z * axis.y + s * axis.x;
    m.at(2, 2) = t * axis.z * axis.z + c;
    return m;
}

/// Twist the mid joint of a two-bone chain about the start-to-tip axis
/// so the pole direction moves toward `pole_target` (a world position).
/// Returns the residual angle in degrees between the pole direction and
/// the desired direction after the twist, or -1 when the chain is
/// straight and has no pole vector.
double twist_mid_toward_pole(Scene& s, int start, int mid, int tip, Vec3 pole_target) {
    const Vec3 S = world_pos(s, start);
    const Vec3 M = world_pos(s, mid);
    const Vec3 T = world_pos(s, tip);
    const Vec3 axis = T - S;
    const float axis_len = length(axis);
    if (axis_len < 1e-6f) return -1.0;
    const Vec3 a = axis / axis_len;
    const Vec3 st = T - S;
    const float u = dot(M - S, st) / dot(st, st);
    const Vec3 proj = S + st * u;
    Vec3 pole = M - proj;
    const float pole_len = length(pole);
    if (pole_len < 1e-6f) return -1.0;
    const Vec3 pole_dir = pole / pole_len;
    Vec3 desired = pole_target - proj;
    if (length(desired) < 1e-6f) return -1.0;
    desired = normalize(desired);
    const float c = std::max(-1.0f, std::min(1.0f, dot(pole_dir, desired)));
    const float ang = std::acos(c);
    if (ang < 1e-6f) return 0.0;
    const float sign = dot(cross(pole_dir, desired), a) >= 0.0f ? 1.0f : -1.0f;
    const Mat4 delta = axis_angle_mat(a, sign * ang);
    set_bone_world_rot(s, mid, mul(delta, world_rot(s, mid)));
    // Re-measure the residual.
    const Vec3 M2 = world_pos(s, mid);
    const Vec3 T2 = world_pos(s, tip);
    const Vec3 st2 = T2 - S;
    const float u2 = dot(M2 - S, st2) / dot(st2, st2);
    const Vec3 proj2 = S + st2 * u2;
    Vec3 pole2 = M2 - proj2;
    if (length(pole2) < 1e-6f) return 90.0;
    pole2 = normalize(pole2);
    Vec3 desired2 = pole_target - proj2;
    if (length(desired2) < 1e-6f) return 0.0;
    desired2 = normalize(desired2);
    const float c2 = std::max(-1.0f, std::min(1.0f, dot(pole2, desired2)));
    return static_cast<double>(std::acos(c2) * 180.0f / 3.14159265f);
}

/// Remove foot sliding from a clip in place: shift the root location
/// keys to cancel each slide event, accumulating the correction across
/// a planted run. Returns frames corrected. The clip must be the active
/// clip; the caller snapshots/restores the pose.
int remove_slide(Scene& s, Clip& clip, const std::string& root_name,
                 const std::vector<int>& feet, float rest_y, float threshold,
                 float slide_threshold, int start, int end) {
    const std::map<int, std::vector<Vec3>> pos = sample_feet(s, feet, start, end);
    ensure_root_track_bracket(clip, root_name, start, end);
    // Original root locations, captured before any correction key is
    // written: evaluating the clip inside the loop would read back
    // earlier corrections (interpolated) and double-count them.
    std::map<int, Vec3> orig_root;
    for (int f = start; f <= end; ++f)
        orig_root[f] = eval_track_or_zero(clip, root_name, Channel::Location, f);
    int corrected = 0;
    for (size_t fi = 0; fi < feet.size(); ++fi) {
        Vec3 prev{0, 0, 0};
        bool prev_contact = false;
        Vec3 accum{0, 0, 0};
        Vec3 prev_accum{0, 0, 0};
        for (int f = start; f <= end; ++f) {
            const Vec3 p = pos.at(f)[fi];
            const bool contact = p.y <= rest_y + threshold;
            if (contact && prev_contact) {
                const Vec3 d{p.x - prev.x, 0, p.z - prev.z};
                if (std::sqrt(static_cast<double>(d.x * d.x + d.z * d.z)) > slide_threshold) {
                    accum = accum - d;
                    ++corrected;
                }
            }
            if (!contact) accum = {0, 0, 0};
            // Pin the root key at every frame where the correction
            // differs from the original: a slide correction must HOLD
            // through the following frames (the clip's later root keys
            // would otherwise undo it on the very next frame), and must
            // release cleanly when the foot lifts.
            if (accum.x != 0.0f || accum.z != 0.0f || prev_accum.x != 0.0f ||
                prev_accum.z != 0.0f) {
                const Vec3 cur = orig_root[f];
                set_key(clip, root_name, Channel::Location, f,
                        {cur.x + accum.x, cur.y, cur.z + accum.z});
            }
            prev_accum = accum;
            prev = p;
            prev_contact = contact;
        }
    }
    return corrected;
}

}  // namespace

// ---------------------------------------------------------------------------
// I10 — pole vector and twist for a two-bone chain
// ---------------------------------------------------------------------------

RigiResult rig_pole_vector_op(Scene& scene, const nlohmann::json& op) {
    const std::string tip_name = jstr(op, "tip", "");
    const int tip = tip_name.empty() ? -1 : scene.find_node(tip_name);
    int start = -1, mid = -1;
    if (tip >= 0) {
        mid = scene.nodes[static_cast<size_t>(tip)].parent;
        if (mid >= 0 && scene.nodes[static_cast<size_t>(mid)].type == NodeType::Bone)
            start = scene.nodes[static_cast<size_t>(mid)].parent;
    }
    if (op.contains("start") && op.contains("mid") && op.contains("tip")) {
        start = scene.find_node(jstr(op, "start", ""));
        mid = scene.find_node(jstr(op, "mid", ""));
    }
    if (tip < 0 || mid < 0 || start < 0 ||
        scene.nodes[static_cast<size_t>(mid)].type != NodeType::Bone ||
        scene.nodes[static_cast<size_t>(start)].type != NodeType::Bone)
        return fail_result("rig_pole_vector needs 'tip' naming the end of a two-bone chain "
                           "(or explicit 'start'/'mid'/'tip' bone names)");
    const Vec3 S = world_pos(scene, start);
    const Vec3 M = world_pos(scene, mid);
    const Vec3 T = world_pos(scene, tip);
    const Vec3 st = T - S;
    const float st_len2 = dot(st, st);
    if (st_len2 < 1e-12f)
        return fail_result("rig_pole_vector: chain start and tip coincide; no bend plane");
    const float u = dot(M - S, st) / st_len2;
    const Vec3 proj = S + st * u;
    const Vec3 pole = M - proj;
    const float pole_dist = length(pole);
    if (pole_dist < 1e-6f)
        return fail_result("rig_pole_vector: chain is straight; the pole vector is undefined "
                           "(bend the joint first)");
    const Vec3 pole_dir = pole / pole_dist;
    const Vec3 pole_pos = M + pole;
    const float bend = std::acos(std::max(-1.0f, std::min(1.0f, dot(normalize(S - M), normalize(T - M))))) *
                       180.0f / 3.14159265f;
    const bool apply = jbool(op, "apply", false);
    double residual = -1.0;
    Vec3 desired{0, 0, 0};
    if (apply) {
        if (!op.contains("pole"))
            return fail_result("rig_pole_vector: 'apply' needs a 'pole' target position [x, y, z]");
        desired = jvec3(op, "pole", {0, 0, 0});
        residual = twist_mid_toward_pole(scene, start, mid, tip, desired);
        if (residual < 0.0)
            return fail_result("rig_pole_vector: chain went straight during the twist; "
                               "pole vector undefined");
    }
    nlohmann::json d;
    d["start"] = scene.nodes[static_cast<size_t>(start)].name;
    d["mid"] = scene.nodes[static_cast<size_t>(mid)].name;
    d["tip"] = scene.nodes[static_cast<size_t>(tip)].name;
    d["pole_position"] = {pole_pos.x, pole_pos.y, pole_pos.z};
    d["pole_direction"] = {pole_dir.x, pole_dir.y, pole_dir.z};
    d["pole_distance"] = pole_dist;
    d["bend_angle_deg"] = bend;
    d["applied"] = apply;
    d["residual_angle_deg"] = residual;
    if (apply)
        return ok_result("twisted '" + scene.nodes[static_cast<size_t>(mid)].name + "' toward the pole "
                         "target (bend " + std::to_string(bend) + " deg, residual " +
                         std::to_string(residual) + " deg)",
                         d);
    return ok_result("pole vector for '" + scene.nodes[static_cast<size_t>(tip)].name +
                         "' chain: pole at (" + std::to_string(pole_pos.x) + ", " +
                         std::to_string(pole_pos.y) + ", " + std::to_string(pole_pos.z) +
                         "), bend " + std::to_string(bend) + " deg",
                     d);
}

// ---------------------------------------------------------------------------
// I11 — principled FK/IK blending
// ---------------------------------------------------------------------------

RigiResult rig_fk_ik_blend_op(Scene& scene, const nlohmann::json& op) {
    const std::string tip_name = jstr(op, "tip", "");
    const Vec3 target = jvec3(op, "target", {0, 0, 0});
    const double blend = jnum(op, "blend", 0.5);
    if (tip_name.empty() || !op.contains("target"))
        return fail_result("rig_fk_ik_blend needs 'tip' and 'target' [x, y, z]");
    if (blend < 0.0 || blend > 1.0)
        return fail_result("rig_fk_ik_blend: 'blend' must be between 0 and 1, got " +
                           std::to_string(blend));
    const int tip = scene.find_node(tip_name);
    if (tip < 0) return fail_result("rig_fk_ik_blend: no bone node '" + tip_name + "'");
    const int mid = scene.nodes[static_cast<size_t>(tip)].parent;
    if (mid < 0 || scene.nodes[static_cast<size_t>(mid)].type != NodeType::Bone)
        return fail_result("rig_fk_ik_blend: '" + tip_name + "' has no bone parent to blend");
    const int start = scene.nodes[static_cast<size_t>(mid)].parent;
    if (start < 0 || scene.nodes[static_cast<size_t>(start)].type != NodeType::Bone)
        return fail_result("rig_fk_ik_blend: '" + tip_name + "' is not the tip of a two-bone chain");
    const PoseSnapshot snap = snapshot_pose(scene);
    const Vec3 fk_tip = world_pos(scene, tip);
    const Vec3 fk_start_rot = scene.nodes[static_cast<size_t>(start)].pose_rot;
    const Vec3 fk_mid_rot = scene.nodes[static_cast<size_t>(mid)].pose_rot;
    const Vec3 fk_start_loc = scene.nodes[static_cast<size_t>(start)].pose_loc;
    const Vec3 fk_mid_loc = scene.nodes[static_cast<size_t>(mid)].pose_loc;
    if (!ik_two_bone(scene, tip, target)) {
        restore_pose(scene, snap);
        return fail_result("rig_fk_ik_blend: IK solve failed for '" + tip_name + "'");
    }
    const Vec3 ik_tip = world_pos(scene, tip);
    const Vec3 ik_start_rot = scene.nodes[static_cast<size_t>(start)].pose_rot;
    const Vec3 ik_mid_rot = scene.nodes[static_cast<size_t>(mid)].pose_rot;
    const Vec3 ik_start_loc = scene.nodes[static_cast<size_t>(start)].pose_loc;
    const Vec3 ik_mid_loc = scene.nodes[static_cast<size_t>(mid)].pose_loc;
    const double ik_residual = static_cast<double>(length(ik_tip - target));
    const float b = static_cast<float>(blend);
    auto lerp = [&](Vec3 a, Vec3 c) { return a + (c - a) * b; };
    restore_pose(scene, snap);
    scene.nodes[static_cast<size_t>(start)].pose_rot = lerp(fk_start_rot, ik_start_rot);
    scene.nodes[static_cast<size_t>(mid)].pose_rot = lerp(fk_mid_rot, ik_mid_rot);
    scene.nodes[static_cast<size_t>(start)].pose_loc = lerp(fk_start_loc, ik_start_loc);
    scene.nodes[static_cast<size_t>(mid)].pose_loc = lerp(fk_mid_loc, ik_mid_loc);
    double pole_residual = -1.0;
    if (op.contains("pole")) {
        const Vec3 pole_target = jvec3(op, "pole", {0, 0, 0});
        pole_residual = twist_mid_toward_pole(scene, start, mid, tip, pole_target);
    }
    const Vec3 blended_tip = world_pos(scene, tip);
    scene.frame = snap.frame;
    nlohmann::json d;
    d["tip"] = tip_name;
    d["blend"] = blend;
    d["fk_tip"] = {fk_tip.x, fk_tip.y, fk_tip.z};
    d["ik_tip"] = {ik_tip.x, ik_tip.y, ik_tip.z};
    d["blended_tip"] = {blended_tip.x, blended_tip.y, blended_tip.z};
    d["ik_residual"] = ik_residual;
    d["pole_residual_deg"] = pole_residual;
    d["start_bone"] = scene.nodes[static_cast<size_t>(start)].name;
    d["mid_bone"] = scene.nodes[static_cast<size_t>(mid)].name;
    d["fk_start_rot"] = {fk_start_rot.x, fk_start_rot.y, fk_start_rot.z};
    d["ik_start_rot"] = {ik_start_rot.x, ik_start_rot.y, ik_start_rot.z};
    d["fk_mid_rot"] = {fk_mid_rot.x, fk_mid_rot.y, fk_mid_rot.z};
    d["ik_mid_rot"] = {ik_mid_rot.x, ik_mid_rot.y, ik_mid_rot.z};
    return ok_result("blended '" + tip_name + "' FK/IK at " + std::to_string(blend) + " (tip " +
                         std::to_string(fk_tip.x) + " -> " + std::to_string(blended_tip.x) +
                         " -> " + std::to_string(ik_tip.x) + " on x; IK residual " +
                         std::to_string(ik_residual) + ")",
                     d);
}

// ---------------------------------------------------------------------------
// I12 — normalise and clean skin weights automatically
// ---------------------------------------------------------------------------

RigiResult rig_weight_norm_op(Scene& scene, const nlohmann::json& op) {
    const std::string mesh_name = jstr(op, "mesh", "");
    const float threshold = static_cast<float>(jnum(op, "threshold", 0.01));
    const int iterations = static_cast<int>(jnum(op, "iterations", 1));
    Mesh* mesh = nullptr;
    int mesh_node = -1;
    if (!mesh_name.empty()) {
        const int ni = scene.find_node(mesh_name);
        if (ni < 0 || scene.nodes[static_cast<size_t>(ni)].mesh < 0)
            return fail_result("rig_weight_norm: no mesh node '" + mesh_name + "'");
        mesh_node = ni;
        mesh = &scene.meshes[static_cast<size_t>(scene.nodes[static_cast<size_t>(ni)].mesh)];
    } else {
        for (size_t i = 0; i < scene.nodes.size(); ++i) {
            const Node& n = scene.nodes[i];
            if (n.type == NodeType::Mesh && n.mesh >= 0 &&
                !scene.meshes[static_cast<size_t>(n.mesh)].skin.empty() &&
                !scene.meshes[static_cast<size_t>(n.mesh)].joints.empty()) {
                mesh_node = static_cast<int>(i);
                mesh = &scene.meshes[static_cast<size_t>(n.mesh)];
                break;
            }
        }
        if (!mesh) return fail_result("rig_weight_norm: no skinned mesh in the scene");
    }
    // Diagnose per defect class, the same way rig_check counts them.
    int zero_before = 0, bad_sum_before = 0, bad_joint_before = 0;
    for (size_t i = 0; i < mesh->skin.size() && i < mesh->positions.size(); ++i) {
        const SkinVert& sv = mesh->skin[i];
        if (skin_weight_is_zero(sv)) ++zero_before;
        if (std::fabs(skin_weight_sum(sv) - 1.0f) > 1e-3f) ++bad_sum_before;
        for (int k = 0; k < 4; ++k) {
            if (sv.w[k] <= 1e-6f) continue;
            if (sv.j[k] >= mesh->joints.size()) ++bad_joint_before;
        }
    }
    std::string mode;
    if (zero_before > 0) mode = "all";
    else if (bad_sum_before > 0) mode = "normalise";
    nlohmann::json d;
    d["mesh"] = mesh->name;
    d["zero_weight_before"] = zero_before;
    d["bad_sum_before"] = bad_sum_before;
    d["bad_joint_before"] = bad_joint_before;
    if (mode.empty()) {
        d["mode"] = "none";
        d["changed"] = 0;
        return ok_result("mesh '" + mesh->name + "' is already clean: all weights sum to 1, "
                         "no zero-weight vertices, no bad joints",
                         d);
    }
    WeightReport rep;
    if (!weight_cleanup(scene.world_matrix(mesh_node), *mesh, mode, threshold,
                        iterations, &rep))
        return fail_result("rig_weight_norm: cleanup failed on '" + mesh->name +
                           "' (weights still do not sum to 1 afterwards)");
    int zero_after = 0, bad_sum_after = 0, bad_joint_after = 0;
    for (size_t i = 0; i < mesh->skin.size() && i < mesh->positions.size(); ++i) {
        const SkinVert& sv = mesh->skin[i];
        if (skin_weight_is_zero(sv)) ++zero_after;
        if (std::fabs(skin_weight_sum(sv) - 1.0f) > 1e-3f) ++bad_sum_after;
        for (int k = 0; k < 4; ++k) {
            if (sv.w[k] <= 1e-6f) continue;
            if (sv.j[k] >= mesh->joints.size()) ++bad_joint_after;
        }
    }
    d["mode"] = mode;
    d["zero_weight_after"] = zero_after;
    d["bad_sum_after"] = bad_sum_after;
    d["bad_joint_after"] = bad_joint_after;
    d["verts_changed"] = rep.changed;
    d["pruned"] = rep.pruned;
    d["max_sum_dev_after"] = rep.max_sum_dev_after;
    if (bad_joint_after > 0)
        d["note"] = "weights naming joints that do not exist cannot be fixed by cleanup; "
                    "rebind the mesh to repair them";
    return ok_result("cleaned '" + mesh->name + "' with mode '" + mode + "' (zero-weight " +
                         std::to_string(zero_before) + " -> " + std::to_string(zero_after) +
                         ", bad-sum " + std::to_string(bad_sum_before) + " -> " +
                         std::to_string(bad_sum_after) + ")",
                     d);
}

// ---------------------------------------------------------------------------
// I13 — motion-capture import and cleanup
// ---------------------------------------------------------------------------

RigiResult rig_mocap_import_op(Scene& scene, const nlohmann::json& op) {
    const std::string path = jstr(op, "path", "");
    if (path.empty()) return fail_result("rig_mocap_import needs 'path'");
    const std::string rename = jstr(op, "clip", "");
    const float static_threshold = static_cast<float>(jnum(op, "static_threshold", 0.5));
    const bool slide = jbool(op, "slide", true);
    // Check the rename collision before importing: a failed op must not
    // leave a half-imported clip behind.
    if (!rename.empty() && scene.clip_named(rename))
        return fail_result("rig_mocap_import: a clip named '" + rename + "' already exists");
    const size_t clips_before = scene.clips.size();
    MocapImportStats stats;
    std::string err;
    if (!import_mocap(scene, path, stats, err))
        return fail_result("rig_mocap_import failed: " + err);
    if (scene.clips.size() <= clips_before)
        return fail_result("rig_mocap_import: no clip arrived from '" + path + "'");
    Clip* clip = &scene.clips.back();
    if (!rename.empty()) clip->name = rename;
    // Cleanup 1: drop rotation tracks whose total angular range is under
    // the static threshold — a joint that never moves carries no motion.
    int static_dropped = 0;
    {
        std::vector<Track> kept;
        for (Track& t : clip->tracks) {
            if (t.channel == Channel::Rotation && !t.keys.empty()) {
                Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
                for (const Keyframe& k : t.keys) {
                    lo.x = std::min(lo.x, k.value.x);
                    lo.y = std::min(lo.y, k.value.y);
                    lo.z = std::min(lo.z, k.value.z);
                    hi.x = std::max(hi.x, k.value.x);
                    hi.y = std::max(hi.y, k.value.y);
                    hi.z = std::max(hi.z, k.value.z);
                }
                const float range = std::max({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z});
                if (range < static_threshold) {
                    ++static_dropped;
                    continue;
                }
            }
            kept.push_back(std::move(t));
        }
        clip->tracks = std::move(kept);
    }
    // Cleanup 2: remove foot sliding the same way rig_foot_slide does.
    int slide_frames = 0;
    double slide_before = 0.0, slide_after = 0.0;
    const int root = scene.find_node("Hips");
    if (slide && root >= 0) {
        const std::vector<int> feet = foot_bones(scene, root);
        if (!feet.empty()) {
            const PoseSnapshot snap = snapshot_pose(scene);
            const float rest_y = rest_foot_height(scene, feet);
            const int start = clip->start();
            const int end = clip->end();
            scene.active_clip = scene.find_clip(clip->name);
            const SlideAnalysis before =
                analyse_slide(scene, feet, rest_y, 0.03f, 0.005f, start, end);
            slide_before = before.max_slide;
            slide_frames = remove_slide(scene, *clip, "Hips", feet, rest_y, 0.03f, 0.005f, start, end);
            const SlideAnalysis after =
                analyse_slide(scene, feet, rest_y, 0.03f, 0.005f, start, end);
            slide_after = after.max_slide;
            restore_pose(scene, snap);
        }
    }
    nlohmann::json d;
    d["path"] = path;
    d["clip"] = clip->name;
    d["imported_clips"] = stats.clips;
    d["imported_tracks"] = stats.tracks;
    d["imported_keys"] = stats.keys;
    d["fps"] = stats.fps;
    d["dropped_static_import"] = stats.dropped_static;
    d["static_rotation_tracks_dropped"] = static_dropped;
    d["unmatched"] = stats.unmatched;
    d["slide_corrected_frames"] = slide_frames;
    d["slide_before"] = slide_before;
    d["slide_after"] = slide_after;
    d["final_tracks"] = static_cast<int>(clip->tracks.size());
    d["final_keys"] = clip->key_count();
    return ok_result("imported mocap '" + path + "' as clip '" + clip->name + "' (" +
                         std::to_string(stats.tracks) + " tracks, " + std::to_string(stats.keys) +
                         " keys at " + std::to_string(stats.fps) + " fps; dropped " +
                         std::to_string(static_dropped) + " static rotation track(s), slide " +
                         std::to_string(slide_before) + " -> " + std::to_string(slide_after) + ")",
                     d);
}

// ---------------------------------------------------------------------------
// I14 — pose and motion blending with contact awareness
// ---------------------------------------------------------------------------

RigiResult rig_motion_blend_op(Scene& scene, const nlohmann::json& op) {
    const std::string a_name = jstr(op, "a", "");
    const std::string b_name = jstr(op, "b", "");
    const double weight = jnum(op, "weight", 0.5);
    const bool preserve = jbool(op, "preserve_contacts", true);
    if (a_name.empty() || b_name.empty())
        return fail_result("rig_motion_blend needs 'a' and 'b' clip names");
    if (weight < 0.0 || weight > 1.0)
        return fail_result("rig_motion_blend: 'weight' must be between 0 and 1, got " +
                           std::to_string(weight));
    const Clip* ca = scene.clip_named(a_name);
    const Clip* cb = scene.clip_named(b_name);
    if (!ca) return fail_result("rig_motion_blend: no clip '" + a_name + "'");
    if (!cb) return fail_result("rig_motion_blend: no clip '" + b_name + "'");
    if (ca->tracks.empty() || cb->tracks.empty())
        return fail_result("rig_motion_blend: both clips need tracks");
    const std::string out_name = jstr(op, "out", a_name + "_x_" + b_name);
    if (scene.clip_named(out_name))
        return fail_result("rig_motion_blend: a clip named '" + out_name + "' already exists");
    const int start = std::min(ca->start(), cb->start());
    const int end = std::max(ca->end(), cb->end());
    // Sample frames: the union of both clips' keyframes, plus the ends.
    std::set<int> frames{start, end};
    for (const Clip* c : {ca, cb})
        for (const Track& t : c->tracks)
            for (const Keyframe& k : t.keys) frames.insert(k.frame);
    // Foot contact in the sources, measured before the new clip exists.
    const int root = scene.find_node("Hips");
    std::vector<int> feet;
    float rest_y = 0.0f;
    std::map<int, bool> planted;
    const PoseSnapshot snap = snapshot_pose(scene);
    if (preserve && root >= 0) {
        feet = foot_bones(scene, root);
        if (!feet.empty()) {
            rest_y = rest_foot_height(scene, feet);
            for (const Clip* c : {ca, cb}) {
                scene.active_clip = scene.find_clip(c->name);
                const std::map<int, std::vector<Vec3>> pos =
                    sample_feet(scene, feet, start, end);
                for (int f = start; f <= end; ++f) {
                    float mn = 1e9f;
                    for (const Vec3& p : pos.at(f)) mn = std::min(mn, p.y);
                    if (mn <= rest_y + 0.03f) planted[f] = true;
                }
            }
        }
    }
    restore_pose(scene, snap);
    Clip* out = create_clip(scene, out_name, ca->fps);
    if (!out) return fail_result("rig_motion_blend: could not create clip '" + out_name + "'");
    // create_clip can reallocate scene.clips: re-fetch the sources.
    ca = scene.clip_named(a_name);
    cb = scene.clip_named(b_name);
    if (!ca || !cb) return fail_result("rig_motion_blend: source clip vanished");
    const float wb = static_cast<float>(weight);
    const float wa = 1.0f - wb;
    // Blend every (node, channel) present in either clip. A track present
    // in only one clip is copied unchanged: blending toward zero would
    // drag a bone to the origin, which is not a blend.
    std::set<std::pair<std::string, Channel>> pairs;
    for (const Clip* c : {ca, cb})
        for (const Track& t : c->tracks) pairs.insert({t.node, t.channel});
    int blended_tracks = 0, copied_tracks = 0;
    for (const auto& pr : pairs) {
        const Track* ta = ca->track_for(pr.first, pr.second);
        const Track* tb = cb->track_for(pr.first, pr.second);
        if (ta && tb) ++blended_tracks;
        else ++copied_tracks;
        for (int f : frames) {
            Vec3 v;
            if (ta && tb) {
                v = eval_track_or_zero(*ca, pr.first, pr.second, f) * wa +
                    eval_track_or_zero(*cb, pr.first, pr.second, f) * wb;
            } else if (ta) {
                v = eval_track_or_zero(*ca, pr.first, pr.second, f);
            } else {
                v = eval_track_or_zero(*cb, pr.first, pr.second, f);
            }
            set_key(*out, pr.first, pr.second, f, v);
        }
    }
    int corrected = 0;
    double max_correction = 0.0;
    if (preserve && root >= 0 && !feet.empty() && !planted.empty()) {
        const PoseSnapshot snap2 = snapshot_pose(scene);
        scene.active_clip = scene.find_clip(out_name);
        ensure_root_track_bracket(*out, "Hips", start, end);
        for (int f = start; f <= end; ++f) {
            if (!planted.count(f)) continue;
            apply_frame(scene, f);
            float mn = 1e9f;
            for (int fi : feet) mn = std::min(mn, world_pos(scene, fi).y);
            const double delta = static_cast<double>(rest_y - mn);
            if (std::fabs(delta) > 0.001) {
                const Vec3 cur = eval_track_or_zero(*out, "Hips", Channel::Location, f);
                set_key(*out, "Hips", Channel::Location, f,
                        {cur.x, cur.y + static_cast<float>(delta), cur.z});
                ++corrected;
                max_correction = std::max(max_correction, std::fabs(delta));
            }
        }
        restore_pose(scene, snap2);
    }
    nlohmann::json d;
    d["a"] = a_name;
    d["b"] = b_name;
    d["out"] = out_name;
    d["weight"] = weight;
    d["frames"] = static_cast<int>(frames.size());
    d["blended_tracks"] = blended_tracks;
    d["copied_tracks"] = copied_tracks;
    d["contact_frames"] = static_cast<int>(planted.size());
    d["frames_corrected"] = corrected;
    d["max_correction"] = max_correction;
    return ok_result("blended '" + a_name + "' and '" + b_name + "' into '" + out_name + "' at weight " +
                         std::to_string(weight) + " (" + std::to_string(blended_tracks) +
                         " tracks blended, " + std::to_string(copied_tracks) + " copied, " +
                         std::to_string(corrected) + " contact frames corrected)",
                     d);
}

// ---------------------------------------------------------------------------
// I15 — procedural gait cycles
// ---------------------------------------------------------------------------

RigiResult rig_procedural_gait_op(Scene& scene, const nlohmann::json& op) {
    const std::string root_name = jstr(op, "root", "Hips");
    const std::string gait = lower_str(jstr(op, "gait", "walk"));
    const int cycle = static_cast<int>(jnum(op, "frames", 24));
    const double stride = jnum(op, "stride", 0.6);
    if (gait != "walk" && gait != "run" && gait != "idle")
        return fail_result("rig_procedural_gait: gait must be 'walk', 'run' or 'idle', got '" + gait + "'");
    if (cycle < 4 || cycle > 240)
        return fail_result("rig_procedural_gait: 'frames' must be between 4 and 240, got " +
                           std::to_string(cycle));
    if (stride <= 0.0 || stride > 3.0)
        return fail_result("rig_procedural_gait: 'stride' must be between 0 and 3, got " +
                           std::to_string(stride));
    const int root = scene.find_node(root_name);
    if (root < 0) return fail_result("rig_procedural_gait: no bone node '" + root_name + "'");
    const std::vector<std::string> needed = {"UpperLeg.L", "UpperLeg.R", "LowerLeg.L", "LowerLeg.R",
                                             "Foot.L",    "Foot.R",    "UpperArm.L", "UpperArm.R",
                                             "Forearm.L", "Forearm.R", "Spine"};
    std::vector<std::string> missing;
    for (const auto& n : needed)
        if (scene.find_node(n) < 0) missing.push_back(n);
    if (!missing.empty()) {
        std::string m;
        for (const auto& n : missing) m += n + " ";
        return fail_result("rig_procedural_gait: '" + root_name +
                           "' is not a full biped; missing " + m);
    }
    // Swing amplitude from the stride: the leg sweeps atan(stride/2 / leg)
    // either side of vertical, so the feet land stride apart.
    const float leg_len = scene.nodes[static_cast<size_t>(scene.find_node("UpperLeg.L"))].bone_length +
                          scene.nodes[static_cast<size_t>(scene.find_node("LowerLeg.L"))].bone_length;
    const float swing = gait == "idle"
                            ? 0.0f
                            : std::atan(static_cast<float>(stride) * 0.5f / std::max(leg_len, 0.1f)) *
                                  180.0f / 3.14159265f *
                                  (gait == "run" ? 1.75f : 1.0f);
    const float knee = gait == "run" ? 55.0f : 35.0f;
    const float arm_swing = gait == "run" ? 25.0f : 15.0f;
    const float bob_amp = gait == "run" ? 0.04f : 0.03f;
    const std::string clip_name = jstr(op, "name", gait);
    if (scene.clip_named(clip_name))
        return fail_result("rig_procedural_gait: a clip named '" + clip_name + "' already exists");
    Clip* clip = create_clip(scene, clip_name, 24.0f);
    if (!clip) return fail_result("rig_procedural_gait: could not create clip '" + clip_name + "'");
    const double pi = 3.141592653589793;
    const int phases[5] = {1, 1 + cycle / 4, 1 + cycle / 2, 1 + 3 * cycle / 4, 1 + cycle};
    for (int ph = 0; ph < 5; ++ph) {
        const int f = phases[ph];
        const double p = 2.0 * pi * static_cast<double>(ph) / 4.0;
        const float s = static_cast<float>(std::sin(p));
        if (gait == "idle") {
            set_key(*clip, "Spine", Channel::Rotation, f, {2.0f * s, 0, 0});
            set_key(*clip, "Hips", Channel::Rotation, f, {0, 0, 1.0f * s});
            set_key(*clip, "UpperArm.L", Channel::Rotation, f, {3.0f * s, 0, 0});
            set_key(*clip, "UpperArm.R", Channel::Rotation, f, {3.0f * s, 0, 0});
            set_key(*clip, "Hips", Channel::Location, f, {0, 0.005f * s, 0});
            continue;
        }
        // Legs swing opposite; knees bend while the leg swings forward;
        // the hips bob twice per cycle (lowest at double support).
        set_key(*clip, "UpperLeg.L", Channel::Rotation, f, {-swing * s, 0, 0});
        set_key(*clip, "UpperLeg.R", Channel::Rotation, f, {swing * s, 0, 0});
        set_key(*clip, "LowerLeg.L", Channel::Rotation, f,
                {knee * std::max(0.0f, s), 0, 0});
        set_key(*clip, "LowerLeg.R", Channel::Rotation, f,
                {knee * std::max(0.0f, -s), 0, 0});
        set_key(*clip, "Foot.L", Channel::Rotation, f,
                {-0.5f * knee * std::max(0.0f, s) + 0.3f * swing * s, 0, 0});
        set_key(*clip, "Foot.R", Channel::Rotation, f,
                {-0.5f * knee * std::max(0.0f, -s) - 0.3f * swing * s, 0, 0});
        set_key(*clip, "UpperArm.L", Channel::Rotation, f, {arm_swing * s, 0, 0});
        set_key(*clip, "UpperArm.R", Channel::Rotation, f, {-arm_swing * s, 0, 0});
        set_key(*clip, "Forearm.L", Channel::Rotation, f, {10.0f + 5.0f * s, 0, 0});
        set_key(*clip, "Forearm.R", Channel::Rotation, f, {10.0f - 5.0f * s, 0, 0});
        set_key(*clip, "Spine", Channel::Rotation, f, {3.0f * s, 0, 0});
        const float bob = gait == "run" ? bob_amp * static_cast<float>(std::sin(2.0 * p))
                                        : -bob_amp * static_cast<float>(std::cos(2.0 * p));
        set_key(*clip, "Hips", Channel::Location, f, {0, bob, 0});
    }
    // Measure what the cycle actually does: foot lift and loop closure.
    const PoseSnapshot snap = snapshot_pose(scene);
    const int clip_idx = scene.find_clip(clip_name);
    scene.active_clip = clip_idx;
    const std::vector<int> feet = foot_bones(scene, root);
    const float rest_y = rest_foot_height(scene, feet);
    float max_lift = 0.0f;
    for (int f = 1; f <= 1 + cycle; ++f) {
        apply_frame(scene, f);
        for (int fi : feet) max_lift = std::max(max_lift, world_pos(scene, fi).y - rest_y);
    }
    apply_frame(scene, 1);
    std::vector<Vec3> first;
    for (int fi : feet) first.push_back(world_pos(scene, fi));
    apply_frame(scene, 1 + cycle);
    float closure = 0.0f;
    for (size_t i = 0; i < feet.size(); ++i)
        closure = std::max(closure, length(world_pos(scene, feet[i]) - first[i]));
    restore_pose(scene, snap);
    nlohmann::json d;
    d["clip"] = clip_name;
    d["gait"] = gait;
    d["cycle_frames"] = cycle;
    d["stride"] = stride;
    d["swing_deg"] = swing;
    d["tracks"] = static_cast<int>(clip->tracks.size());
    d["keys"] = clip->key_count();
    d["max_foot_lift"] = max_lift;
    d["loop_closure_error"] = closure;
    return ok_result("generated a " + gait + " cycle as clip '" + clip_name + "' (" +
                         std::to_string(cycle) + " frames, swing " + std::to_string(swing) +
                         " deg, max foot lift " + std::to_string(max_lift) +
                         ", loop closure error " + std::to_string(closure) + ")",
                     d);
}

// ---------------------------------------------------------------------------
// I16 — plan a motion that satisfies a stated goal
// ---------------------------------------------------------------------------

RigiResult rig_motion_plan_op(Scene& scene, const nlohmann::json& op) {
    const nlohmann::json goal = op.contains("goal") && op["goal"].is_object() ? op["goal"] : nlohmann::json();
    const std::string type = lower_str(jstr(goal, "type", ""));
    const int frames = static_cast<int>(jnum(op, "frames", 24));
    if (type.empty())
        return fail_result("rig_motion_plan needs 'goal' with a 'type': reach, move_to, crouch or look_at");
    if (frames < 2 || frames > 240)
        return fail_result("rig_motion_plan: 'frames' must be between 2 and 240, got " +
                           std::to_string(frames));
    const std::string clip_name = jstr(op, "name", "plan");
    if (scene.clip_named(clip_name))
        return fail_result("rig_motion_plan: a clip named '" + clip_name + "' already exists");
    const PoseSnapshot snap = snapshot_pose(scene);
    zero_pose(scene);
    // Start pose: the snapshot's bone poses (usually rest).
    std::map<std::string, Vec3> start_rot, start_loc;
    for (const Node& n : scene.nodes)
        if (n.type == NodeType::Bone) {
            start_rot[n.name] = snap.pose_rot[&n - &scene.nodes[0]];
            start_loc[n.name] = snap.pose_loc[&n - &scene.nodes[0]];
        }
    restore_pose(scene, snap);
    // Solve the goal pose on the live nodes, then record it.
    std::string detail;
    if (type == "reach") {
        const std::string bone = jstr(goal, "bone", "Hand.R");
        if (!goal.contains("target"))
            return fail_result("rig_motion_plan: a 'reach' goal needs 'target' [x, y, z]");
        const Vec3 target = jvec3(goal, "target", {0, 0, 0});
        const int bi = scene.find_node(bone);
        if (bi < 0) return fail_result("rig_motion_plan: no bone '" + bone + "'");
        const PoseSnapshot s2 = snapshot_pose(scene);
        zero_pose(scene);
        if (!ik_two_bone(scene, bi, target)) {
            restore_pose(scene, s2);
            return fail_result("rig_motion_plan: IK solve failed for '" + bone + "'");
        }
        detail = "reach '" + bone + "' to (" + std::to_string(target.x) + ", " +
                 std::to_string(target.y) + ", " + std::to_string(target.z) + ")";
    } else if (type == "move_to" || type == "crouch") {
        const int hips = scene.find_node("Hips");
        if (hips < 0) return fail_result("rig_motion_plan: no 'Hips' bone in the scene");
        const PoseSnapshot s2 = snapshot_pose(scene);
        zero_pose(scene);
        if (type == "move_to") {
            if (!goal.contains("target")) {
                restore_pose(scene, s2);
                return fail_result("rig_motion_plan: a 'move_to' goal needs 'target' [x, y, z]");
            }
            const Vec3 target = jvec3(goal, "target", {0, 0, 0});
            const Vec3 rest = rest_pos(scene, hips);
            scene.nodes[static_cast<size_t>(hips)].pose_loc = target - rest;
            detail = "move Hips to (" + std::to_string(target.x) + ", " + std::to_string(target.y) +
                     ", " + std::to_string(target.z) + ")";
        } else {
            const double height = jnum(goal, "height", -1.0);
            const float rest_y = rest_pos(scene, hips).y;
            if (height < 0.0 || height >= rest_y) {
                restore_pose(scene, s2);
                return fail_result("rig_motion_plan: 'crouch' height must be between 0 and the rest "
                                   "Hips height " + std::to_string(rest_y));
            }
            scene.nodes[static_cast<size_t>(hips)].pose_loc.y =
                static_cast<float>(height) - rest_y;
            detail = "crouch Hips to height " + std::to_string(height);
        }
        const std::vector<int> feet = foot_bones(scene, hips);
        if (!feet.empty()) foot_plant(scene, "feet", rest_foot_height(scene, feet), nullptr);
    } else if (type == "look_at") {
        const std::string bone = jstr(goal, "bone", "Head");
        if (!goal.contains("target"))
            return fail_result("rig_motion_plan: a 'look_at' goal needs 'target' [x, y, z]");
        const Vec3 target = jvec3(goal, "target", {0, 0, 0});
        const int bi = scene.find_node(bone);
        if (bi < 0) return fail_result("rig_motion_plan: no bone '" + bone + "'");
        const PoseSnapshot s2 = snapshot_pose(scene);
        zero_pose(scene);
        const Vec3 head_pos = world_pos(scene, bi);
        const Vec3 fwd = normalize(mat_column(world_rot(scene, bi), 2));
        const Vec3 want = target - head_pos;
        if (length(want) < 1e-6f) {
            restore_pose(scene, s2);
            return fail_result("rig_motion_plan: 'look_at' target is at the bone; no direction");
        }
        set_bone_world_rot(scene, bi, mul(rotation_between(fwd, normalize(want)), world_rot(scene, bi)));
        detail = "look '" + bone + "' at (" + std::to_string(target.x) + ", " +
                 std::to_string(target.y) + ", " + std::to_string(target.z) + ")";
    } else {
        return fail_result("rig_motion_plan: unknown goal type '" + type +
                           "'; use reach, move_to, crouch or look_at");
    }
    // Record the goal pose, then restore the live pose.
    std::map<std::string, Vec3> goal_rot, goal_loc;
    for (const Node& n : scene.nodes)
        if (n.type == NodeType::Bone) {
            goal_rot[n.name] = n.pose_rot;
            goal_loc[n.name] = n.pose_loc;
        }
    restore_pose(scene, snap);
    Clip* clip = create_clip(scene, clip_name, 24.0f);
    if (!clip) return fail_result("rig_motion_plan: could not create clip '" + clip_name + "'");
    int bones_keyed = 0;
    for (const auto& kv : goal_rot) {
        const Vec3 dr = kv.second - start_rot[kv.first];
        const Vec3 dl = goal_loc[kv.first] - start_loc[kv.first];
        if (length(dr) < 1e-6f && length(dl) < 1e-6f) continue;
        ++bones_keyed;
        set_key(*clip, kv.first, Channel::Rotation, 1, start_rot[kv.first]);
        set_key(*clip, kv.first, Channel::Rotation, frames, kv.second);
        if (length(dl) > 1e-6f || length(start_loc[kv.first]) > 1e-6f) {
            set_key(*clip, kv.first, Channel::Location, 1, start_loc[kv.first]);
            set_key(*clip, kv.first, Channel::Location, frames, goal_loc[kv.first]);
        }
    }
    if (bones_keyed == 0) {
        scene.clips.pop_back();
        scene.active_clip = snap.active_clip;
        return fail_result("rig_motion_plan: the goal pose equals the current pose; nothing to plan");
    }
    // Measure the reached error at the final frame.
    const PoseSnapshot snap3 = snapshot_pose(scene);
    scene.active_clip = scene.find_clip(clip_name);
    apply_frame(scene, frames);
    double reached_error = -1.0;
    if (type == "reach") {
        const std::string bone = jstr(goal, "bone", "Hand.R");
        const Vec3 target = jvec3(goal, "target", {0, 0, 0});
        reached_error = static_cast<double>(length(world_pos(scene, scene.find_node(bone)) - target));
    } else if (type == "move_to") {
        const Vec3 target = jvec3(goal, "target", {0, 0, 0});
        reached_error =
            static_cast<double>(length(world_pos(scene, scene.find_node("Hips")) - target));
    } else if (type == "crouch") {
        const double height = jnum(goal, "height", -1.0);
        reached_error =
            std::fabs(static_cast<double>(world_pos(scene, scene.find_node("Hips")).y) - height);
    } else if (type == "look_at") {
        const std::string bone = jstr(goal, "bone", "Head");
        const Vec3 target = jvec3(goal, "target", {0, 0, 0});
        const Vec3 head_pos = world_pos(scene, scene.find_node(bone));
        const Vec3 fwd = normalize(mat_column(world_rot(scene, scene.find_node(bone)), 2));
        const Vec3 want = normalize(target - head_pos);
        reached_error = static_cast<double>(std::acos(std::max(-1.0f, std::min(1.0f, dot(fwd, want)))) *
                                        180.0f / 3.14159265f);
    }
    restore_pose(scene, snap3);
    nlohmann::json d;
    d["clip"] = clip_name;
    d["goal"] = goal;
    d["frames"] = frames;
    d["bones_keyed"] = bones_keyed;
    d["reached_error"] = reached_error;
    return ok_result("planned '" + detail + "' as clip '" + clip_name + "' over " +
                         std::to_string(frames) + " frames (" + std::to_string(bones_keyed) +
                         " bones keyed, reached error " + std::to_string(reached_error) + ")",
                     d);
}

// ---------------------------------------------------------------------------
// I17 — validate a rig and report every problem
// ---------------------------------------------------------------------------

RigiResult rig_validate_op(const Scene& scene, const nlohmann::json& op) {
    const std::string root_name = jstr(op, "root", "");
    std::vector<int> bones;
    if (!root_name.empty()) {
        const int r = scene.find_node(root_name);
        if (r < 0) return fail_result("rig_validate: no bone node '" + root_name + "'");
        bones = collect_bones(scene, r);
    } else {
        for (int i = 0; i < static_cast<int>(scene.nodes.size()); ++i)
            if (scene.nodes[static_cast<size_t>(i)].type == NodeType::Bone) bones.push_back(i);
    }
    if (bones.empty()) return fail_result("rig_validate: no bones in the scene");
    nlohmann::json problems = nlohmann::json::array();
    auto problem = [&](const std::string& severity, const std::string& code, const std::string& bone,
                       const std::string& detail) {
        problems.push_back(
            {{"severity", severity}, {"code", code}, {"bone", bone}, {"detail", detail}});
    };
    int errors = 0, warnings = 0;
    auto count = [&](const std::string& severity) {
        if (severity == "error") ++errors;
        else ++warnings;
    };
    // Duplicate names.
    {
        std::map<std::string, int> seen;
        for (int i : bones) {
            const std::string& n = scene.nodes[static_cast<size_t>(i)].name;
            if (seen.count(n)) {
                problem("error", "duplicate_name", n, "bone name '" + n + "' appears more than once");
                count("error");
            }
            seen[n]++;
        }
    }
    // Orphans and cycles: walk each bone's parent chain to a root.
    for (int i : bones) {
        const std::string& n = scene.nodes[static_cast<size_t>(i)].name;
        std::set<int> chain;
        int cur = i;
        bool ok = false;
        for (int step = 0; step < 1000; ++step) {
            if (chain.count(cur)) break;
            chain.insert(cur);
            const int p = scene.nodes[static_cast<size_t>(cur)].parent;
            if (p < 0) {
                ok = true;
                break;
            }
            if (p >= static_cast<int>(scene.nodes.size())) break;
            if (scene.nodes[static_cast<size_t>(p)].type != NodeType::Bone) {
                ok = true;
                break;
            }
            cur = p;
        }
        if (!ok) {
            problem("error", "orphan_or_cycle", n,
                    "parent chain of '" + n + "' never reaches a root (cycle or broken link)");
            count("error");
        }
    }
    // Zero-length bones.
    for (int i : bones) {
        const Node& n = scene.nodes[static_cast<size_t>(i)];
        if (n.bone_length <= 1e-6f) {
            problem("error", "zero_length", n.name,
                    "bone '" + n.name + "' has length " + std::to_string(n.bone_length));
            count("error");
        }
    }
    // Asymmetric limb pairs (warning: stylised rigs may intend it).
    {
        std::map<std::string, float> left, right;
        for (int i : bones) {
            const std::string& n = scene.nodes[static_cast<size_t>(i)].name;
            if (n.size() > 2 && n.substr(n.size() - 2) == ".L") left[n.substr(0, n.size() - 2)] =
                scene.nodes[static_cast<size_t>(i)].bone_length;
            if (n.size() > 2 && n.substr(n.size() - 2) == ".R") right[n.substr(0, n.size() - 2)] =
                scene.nodes[static_cast<size_t>(i)].bone_length;
        }
        for (const auto& kv : left) {
            auto it = right.find(kv.first);
            if (it == right.end()) continue;
            const float mean = (kv.second + it->second) * 0.5f;
            if (mean <= 0.0f) continue;
            const float diff = std::fabs(kv.second - it->second) / mean;
            if (diff > 0.05f) {
                problem("warning", "asymmetric_limbs", kv.first,
                        "limb '" + kv.first + "' differs left/right by " +
                            std::to_string(diff * 100.0f) + "%");
                count("warning");
            }
        }
    }
    // Missing expected bones for the detected family.
    {
        std::set<std::string> names;
        for (int i : bones) names.insert(scene.nodes[static_cast<size_t>(i)].name);
        auto has = [&](const std::string& n) { return names.count(n) > 0; };
        std::vector<std::string> expected;
        if (has("Hand.L") || has("Hand.R"))
            expected = {"Hips", "Spine", "Chest", "Neck", "Head", "Hand.L", "Hand.R", "Foot.L", "Foot.R"};
        else if (has("Tail"))
            expected = {"Hips", "Chest", "Neck", "Head", "Tail"};
        for (const auto& e : expected)
            if (!has(e)) {
                problem("error", "missing_bone", e, "expected bone '" + e + "' is absent");
                count("error");
            }
    }
    // Skin weights and unbound bones, only when a skinned mesh exists.
    // A bare rig has no mesh to bind to, so unbound bones are not a
    // defect there; the check is skipped and the skip is reported.
    bool weight_checked = false;
    {
        RigCheck rep;
        const bool okk = rig_check(scene, &rep);
        if (rep.meshes > 0) {
            weight_checked = true;
            if (rep.bad_sum > 0) {
                problem("error", "bad_weight_sum", "",
                        std::to_string(rep.bad_sum) + " vertices have skin weights that do not sum to 1");
                count("error");
            }
            if (rep.zero_weight > 0) {
                problem("error", "zero_weight", "",
                        std::to_string(rep.zero_weight) + " vertices have no skin weight at all");
                count("error");
            }
            if (rep.bad_joint > 0) {
                problem("error", "bad_joint", "",
                        std::to_string(rep.bad_joint) + " weight slots name a joint that does not exist");
                count("error");
            }
            if (rep.unbound_bones > 0) {
                problem("warning", "unbound_bones", "",
                        std::to_string(rep.unbound_bones) + " bone(s) are bound to no skinned mesh");
                count("warning");
            }
            (void)okk;
        }
    }
    // Controls whose bone is gone.
    for (int i = 0; i < static_cast<int>(scene.nodes.size()); ++i) {
        const Node& n = scene.nodes[static_cast<size_t>(i)];
        if (n.type != NodeType::Empty || n.name.rfind("CTRL_", 0) != 0) continue;
        if (scene.find_node(n.name.substr(5)) < 0) {
            problem("error", "dangling_control", n.name,
                    "control '" + n.name + "' drives a bone that does not exist");
            count("error");
        }
    }
    nlohmann::json d;
    d["bones"] = static_cast<int>(bones.size());
    d["problems"] = problems;
    d["errors"] = errors;
    d["warnings"] = warnings;
    d["weight_checked"] = weight_checked;
    d["valid"] = errors == 0;
    return ok_result("validated " + std::to_string(bones.size()) + " bone(s): " +
                         std::to_string(errors) + " error(s), " + std::to_string(warnings) +
                         " warning(s)" + (weight_checked ? "" : " (no skinned mesh: weight checks skipped)"),
                     d);
}

// ---------------------------------------------------------------------------
// I18 — explain which solver produced a pose and why
// ---------------------------------------------------------------------------

RigiResult rig_solve_report_op(Scene& scene, const nlohmann::json& op) {
    const std::string target = jstr(op, "target", "");
    const int frame = op.contains("frame") && op["frame"].is_number()
                          ? static_cast<int>(op["frame"].get<float>())
                          : -1;
    const PoseSnapshot snap = snapshot_pose(scene);
    if (frame >= 0 && scene.active()) apply_frame(scene, frame);
    // Constraints: re-run the pipeline and record per-constraint outcome.
    nlohmann::json constraints = nlohmann::json::array();
    for (const Constraint& c : scene.constraints) {
        const bool has_target = scene.find_node(c.target) >= 0;
        const bool has_source = scene.find_node(c.source) >= 0;
        std::string status, reason;
        if (!has_target) {
            status = "skipped";
            reason = "target bone '" + c.target + "' does not exist";
        } else if (!has_source) {
            status = "skipped";
            reason = "source node '" + c.source + "' does not exist";
        } else {
            status = "applied";
            reason = "target and source both exist";
        }
        const char* type_name = c.type == ConstraintType::Parent   ? "parent"
                                : c.type == ConstraintType::Point ? "point"
                                : c.type == ConstraintType::Orient ? "orient"
                                                                  : "aim";
        constraints.push_back({{"name", c.name},
                               {"type", type_name},
                               {"target", c.target},
                               {"source", c.source},
                               {"weight", c.weight},
                               {"status", status},
                               {"reason", reason}});
    }
    int skipped = 0;
    const int applied = apply_constraints(scene, &skipped);
    // IK residuals: for each chain tip with a control, solve toward the
    // control and measure what is left.
    nlohmann::json ik = nlohmann::json::array();
    for (int i = 0; i < static_cast<int>(scene.nodes.size()); ++i) {
        const Node& n = scene.nodes[static_cast<size_t>(i)];
        if (n.type != NodeType::Bone) continue;
        const int mid = n.parent;
        if (mid < 0 || scene.nodes[static_cast<size_t>(mid)].type != NodeType::Bone) continue;
        const int start = scene.nodes[static_cast<size_t>(mid)].parent;
        if (start < 0 || scene.nodes[static_cast<size_t>(start)].type != NodeType::Bone) continue;
        const int ci = scene.find_node("CTRL_" + n.name);
        if (ci < 0) continue;
        const Vec3 goal = world_pos(scene, ci);
        const bool solved = ik_two_bone(scene, i, goal);
        const double residual = static_cast<double>(length(world_pos(scene, i) - goal));
        ik.push_back({{"tip", n.name},
                      {"control", "CTRL_" + n.name},
                      {"solved", solved},
                      {"residual", residual},
                      {"converged", solved && residual < 0.01}});
    }
    // Pose provenance per bone: clip track, constraint, manual pose, rest.
    nlohmann::json provenance = nlohmann::json::array();
    const Clip* active = scene.active();
    auto bone_list = [&]() {
        std::vector<int> out;
        if (!target.empty()) {
            const int t = scene.find_node(target);
            if (t >= 0) out.push_back(t);
        } else {
            for (int i = 0; i < static_cast<int>(scene.nodes.size()); ++i)
                if (scene.nodes[static_cast<size_t>(i)].type == NodeType::Bone) out.push_back(i);
        }
        return out;
    };
    for (int i : bone_list()) {
        const Node& n = scene.nodes[static_cast<size_t>(i)];
        std::string source = "rest";
        std::string detail = "no pose, no track, no constraint";
        if (active && (active->track_for(n.name, Channel::Rotation) ||
                       active->track_for(n.name, Channel::Location))) {
            source = "clip";
            detail = "active clip '" + active->name + "' drives '" + n.name + "'";
            if (frame >= 0) {
                const Vec3 rv = eval_track_or_zero(*active, n.name, Channel::Rotation, frame);
                detail += " (rotation at frame " + std::to_string(frame) + ": " +
                          std::to_string(rv.x) + ", " + std::to_string(rv.y) + ", " +
                          std::to_string(rv.z) + ")";
            }
        } else {
            for (const Constraint& c : scene.constraints)
                if (c.target == n.name) {
                    source = "constraint";
                    detail = "constraint '" + c.name + "' drives '" + n.name + "'";
                    break;
                }
            if (source == "rest" && (length(n.pose_rot) > 1e-6f || length(n.pose_loc) > 1e-6f)) {
                source = "manual";
                detail = "hand-authored pose (rotation " + std::to_string(n.pose_rot.x) + ", " +
                         std::to_string(n.pose_rot.y) + ", " + std::to_string(n.pose_rot.z) + ")";
            }
        }
        provenance.push_back({{"bone", n.name},
                              {"source", source},
                              {"detail", detail},
                              {"pose_rot", {n.pose_rot.x, n.pose_rot.y, n.pose_rot.z}},
                              {"pose_loc", {n.pose_loc.x, n.pose_loc.y, n.pose_loc.z}}});
    }
    restore_pose(scene, snap);
    nlohmann::json d;
    d["target"] = target;
    d["frame"] = frame;
    d["constraints_applied"] = applied;
    d["constraints_skipped"] = skipped;
    d["constraints"] = constraints;
    d["ik"] = ik;
    d["provenance"] = provenance;
    return ok_result("solve report: " + std::to_string(applied) + " constraint(s) applied, " +
                         std::to_string(skipped) + " skipped, " + std::to_string(ik.size()) +
                         " IK chain(s) measured, " + std::to_string(provenance.size()) +
                         " bone(s) traced",
                     d);
}

}  // namespace kiln
