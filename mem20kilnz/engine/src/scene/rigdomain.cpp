#include "rigdomain.hpp"

#include "scene.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <set>
#include <utility>

namespace kiln {
namespace {

using nlohmann::json;

RigDomainResult fail(const std::string& m) {
    RigDomainResult r;
    r.ok = false;
    r.message = m;
    return r;
}
RigDomainResult ok(json data, const std::string& m = "") {
    RigDomainResult r;
    r.ok = true;
    r.message = m;
    r.data = std::move(data);
    return r;
}
double num(const json& op, const char* k, double d) {
    return op.contains(k) && op[k].is_number() ? op[k].get<double>() : d;
}
std::string str(const json& op, const char* k, const std::string& d = "") {
    return op.contains(k) && op[k].is_string() ? op[k].get<std::string>() : d;
}
json v3(Vec3 v) { return {v.x, v.y, v.z}; }
constexpr double kPi = 3.14159265358979323846;

Vec3 origin_of(const Mat4& m) { return {m.at(0, 3), m.at(1, 3), m.at(2, 3)}; }

// Angle in degrees of R_a^T * R_b (rotation parts only).
double rotation_delta_deg(const Mat4& a, const Mat4& b) {
    Mat4 ra = mat_rotation_part(a), rb = mat_rotation_part(b);
    double trace = 0.0;
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) trace += ra.at(c, r) * rb.at(c, r);
    double cs = std::max(-1.0, std::min(1.0, (trace - 1.0) / 2.0));
    return std::acos(cs) * 180.0 / kPi;
}

const char* constraint_type_name(ConstraintType t) {
    switch (t) {
        case ConstraintType::Parent: return "parent";
        case ConstraintType::Point: return "point";
        case ConstraintType::Orient: return "orient";
        case ConstraintType::Aim: return "aim";
    }
    return "unknown";
}

std::vector<int> bone_indices(const Scene& s) {
    std::vector<int> out;
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i)
        if (s.nodes[static_cast<size_t>(i)].type == NodeType::Bone) out.push_back(i);
    return out;
}

int first_bone_child(const Scene& s, int bone) {
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i)
        if (s.nodes[static_cast<size_t>(i)].parent == bone &&
            s.nodes[static_cast<size_t>(i)].type == NodeType::Bone)
            return i;
    return -1;
}

const Clip* resolve_clip(const Scene& s, const json& op, const char* opn,
                         std::string& err, const char* field = "clip") {
    std::string name = str(op, field);
    if (name.empty() && std::string(field) == "clip") name = str(op, "name");
    if (!name.empty()) {
        const Clip* c = s.clip_named(name);
        if (!c) err = std::string(opn) + ": no clip named '" + name + "'";
        return c;
    }
    if (const Clip* c = s.active()) return c;
    if (s.clips.size() == 1) return &s.clips[0];
    err = s.clips.empty()
              ? std::string(opn) + ": no clips exist (fix: clip_create + key)"
              : std::string(opn) + ": 'clip' is required (" +
                    std::to_string(s.clips.size()) + " clips exist)";
    return nullptr;
}

// World matrix at a sampled frame, apply_frame semantics: a bone's
// sampled location/rotation drive pose_loc/pose_rot; other nodes take
// translation/rotation_deg directly.
Mat4 world_at_sample(const Scene& s, int index,
                     const std::map<std::string, AnimSample>& samples,
                     std::map<int, Mat4>& cache) {
    auto it = cache.find(index);
    if (it != cache.end()) return it->second;
    const Node& n = s.nodes[static_cast<size_t>(index)];
    Vec3 t = n.translation, r = n.rotation_deg, sc = n.scale;
    Vec3 pl = n.pose_loc, pr = n.pose_rot;
    auto sit = samples.find(n.name);
    if (sit != samples.end()) {
        if (n.type == NodeType::Bone) {
            if (sit->second.has_location) pl = sit->second.location;
            if (sit->second.has_rotation) pr = sit->second.rotation_deg;
        } else {
            if (sit->second.has_location) t = sit->second.location;
            if (sit->second.has_rotation) r = sit->second.rotation_deg;
            if (sit->second.has_scale) sc = sit->second.scale;
        }
    }
    Mat4 local = trs(t, r, sc);
    if (n.type == NodeType::Bone) local = mul(local, trs(pl, pr, {1, 1, 1}));
    Mat4 w = local;
    if (n.parent >= 0 && n.parent != index &&
        n.parent < static_cast<int>(s.nodes.size()))
        w = mul(world_at_sample(s, n.parent, samples, cache), local);
    cache[index] = w;
    return w;
}

constexpr int kMaxSpan = 10000;

// Sampled world origins of one node over a clip's integer frames.
bool sample_path(const Scene& s, const Clip& c, int node,
                 std::vector<Vec3>& out, std::string& err, const char* opn) {
    if (c.tracks.empty()) {
        err = std::string(opn) + ": clip '" + c.name + "' has no tracks";
        return false;
    }
    if (c.end() - c.start() > kMaxSpan) {
        err = std::string(opn) + ": clip '" + c.name + "' spans " +
              std::to_string(c.end() - c.start()) + " frames, over the " +
              std::to_string(kMaxSpan) + " frame sampling cap";
        return false;
    }
    for (int f = c.start(); f <= c.end(); ++f) {
        std::vector<std::pair<std::string, AnimSample>> raw;
        sample_clip_full(c, f, raw);
        std::map<std::string, AnimSample> samples(raw.begin(), raw.end());
        std::map<int, Mat4> cache;
        out.push_back(origin_of(world_at_sample(s, node, samples, cache)));
    }
    return true;
}

struct StackHealth {
    int total = 0, dangling = 0, duplicates = 0, conflicts = 0, bad_weight = 0;
    json issues = json::array();
};

StackHealth stack_health(const Scene& s) {
    StackHealth h;
    h.total = static_cast<int>(s.constraints.size());
    std::set<std::string> seen;
    std::map<std::string, int> full_weight_targets;
    for (const Constraint& c : s.constraints) {
        int ti = s.find_node(c.target), si = s.find_node(c.source);
        bool target_ok = ti >= 0 &&
            s.nodes[static_cast<size_t>(ti)].type == NodeType::Bone;
        if (!target_ok || si < 0) {
            ++h.dangling;
            h.issues.push_back({{"issue", "dangling_constraint"},
                                {"constraint", c.name},
                                {"target", c.target}, {"source", c.source},
                                {"target_resolves", target_ok},
                                {"source_resolves", si >= 0}});
        }
        std::string key = c.target + "|" + constraint_type_name(c.type) + "|" +
                          c.source;
        if (!seen.insert(key).second) {
            ++h.duplicates;
            h.issues.push_back({{"issue", "duplicate_constraint"},
                                {"constraint", c.name}, {"target", c.target},
                                {"type", constraint_type_name(c.type)},
                                {"source", c.source}});
        }
        if (!(c.weight >= 0.0f && c.weight <= 1.0f)) {
            ++h.bad_weight;
            h.issues.push_back({{"issue", "weight_out_of_range"},
                                {"constraint", c.name}, {"weight", c.weight}});
        }
        if (c.weight >= 0.999f) ++full_weight_targets[c.target];
    }
    for (const auto& kv : full_weight_targets)
        if (kv.second > 1) {
            ++h.conflicts;
            h.issues.push_back({{"issue", "conflicting_full_weight"},
                                {"target", kv.first}, {"count", kv.second}});
        }
    return h;
}

}  // namespace

RigDomainResult constraint_offset_report_op(const Scene& s, const json& op) {
    double tol = num(op, "tolerance", 0.01);
    if (!(tol > 0.0))
        return fail("constraint_offset_report: tolerance must be positive");
    std::string only = str(op, "constraint");
    json rows = json::array();
    int measured = 0, over = 0;
    double worst_pos = 0.0, worst_rot = 0.0;
    std::string worst_name;
    for (const Constraint& c : s.constraints) {
        if (!only.empty() && c.name != only) continue;
        int ti = s.find_node(c.target), si = s.find_node(c.source);
        json row = {{"constraint", c.name},
                    {"type", constraint_type_name(c.type)},
                    {"target", c.target}, {"source", c.source},
                    {"weight", c.weight}};
        if (ti < 0 || si < 0 ||
            s.nodes[static_cast<size_t>(ti)].type != NodeType::Bone) {
            row["resolves"] = false;
            rows.push_back(row);
            continue;
        }
        Mat4 tw = s.world_matrix(ti), sw = s.world_matrix(si);
        double pos = length(origin_of(tw) - origin_of(sw));
        double rot = rotation_delta_deg(tw, sw);
        // Calibration error is judged on the channels the type drives:
        // point on position, orient/aim on rotation, parent on both.
        double err = c.type == ConstraintType::Point ? pos
                     : c.type == ConstraintType::Orient ||
                               c.type == ConstraintType::Aim
                           ? rot / 180.0
                           : std::max(pos, rot / 180.0);
        bool calibrated = err <= tol;
        row["resolves"] = true;
        row["position_offset"] = pos;
        row["rotation_offset_deg"] = rot;
        row["calibration_error"] = err;
        row["calibrated"] = calibrated;
        rows.push_back(row);
        ++measured;
        if (!calibrated) ++over;
        if (pos > worst_pos) { worst_pos = pos; worst_name = c.name; }
        worst_rot = std::max(worst_rot, rot);
    }
    if (!only.empty() && rows.empty())
        return fail("constraint_offset_report: no constraint named '" + only + "'");
    return ok({{"constraints", rows},
               {"measured", measured},
               {"over_tolerance", over},
               {"tolerance", tol},
               {"worst_position_offset", worst_pos},
               {"worst_rotation_offset_deg", worst_rot},
               {"worst_constraint", worst_name},
               {"model", "measured world offset target-vs-source; "
                         "calibration error on driven channels "
                         "(rotation normalized by 180 deg)"}});
}

RigDomainResult constraint_stack_report_op(const Scene& s, const json& op) {
    (void)op;
    StackHealth h = stack_health(s);
    return ok({{"total", h.total}, {"dangling", h.dangling},
               {"duplicates", h.duplicates}, {"conflicts", h.conflicts},
               {"bad_weight", h.bad_weight}, {"issues", h.issues},
               {"healthy", h.dangling == 0 && h.duplicates == 0 &&
                               h.conflicts == 0 && h.bad_weight == 0}});
}

RigDomainResult constraint_stack_repair_op(Scene& s, const json& op) {
    (void)op;
    StackHealth before = stack_health(s);
    std::vector<Constraint> kept;
    std::set<std::string> seen;
    json removed = json::array();
    for (Constraint& c : s.constraints) {
        int ti = s.find_node(c.target), si = s.find_node(c.source);
        bool target_ok = ti >= 0 &&
            s.nodes[static_cast<size_t>(ti)].type == NodeType::Bone;
        std::string key = c.target + "|" + constraint_type_name(c.type) + "|" +
                          c.source;
        if (!target_ok || si < 0) {
            removed.push_back({{"constraint", c.name}, {"reason", "dangling"}});
            continue;
        }
        if (!seen.insert(key).second) {
            removed.push_back({{"constraint", c.name}, {"reason", "duplicate"}});
            continue;
        }
        if (!(c.weight >= 0.0f && c.weight <= 1.0f))
            c.weight = std::max(0.0f, std::min(1.0f, c.weight));
        kept.push_back(c);
    }
    s.constraints = kept;
    StackHealth after = stack_health(s);
    return ok({{"before", before.total}, {"after", after.total},
               {"removed", removed},
               {"removed_count", static_cast<int>(removed.size())},
               {"conflicts_remaining", after.conflicts},
               {"note", "conflicting full-weight constraints are named, "
                        "not removed: which one wins is an authoring "
                        "decision, not a repair"}});
}

RigDomainResult pose_delta_report_op(const Scene& s, const json& op) {
    double threshold = num(op, "threshold_deg", 1.0);
    if (!(threshold >= 0.0))
        return fail("pose_delta_report: threshold_deg must be >= 0");
    json rows = json::array();
    double max_rot = 0.0, sum_rot = 0.0, max_loc = 0.0;
    std::string worst;
    int posed = 0;
    for (int i : bone_indices(s)) {
        const Node& n = s.nodes[static_cast<size_t>(i)];
        double rot = length(n.pose_rot);
        double loc = length(n.pose_loc);
        max_loc = std::max(max_loc, loc);
        if (rot > max_rot) { max_rot = rot; worst = n.name; }
        sum_rot += rot;
        if (rot > threshold || loc > 1e-6) {
            ++posed;
            rows.push_back({{"bone", n.name}, {"pose_rot_deg", v3(n.pose_rot)},
                            {"rotation_magnitude_deg", rot},
                            {"pose_loc", v3(n.pose_loc)},
                            {"location_magnitude", loc}});
        }
    }
    int bones = static_cast<int>(bone_indices(s).size());
    return ok({{"bones", bones}, {"posed_bones", posed},
               {"max_rotation_deg", max_rot},
               {"mean_rotation_deg", bones ? sum_rot / bones : 0.0},
               {"max_location_offset", max_loc},
               {"worst_bone", worst}, {"threshold_deg", threshold},
               {"posed", rows},
               {"model", "pose channel magnitudes vs rest; Euler "
                         "magnitude, not geodesic angle"}});
}

RigDomainResult pose_commit_rest_op(Scene& s, const json& op) {
    std::string only = str(op, "target");
    std::vector<int> targets;
    for (int i : bone_indices(s)) {
        if (!only.empty() && s.nodes[static_cast<size_t>(i)].name != only)
            continue;
        targets.push_back(i);
    }
    if (!only.empty() && targets.empty())
        return fail("pose_commit_rest: no bone named '" + only + "'");
    for (int i : targets) {
        const Node& n = s.nodes[static_cast<size_t>(i)];
        if (std::fabs(n.scale.x - 1.0f) > 1e-6f ||
            std::fabs(n.scale.y - 1.0f) > 1e-6f ||
            std::fabs(n.scale.z - 1.0f) > 1e-6f)
            return fail("pose_commit_rest: bone '" + n.name +
                        "' has non-unit rest scale; committing would "
                        "shear children, refused by name");
    }
    std::map<std::string, Vec3> before;
    for (int i : bone_indices(s))
        before[s.nodes[static_cast<size_t>(i)].name] =
            origin_of(s.world_matrix(i));
    int committed = 0;
    for (int i : targets) {
        Node& n = s.nodes[static_cast<size_t>(i)];
        if (length(n.pose_rot) < 1e-9f && length(n.pose_loc) < 1e-9f) continue;
        Mat4 rest = trs(n.translation, n.rotation_deg, {1, 1, 1});
        Mat4 merged = mul(rest, trs(n.pose_loc, n.pose_rot, {1, 1, 1}));
        n.translation = origin_of(merged);
        n.rotation_deg = mat_to_euler_xyz(mat_rotation_part(merged));
        n.pose_loc = {0, 0, 0};
        n.pose_rot = {0, 0, 0};
        ++committed;
    }
    double max_drift = 0.0;
    std::string drift_bone;
    for (int i : bone_indices(s)) {
        double d = length(origin_of(s.world_matrix(i)) -
                          before[s.nodes[static_cast<size_t>(i)].name]);
        if (d > max_drift) {
            max_drift = d;
            drift_bone = s.nodes[static_cast<size_t>(i)].name;
        }
    }
    // Inverse-bind matrices derive from rest; recompute so skinning
    // follows the new rest instead of silently stale-binding.
    int rebinds = 0;
    for (Mesh& m : s.meshes) {
        if (m.joints.empty() || m.inv_bind.size() != m.joints.size()) continue;
        for (size_t j = 0; j < m.joints.size(); ++j) {
            int ji = m.joints[j];
            if (ji < 0 || ji >= static_cast<int>(s.nodes.size())) continue;
            m.inv_bind[j] = invert_affine(s.rest_matrix(ji));
            ++rebinds;
        }
        m.joint_positions.clear();
        for (int ji : m.joints)
            m.joint_positions.push_back(
                ji >= 0 && ji < static_cast<int>(s.nodes.size())
                    ? origin_of(s.rest_matrix(ji))
                    : Vec3{0, 0, 0});
    }
    return ok({{"committed", committed},
               {"bones_considered", static_cast<int>(targets.size())},
               {"max_world_drift", max_drift},
               {"drift_bone", drift_bone},
               {"inv_bind_recomputed", rebinds},
               {"model", "rest := rest * pose per bone, pose zeroed; "
                         "world origins re-measured, drift reported"}});
}

namespace {

// Two-bone chain geometry for a tip: root/mid/tip world origins and
// segment lengths from rest child offsets (what IK can actually span).
struct Chain {
    int root = -1, mid = -1, tip = -1;
    double upper = 0.0, lower = 0.0;
    Vec3 root_pos, mid_pos, tip_pos;
    bool valid = false;
    std::string why;
};

Chain chain_for(const Scene& s, int tip) {
    Chain ch;
    ch.tip = tip;
    if (tip < 0 || s.nodes[static_cast<size_t>(tip)].type != NodeType::Bone) {
        ch.why = "not a bone";
        return ch;
    }
    ch.mid = s.nodes[static_cast<size_t>(tip)].parent;
    if (ch.mid < 0 ||
        s.nodes[static_cast<size_t>(ch.mid)].type != NodeType::Bone) {
        ch.why = "parent is not a bone (no two-bone chain)";
        return ch;
    }
    ch.root = s.nodes[static_cast<size_t>(ch.mid)].parent;
    if (ch.root < 0 ||
        s.nodes[static_cast<size_t>(ch.root)].type != NodeType::Bone) {
        ch.why = "grandparent is not a bone (no two-bone chain)";
        return ch;
    }
    ch.upper = length(s.nodes[static_cast<size_t>(ch.mid)].translation);
    ch.lower = length(s.nodes[static_cast<size_t>(tip)].translation);
    ch.root_pos = origin_of(s.world_matrix(ch.root));
    ch.mid_pos = origin_of(s.world_matrix(ch.mid));
    ch.tip_pos = origin_of(s.world_matrix(tip));
    ch.valid = ch.upper > 1e-9 && ch.lower > 1e-9;
    if (!ch.valid) ch.why = "zero-length chain segment";
    return ch;
}

double bend_angle_deg(const Chain& ch) {
    Vec3 a = ch.mid_pos - ch.root_pos, b = ch.tip_pos - ch.mid_pos;
    if (length(a) < 1e-9f || length(b) < 1e-9f) return 0.0;
    double cs = std::max(-1.0, std::min(1.0, static_cast<double>(
        dot(normalize(a), normalize(b)))));
    return std::acos(cs) * 180.0 / kPi;
}

}  // namespace

RigDomainResult ik_reach_report_op(const Scene& s, const json& op) {
    std::string target = str(op, "target");
    if (target.empty()) target = str(op, "bone");
    int tip = target.empty() ? -1 : s.find_node(target);
    if (tip < 0)
        return fail("ik_reach_report: 'target' must name a tip bone");
    Chain ch = chain_for(s, tip);
    if (!ch.valid)
        return fail("ik_reach_report: '" + target + "' " + ch.why);
    Vec3 at = ch.tip_pos;
    if (op.contains("at") && op["at"].is_array() && op["at"].size() == 3)
        at = {op["at"][0].get<float>(), op["at"][1].get<float>(),
              op["at"][2].get<float>()};
    double dist = length(at - ch.root_pos);
    double reach = ch.upper + ch.lower;
    double inner = std::fabs(ch.upper - ch.lower);
    // Law of cosines: interior angle at the mid joint for this distance.
    double cs = (ch.upper * ch.upper + ch.lower * ch.lower - dist * dist) /
                (2.0 * ch.upper * ch.lower);
    cs = std::max(-1.0, std::min(1.0, cs));
    double interior = std::acos(cs) * 180.0 / kPi;
    return ok({{"tip", target},
               {"root", s.nodes[static_cast<size_t>(ch.root)].name},
               {"mid", s.nodes[static_cast<size_t>(ch.mid)].name},
               {"upper_length", ch.upper}, {"lower_length", ch.lower},
               {"max_reach", reach}, {"min_reach", inner},
               {"target_point", v3(at)}, {"distance", dist},
               {"reachable", dist <= reach && dist >= inner},
               {"stretch_ratio", reach > 0 ? dist / reach : 0.0},
               {"headroom", reach - dist},
               {"required_bend_deg", 180.0 - interior},
               {"current_bend_deg", bend_angle_deg(ch)},
               {"model", "segment lengths from rest child offsets; "
                         "bend from law of cosines"}});
}

RigDomainResult ik_chain_audit_op(const Scene& s, const json& op) {
    double straight_deg = num(op, "straight_threshold_deg", 5.0);
    if (!(straight_deg >= 0.0 && straight_deg <= 180.0))
        return fail("ik_chain_audit: straight_threshold_deg must be 0..180");
    json rows = json::array(), issues = json::array();
    int chains = 0;
    for (int i : bone_indices(s)) {
        const std::string& name = s.nodes[static_cast<size_t>(i)].name;
        bool tip_like = name.rfind("Hand.", 0) == 0 ||
                        name.rfind("Foot.", 0) == 0 ||
                        name.rfind("WingTip.", 0) == 0 || name == "TailTip";
        if (!tip_like) continue;
        Chain ch = chain_for(s, i);
        json row = {{"tip", name}, {"valid_chain", ch.valid}};
        if (!ch.valid) {
            row["why"] = ch.why;
            issues.push_back({{"issue", "broken_chain"}, {"tip", name},
                              {"why", ch.why}});
            rows.push_back(row);
            continue;
        }
        ++chains;
        double bend = bend_angle_deg(ch);
        double dist = length(ch.tip_pos - ch.root_pos);
        double reach = ch.upper + ch.lower;
        bool straight = bend < straight_deg;
        row["root"] = s.nodes[static_cast<size_t>(ch.root)].name;
        row["mid"] = s.nodes[static_cast<size_t>(ch.mid)].name;
        row["max_reach"] = reach;
        row["current_distance"] = dist;
        row["extension_ratio"] = reach > 0 ? dist / reach : 0.0;
        row["bend_deg"] = bend;
        row["near_straight"] = straight;
        row["pole_defined"] = !straight;
        if (straight)
            issues.push_back({{"issue", "near_straight_singularity_risk"},
                              {"tip", name}, {"bend_deg", bend}});
        rows.push_back(row);
    }
    return ok({{"chains", chains}, {"tips", rows}, {"issues", issues},
               {"straight_threshold_deg", straight_deg},
               {"healthy", issues.empty()},
               {"model", "Hand/Foot/WingTip/TailTip two-bone chains; "
                         "near-straight = pole direction undefined"}});
}

RigDomainResult bone_path_report_op(const Scene& s, const json& op) {
    std::string bone = str(op, "target");
    if (bone.empty()) bone = str(op, "bone");
    int node = bone.empty() ? -1 : s.find_node(bone);
    if (node < 0)
        return fail("bone_path_report: 'target' must name a node");
    std::string err;
    const Clip* clip = resolve_clip(s, op, "bone_path_report", err);
    if (!clip) return fail(err);
    std::vector<Vec3> path;
    if (!sample_path(s, *clip, node, path, err, "bone_path_report"))
        return fail(err);
    double length_sum = 0.0, max_step = 0.0, max_turn = 0.0;
    Vec3 mn = path[0], mx = path[0];
    for (size_t i = 1; i < path.size(); ++i) {
        double step = length(path[i] - path[i - 1]);
        length_sum += step;
        max_step = std::max(max_step, step);
        mn = {std::min(mn.x, path[i].x), std::min(mn.y, path[i].y),
              std::min(mn.z, path[i].z)};
        mx = {std::max(mx.x, path[i].x), std::max(mx.y, path[i].y),
              std::max(mx.z, path[i].z)};
        if (i >= 2) {
            Vec3 a = path[i - 1] - path[i - 2], b = path[i] - path[i - 1];
            if (length(a) > 1e-9f && length(b) > 1e-9f) {
                double cs = std::max(-1.0, std::min(1.0, static_cast<double>(
                    dot(normalize(a), normalize(b)))));
                max_turn = std::max(max_turn, std::acos(cs) * 180.0 / kPi);
            }
        }
    }
    double fps = clip->fps > 0 ? clip->fps : 24.0;
    return ok({{"bone", bone}, {"clip", clip->name},
               {"frames", static_cast<int>(path.size())},
               {"start_frame", clip->start()}, {"end_frame", clip->end()},
               {"path_length", length_sum},
               {"net_displacement", length(path.back() - path.front())},
               {"max_step", max_step},
               {"max_speed", max_step * fps},
               {"mean_speed", path.size() > 1
                                  ? length_sum / (path.size() - 1) * fps
                                  : 0.0},
               {"max_turn_deg", max_turn},
               {"bbox_min", v3(mn)}, {"bbox_max", v3(mx)},
               {"start_point", v3(path.front())},
               {"end_point", v3(path.back())},
               {"model", "world origin sampled every integer frame, "
                         "apply_frame channel semantics"}});
}

RigDomainResult bone_path_compare_op(const Scene& s, const json& op) {
    std::string bone = str(op, "target");
    if (bone.empty()) bone = str(op, "bone");
    int node = bone.empty() ? -1 : s.find_node(bone);
    if (node < 0)
        return fail("bone_path_compare: 'target' must name a node");
    std::string err;
    const Clip* a = resolve_clip(s, op, "bone_path_compare", err, "clip_a");
    if (!a) return fail(err);
    const Clip* b = resolve_clip(s, op, "bone_path_compare", err, "clip_b");
    if (!b) return fail(err);
    std::vector<Vec3> pa, pb;
    if (!sample_path(s, *a, node, pa, err, "bone_path_compare"))
        return fail(err);
    if (!sample_path(s, *b, node, pb, err, "bone_path_compare"))
        return fail(err);
    size_t n = std::min(pa.size(), pb.size());
    double sum_sq = 0.0, worst = 0.0;
    int worst_frame = 0;
    for (size_t i = 0; i < n; ++i) {
        double d = length(pa[i] - pb[i]);
        sum_sq += d * d;
        if (d > worst) { worst = d; worst_frame = static_cast<int>(i); }
    }
    return ok({{"bone", bone}, {"clip_a", a->name}, {"clip_b", b->name},
               {"frames_compared", static_cast<int>(n)},
               {"rms_deviation", n ? std::sqrt(sum_sq / n) : 0.0},
               {"max_deviation", worst},
               {"worst_frame_offset", worst_frame},
               {"identical", worst <= 1e-9},
               {"model", "per-frame world-origin deviation over the "
                         "shared frame count from each clip start"}});
}

RigDomainResult breakdown_pose_synthesize_op(Scene& s, const json& op) {
    std::string err;
    const Clip* found = resolve_clip(s, op, "breakdown_pose_synthesize", err);
    if (!found) return fail(err);
    Clip* clip = s.clip_named(found->name);
    int frame = static_cast<int>(num(op, "frame", -1));
    double weight = num(op, "weight", 0.5);
    if (!(weight > 0.0 && weight < 1.0))
        return fail("breakdown_pose_synthesize: weight must be in (0,1)");
    if (frame <= clip->start() || frame >= clip->end())
        return fail("breakdown_pose_synthesize: frame " +
                    std::to_string(frame) + " is not strictly inside clip '" +
                    clip->name + "' range " + std::to_string(clip->start()) +
                    ".." + std::to_string(clip->end()));
    // Sample the bracketing keyframe poses: nearest key frames either
    // side across all tracks define the breakdown interval.
    int before = clip->start(), after = clip->end();
    for (const Track& t : clip->tracks)
        for (const Keyframe& k : t.keys) {
            if (k.frame < frame) before = std::max(before, k.frame);
            if (k.frame > frame) after = std::min(after, k.frame);
        }
    if (before >= frame || after <= frame)
        return fail("breakdown_pose_synthesize: no bracketing keys around "
                    "frame " + std::to_string(frame));
    std::vector<std::pair<std::string, AnimSample>> raw_a, raw_b;
    sample_clip_full(*clip, before, raw_a);
    sample_clip_full(*clip, after, raw_b);
    std::map<std::string, AnimSample> sa(raw_a.begin(), raw_a.end());
    std::map<std::string, AnimSample> sb(raw_b.begin(), raw_b.end());
    int inserted = 0, replaced = 0;
    double max_delta = 0.0;
    for (Track& t : clip->tracks) {
        if (t.channel == Channel::Weights) continue;
        auto ia = sa.find(t.node), ib = sb.find(t.node);
        if (ia == sa.end() || ib == sb.end()) continue;
        Vec3 va, vb;
        bool has = false;
        if (t.channel == Channel::Location &&
            ia->second.has_location && ib->second.has_location) {
            va = ia->second.location; vb = ib->second.location; has = true;
        } else if (t.channel == Channel::Rotation &&
                   ia->second.has_rotation && ib->second.has_rotation) {
            va = ia->second.rotation_deg; vb = ib->second.rotation_deg;
            has = true;
        } else if (t.channel == Channel::Scale &&
                   ia->second.has_scale && ib->second.has_scale) {
            va = ia->second.scale; vb = ib->second.scale; has = true;
        }
        if (!has) continue;
        Vec3 v = lerp(va, vb, static_cast<float>(weight));
        max_delta = std::max(max_delta, static_cast<double>(length(vb - va)));
        Keyframe* existing = nullptr;
        for (Keyframe& k : t.keys)
            if (k.frame == frame) existing = &k;
        if (existing) {
            existing->value = v;
            ++replaced;
        } else {
            Keyframe k;
            k.frame = frame;
            k.value = v;
            k.interp = Interp::Linear;
            t.keys.push_back(k);
            ++inserted;
        }
    }
    clip->sort_keys();
    if (inserted + replaced == 0)
        return fail("breakdown_pose_synthesize: no transform tracks span "
                    "frame " + std::to_string(frame));
    return ok({{"clip", clip->name}, {"frame", frame}, {"weight", weight},
               {"bracket_before", before}, {"bracket_after", after},
               {"keys_inserted", inserted}, {"keys_replaced", replaced},
               {"max_bracket_delta", max_delta},
               {"model", "linear interpolation in channel units "
                         "(Euler degrees for rotation) between the "
                         "bracketing keyframe poses, keyed at frame"}});
}

RigDomainResult bone_coverage_report_op(const Scene& s, const json& op) {
    (void)op;
    std::set<std::string> animated, constrained, skinned;
    for (const Clip& c : s.clips)
        for (const Track& t : c.tracks) animated.insert(t.node);
    for (const Constraint& c : s.constraints) constrained.insert(c.target);
    for (const Mesh& m : s.meshes)
        for (int j : m.joints)
            if (j >= 0 && j < static_cast<int>(s.nodes.size()))
                skinned.insert(s.nodes[static_cast<size_t>(j)].name);
    json rows = json::array();
    int bones = 0, n_anim = 0, n_con = 0, n_skin = 0, n_leaf = 0, n_idle = 0;
    for (int i : bone_indices(s)) {
        const Node& n = s.nodes[static_cast<size_t>(i)];
        ++bones;
        bool a = animated.count(n.name) > 0;
        bool c = constrained.count(n.name) > 0;
        bool k = skinned.count(n.name) > 0;
        bool leaf = first_bone_child(s, i) < 0;
        n_anim += a; n_con += c; n_skin += k; n_leaf += leaf;
        bool idle = !a && !c && !k;
        n_idle += idle;
        rows.push_back({{"bone", n.name}, {"animated", a},
                        {"constrained", c}, {"skinned", k},
                        {"leaf", leaf}, {"idle", idle}});
    }
    return ok({{"bones", bones}, {"animated", n_anim},
               {"constrained", n_con}, {"skinned", n_skin},
               {"leaf", n_leaf}, {"idle", n_idle},
               {"coverage_frac", bones ? static_cast<double>(bones - n_idle) / bones : 0.0},
               {"rows", rows},
               {"model", "idle = no clip track, no constraint, no "
                         "skin joint: organized by measured use, "
                         "not by declared collections"}});
}

RigDomainResult constraint_transfer_op(Scene& s, const json& op) {
    std::string from = str(op, "from"), to = str(op, "to");
    int ti = to.empty() ? -1 : s.find_node(to);
    if (from.empty() || ti < 0 ||
        s.nodes[static_cast<size_t>(ti)].type != NodeType::Bone)
        return fail("constraint_transfer: 'from' and a bone 'to' are required");
    if (from == to)
        return fail("constraint_transfer: from and to are the same bone");
    std::vector<Constraint> additions;
    json skipped = json::array();
    for (const Constraint& c : s.constraints) {
        if (c.target != from) continue;
        bool exists = false;
        for (const Constraint& e : s.constraints)
            if (e.target == to && e.type == c.type && e.source == c.source)
                exists = true;
        if (exists) {
            skipped.push_back({{"constraint", c.name},
                               {"reason", "already_on_target"}});
            continue;
        }
        Constraint n = c;
        n.target = to;
        n.name = "C_" + to + "_" + constraint_type_name(c.type);
        std::set<std::string> names;
        for (const Constraint& e : s.constraints) names.insert(e.name);
        for (const Constraint& e : additions) names.insert(e.name);
        std::string base = n.name;
        int suffix = 2;
        while (names.count(n.name)) n.name = base + "_" + std::to_string(suffix++);
        additions.push_back(n);
    }
    if (additions.empty() && skipped.empty())
        return fail("constraint_transfer: no constraints target '" + from + "'");
    for (const Constraint& n : additions) s.constraints.push_back(n);
    return ok({{"from", from}, {"to", to},
               {"transferred", static_cast<int>(additions.size())},
               {"skipped", skipped},
               {"total_constraints", static_cast<int>(s.constraints.size())}});
}

namespace {

// Current pose vs a clip frame's sampled pose, per bone.
json pose_compare_rows(const Scene& s, const Clip& clip, int frame,
                       double& rms_out, double& worst_out,
                       std::string& worst_bone_out) {
    std::vector<std::pair<std::string, AnimSample>> raw;
    sample_clip_full(clip, frame, raw);
    std::map<std::string, AnimSample> samples(raw.begin(), raw.end());
    json rows = json::array();
    double sum_sq = 0.0;
    int count = 0;
    worst_out = 0.0;
    for (int i : bone_indices(s)) {
        const Node& n = s.nodes[static_cast<size_t>(i)];
        auto it = samples.find(n.name);
        if (it == samples.end()) continue;
        Vec3 want_loc = it->second.has_location ? it->second.location
                                                : n.pose_loc;
        Vec3 want_rot = it->second.has_rotation ? it->second.rotation_deg
                                                : n.pose_rot;
        double dloc = length(want_loc - n.pose_loc);
        double drot = length(want_rot - n.pose_rot);
        double d = std::sqrt(dloc * dloc + (drot / 180.0) * (drot / 180.0));
        sum_sq += d * d;
        ++count;
        if (d > worst_out) { worst_out = d; worst_bone_out = n.name; }
        rows.push_back({{"bone", n.name}, {"location_delta", dloc},
                        {"rotation_delta_deg", drot}, {"delta", d}});
    }
    rms_out = count ? std::sqrt(sum_sq / count) : 0.0;
    return rows;
}

}  // namespace

RigDomainResult pose_snapshot_compare_op(const Scene& s, const json& op) {
    std::string err;
    const Clip* clip = resolve_clip(s, op, "pose_snapshot_compare", err);
    if (!clip) return fail(err);
    int frame = static_cast<int>(num(op, "frame", clip->start()));
    double rms = 0.0, worst = 0.0;
    std::string worst_bone;
    json rows = pose_compare_rows(s, *clip, frame, rms, worst, worst_bone);
    if (rows.empty())
        return fail("pose_snapshot_compare: clip '" + clip->name +
                    "' drives no bones at frame " + std::to_string(frame));
    return ok({{"clip", clip->name}, {"frame", frame},
               {"bones_compared", static_cast<int>(rows.size())},
               {"rms_delta", rms}, {"max_delta", worst},
               {"worst_bone", worst_bone},
               {"identical", worst <= 1e-9}, {"rows", rows},
               {"model", "delta = sqrt(loc^2 + (rot_deg/180)^2) per bone, "
                         "current pose vs sampled clip pose"}});
}

RigDomainResult pose_transfer_op(Scene& s, const json& op) {
    std::string err;
    const Clip* clip = resolve_clip(s, op, "pose_transfer", err);
    if (!clip) return fail(err);
    int frame = static_cast<int>(num(op, "frame", clip->start()));
    double weight = num(op, "weight", 1.0);
    if (!(weight > 0.0 && weight <= 1.0))
        return fail("pose_transfer: weight must be in (0,1]");
    double rms_before = 0.0, worst_before = 0.0;
    std::string wb;
    json rows = pose_compare_rows(s, *clip, frame, rms_before, worst_before, wb);
    if (rows.empty())
        return fail("pose_transfer: clip '" + clip->name +
                    "' drives no bones at frame " + std::to_string(frame));
    std::vector<std::pair<std::string, AnimSample>> raw;
    sample_clip_full(*clip, frame, raw);
    std::map<std::string, AnimSample> samples(raw.begin(), raw.end());
    int moved = 0;
    for (int i : bone_indices(s)) {
        Node& n = s.nodes[static_cast<size_t>(i)];
        auto it = samples.find(n.name);
        if (it == samples.end()) continue;
        if (it->second.has_location)
            n.pose_loc = lerp(n.pose_loc, it->second.location,
                              static_cast<float>(weight));
        if (it->second.has_rotation)
            n.pose_rot = lerp(n.pose_rot, it->second.rotation_deg,
                              static_cast<float>(weight));
        ++moved;
    }
    double rms_after = 0.0, worst_after = 0.0;
    std::string wa;
    pose_compare_rows(s, *clip, frame, rms_after, worst_after, wa);
    return ok({{"clip", clip->name}, {"frame", frame}, {"weight", weight},
               {"bones_moved", moved},
               {"rms_before", rms_before}, {"rms_after", rms_after},
               {"max_before", worst_before}, {"max_after", worst_after},
               {"model", "linear Euler-degree blend toward the sampled "
                         "clip pose; delta re-measured after"}});
}

RigDomainResult bone_stretch_report_op(const Scene& s, const json& op) {
    double limit = num(op, "limit", 1.1);
    if (!(limit >= 1.0))
        return fail("bone_stretch_report: limit must be >= 1");
    json rows = json::array(), over = json::array();
    double worst = 0.0;
    std::string worst_bone;
    int measured = 0;
    for (int i : bone_indices(s)) {
        int child = first_bone_child(s, i);
        if (child < 0) continue;
        double rest = length(s.nodes[static_cast<size_t>(child)].translation);
        if (rest < 1e-9) continue;
        double live = length(origin_of(s.world_matrix(child)) -
                             origin_of(s.world_matrix(i)));
        double ratio = live / rest;
        ++measured;
        if (ratio > worst) {
            worst = ratio;
            worst_bone = s.nodes[static_cast<size_t>(i)].name;
        }
        json row = {{"bone", s.nodes[static_cast<size_t>(i)].name},
                    {"child", s.nodes[static_cast<size_t>(child)].name},
                    {"rest_length", rest}, {"live_length", live},
                    {"ratio", ratio}, {"over_limit", ratio > limit}};
        rows.push_back(row);
        if (ratio > limit) over.push_back(row);
    }
    return ok({{"measured", measured}, {"limit", limit},
               {"worst_ratio", worst}, {"worst_bone", worst_bone},
               {"over_limit", over}, {"rows", rows},
               {"model", "live child distance / rest child offset; "
                         "pose_loc on the child is what stretches"}});
}

RigDomainResult rig_domain_audit_op(const Scene& s, const json& op) {
    json issues = json::array();
    StackHealth h = stack_health(s);
    for (const auto& i : h.issues) issues.push_back(i);
    RigDomainResult chains = ik_chain_audit_op(s, op);
    if (chains.ok)
        for (const auto& i : chains.data["issues"]) issues.push_back(i);
    RigDomainResult stretch = bone_stretch_report_op(s, op);
    if (stretch.ok)
        for (const auto& r : stretch.data["over_limit"])
            issues.push_back({{"issue", "bone_over_stretch"},
                              {"bone", r["bone"]}, {"ratio", r["ratio"]}});
    RigDomainResult coverage = bone_coverage_report_op(s, op);
    int idle = coverage.ok ? coverage.data["idle"].get<int>() : 0;
    int bones = coverage.ok ? coverage.data["bones"].get<int>() : 0;
    if (idle > 0)
        issues.push_back({{"issue", "idle_bones"}, {"count", idle},
                          {"bones", bones}});
    RigDomainResult offsets = constraint_offset_report_op(s, op);
    int over_tol = offsets.ok ? offsets.data["over_tolerance"].get<int>() : 0;
    if (over_tol > 0)
        issues.push_back({{"issue", "constraints_over_tolerance"},
                          {"count", over_tol}});
    double score = 1.0;
    if (bones > 0) score -= 0.3 * static_cast<double>(idle) / bones;
    score -= 0.1 * std::min(5, static_cast<int>(issues.size()));
    score = std::max(0.0, std::min(1.0, score));
    return ok({{"bones", bones}, {"constraints", h.total},
               {"issues", issues},
               {"issue_count", static_cast<int>(issues.size())},
               {"score", score},
               {"healthy", issues.empty()},
               {"model", "composed: constraint stack + IK chains + "
                         "stretch + coverage + calibration; score is "
                         "a stated heuristic, issues are measured"}});
}

RigDomainResult rig_domain_repair_pass_op(Scene& s, const json& op) {
    RigDomainResult before = rig_domain_audit_op(s, op);
    RigDomainResult stack = constraint_stack_repair_op(s, op);
    RigDomainResult after = rig_domain_audit_op(s, op);
    return ok({{"issues_before", before.data["issue_count"]},
               {"issues_after", after.data["issue_count"]},
               {"score_before", before.data["score"]},
               {"score_after", after.data["score"]},
               {"stack_removed", stack.data["removed_count"]},
               {"remaining_issues", after.data["issues"]},
               {"note", "only mechanically-safe repairs run (dangling/"
                        "duplicate constraints); authoring decisions "
                        "stay named in remaining_issues"}});
}


// ------------------------------------------------------------------
// v8 slice 5 — rigging round 2 (audit domain, second pass).
//
// The re-audit left 23 strong+possible rigging candidates. Inspected
// in order against the v7 slice 5 surface: the inverse-correction
// verbs (objectsolver/childof set/clear inverse) name state Kilnz
// constraints do not carry (name/type/target/source/weight only) —
// adding an offset field for a Blender verb would be a layout change
// in service of rebranding, struck; the measurable territory is
// residual after the real evaluator, per-constraint influence,
// dependency feedback, and bake-then-remove with drift proof.
// pose.armature_apply is already pose_commit_rest; its unmeasured
// remainder is inverse-bind staleness. pose.ik_add/clear name an IK
// constraint object Kilnz does not store (ik_two_bone/control_rig
// are the surface); the remainder is solver verification and control
// staleness. Motion-path calculate/update/clear name stored path
// state Kilnz does not keep (paths are sampled on demand); the
// remainder is a whole-rig motion census and pose ranges over a
// clip. stretchto/limitdistance reset name constraint types Kilnz
// does not have; bone_stretch_report existed, its repair did not.
// Constraint/pose copy-paste-clear and bone-collection CRUD were
// struck in v7 and stay struck; symmetry, hierarchy and axis
// measurement are the territory underneath collections/clipboard.
// No new scene state, no layout change: every op reads or edits
// existing pose/constraint/clip/skin data, simulations run on scene
// copies so read-only ops provably leave the scene untouched.
// ------------------------------------------------------------------

namespace {

// Driven-channel error of one constraint in a given scene state.
// Point judges position, orient rotation, parent both, aim the angle
// between the bone's child direction (local +X when childless, the
// aim_bone convention) and the direction to the source.
struct DrivenError {
    bool resolves = false;
    double pos = 0.0, rot_deg = 0.0, err = 0.0;
};

DrivenError driven_error(const Scene& s, const Constraint& c) {
    DrivenError d;
    int ti = s.find_node(c.target), si = s.find_node(c.source);
    if (ti < 0 || si < 0 ||
        s.nodes[static_cast<size_t>(ti)].type != NodeType::Bone)
        return d;
    d.resolves = true;
    Mat4 tw = s.world_matrix(ti), sw = s.world_matrix(si);
    d.pos = length(origin_of(tw) - origin_of(sw));
    if (c.type == ConstraintType::Aim) {
        Vec3 local_dir{1, 0, 0};
        int child = first_bone_child(s, ti);
        if (child >= 0) {
            Vec3 off = s.nodes[static_cast<size_t>(child)].translation;
            if (length(off) > 1e-9f) local_dir = normalize(off);
        }
        Vec3 fwd = normalize(transform_dir(mat_rotation_part(tw), local_dir));
        Vec3 to = origin_of(sw) - origin_of(tw);
        if (length(to) < 1e-9f) {
            d.rot_deg = 0.0;
        } else {
            double cs = std::max(-1.0, std::min(1.0, static_cast<double>(
                dot(fwd, normalize(to)))));
            d.rot_deg = std::acos(cs) * 180.0 / kPi;
        }
        d.err = d.rot_deg / 180.0;
        return d;
    }
    d.rot_deg = rotation_delta_deg(tw, sw);
    d.err = c.type == ConstraintType::Point ? d.pos
            : c.type == ConstraintType::Orient ? d.rot_deg / 180.0
                                               : std::max(d.pos, d.rot_deg / 180.0);
    return d;
}

// True when `anc` is on `node`'s parent chain (node itself excluded).
// Cycle-safe: a parent cycle terminates the walk, never loops.
bool is_ancestor(const Scene& s, int anc, int node) {
    std::set<int> seen;
    int cur = node;
    while (cur >= 0 && cur < static_cast<int>(s.nodes.size()) &&
           seen.insert(cur).second) {
        cur = s.nodes[static_cast<size_t>(cur)].parent;
        if (cur == anc) return true;
    }
    return false;
}

double mat_max_dev(const Mat4& a, const Mat4& b) {
    double m = 0.0;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            m = std::max(m, std::fabs(static_cast<double>(a.at(r, c)) -
                                      static_cast<double>(b.at(r, c))));
    return m;
}

struct BindHealth {
    int meshes = 0, joints = 0, stale = 0, bad_joint = 0;
    int inv_bind_mismatch = 0, joint_pos_mismatch = 0;
    double max_inv_dev = 0.0, max_palette_dev = 0.0, max_pos_dev = 0.0;
    json rows = json::array();
};

BindHealth bind_health(const Scene& s, double tol) {
    BindHealth h;
    for (size_t mi = 0; mi < s.meshes.size(); ++mi) {
        const Mesh& m = s.meshes[mi];
        if (m.joints.empty()) continue;
        ++h.meshes;
        json row = {{"mesh_index", static_cast<int>(mi)},
                    {"mesh", m.name},
                    {"joints", static_cast<int>(m.joints.size())},
                    {"inv_bind_count", static_cast<int>(m.inv_bind.size())},
                    {"joint_position_count",
                     static_cast<int>(m.joint_positions.size())}};
        if (m.inv_bind.size() != m.joints.size()) ++h.inv_bind_mismatch;
        if (m.joint_positions.size() != m.joints.size())
            ++h.joint_pos_mismatch;
        double mesh_inv = 0.0, mesh_pal = 0.0, mesh_pos = 0.0;
        int mesh_stale = 0, mesh_bad = 0;
        for (size_t j = 0; j < m.joints.size(); ++j) {
            ++h.joints;
            int ji = m.joints[j];
            if (ji < 0 || ji >= static_cast<int>(s.nodes.size())) {
                ++h.bad_joint;
                ++mesh_bad;
                continue;
            }
            Mat4 rest = s.rest_matrix(ji);
            double dev = 0.0;
            if (j < m.inv_bind.size()) {
                dev = mat_max_dev(m.inv_bind[j], invert_affine(rest));
                mesh_inv = std::max(mesh_inv, dev);
                mesh_pal = std::max(
                    mesh_pal, mat_max_dev(mul(rest, m.inv_bind[j]),
                                          Mat4::identity()));
            } else {
                dev = 1.0;  // missing matrix is stale by construction
            }
            if (j < m.joint_positions.size()) {
                double pd = length(m.joint_positions[j] - origin_of(rest));
                mesh_pos = std::max(mesh_pos, pd);
                dev = std::max(dev, pd);
            }
            if (dev > tol) {
                ++h.stale;
                ++mesh_stale;
            }
        }
        h.max_inv_dev = std::max(h.max_inv_dev, mesh_inv);
        h.max_palette_dev = std::max(h.max_palette_dev, mesh_pal);
        h.max_pos_dev = std::max(h.max_pos_dev, mesh_pos);
        row["stale_joints"] = mesh_stale;
        row["bad_joints"] = mesh_bad;
        row["max_inv_bind_deviation"] = mesh_inv;
        row["max_palette_deviation"] = mesh_pal;
        row["max_joint_position_deviation"] = mesh_pos;
        h.rows.push_back(row);
    }
    return h;
}

// L/R bone pairs by .L/.R or _L/_R suffix (the rig builders' naming).
struct SymPair {
    std::string base;
    int left = -1, right = -1;
};

std::vector<SymPair> symmetry_pairs(const Scene& s,
                                    std::vector<std::string>& unpaired) {
    std::map<std::string, SymPair> by_base;
    for (int i : bone_indices(s)) {
        const std::string& n = s.nodes[static_cast<size_t>(i)].name;
        if (n.size() < 3) continue;
        std::string suf = n.substr(n.size() - 2);
        if (suf != ".L" && suf != ".R" && suf != "_L" && suf != "_R")
            continue;
        std::string base = n.substr(0, n.size() - 2);
        SymPair& p = by_base[base];
        p.base = base;
        if (suf[1] == 'L') p.left = i; else p.right = i;
    }
    std::vector<SymPair> out;
    for (const auto& kv : by_base) {
        const SymPair& p = kv.second;
        if (p.left >= 0 && p.right >= 0) {
            out.push_back(p);
        } else {
            int lone = p.left >= 0 ? p.left : p.right;
            unpaired.push_back(s.nodes[static_cast<size_t>(lone)].name);
        }
    }
    return out;
}

// Mirror across the YZ plane, the motion_mirror_clip convention:
// rotation (x,-y,-z), location (-x,y,z).
Vec3 mirror_rot(Vec3 r) { return {r.x, -r.y, -r.z}; }
Vec3 mirror_loc(Vec3 l) { return {-l.x, l.y, l.z}; }

struct SymHealth {
    int pairs = 0, asymmetric = 0;
    double worst_rot = 0.0, worst_loc = 0.0;
    std::string worst_base;
    json rows = json::array();
    std::vector<std::string> unpaired;
};

SymHealth symmetry_health(const Scene& s, double tol_deg) {
    SymHealth h;
    std::vector<SymPair> pairs = symmetry_pairs(s, h.unpaired);
    h.pairs = static_cast<int>(pairs.size());
    for (const SymPair& p : pairs) {
        const Node& L = s.nodes[static_cast<size_t>(p.left)];
        const Node& R = s.nodes[static_cast<size_t>(p.right)];
        double drot = length(mirror_rot(L.pose_rot) - R.pose_rot);
        double dloc = length(mirror_loc(L.pose_loc) - R.pose_loc);
        bool asym = drot > tol_deg || dloc > 1e-6;
        h.asymmetric += asym;
        if (drot > h.worst_rot) {
            h.worst_rot = drot;
            h.worst_base = p.base;
        }
        h.worst_loc = std::max(h.worst_loc, dloc);
        h.rows.push_back({{"base", p.base},
                          {"left", L.name}, {"right", R.name},
                          {"rotation_delta_deg", drot},
                          {"location_delta", dloc},
                          {"asymmetric", asym}});
    }
    return h;
}

}  // namespace

RigDomainResult constraint_residual_report_op(const Scene& s, const json& op) {
    double tol = num(op, "tolerance", 0.01);
    if (!(tol > 0.0))
        return fail("constraint_residual_report: tolerance must be positive");
    std::string only = str(op, "constraint");
    Scene sim = s;
    json rows = json::array();
    std::vector<DrivenError> before;
    for (const Constraint& c : sim.constraints)
        before.push_back(driven_error(sim, c));
    int skipped = 0;
    int applied = apply_constraints(sim, &skipped);
    int measured = 0, over = 0;
    double worst_before = 0.0, worst_after = 0.0;
    std::string worst_name;
    for (size_t i = 0; i < sim.constraints.size(); ++i) {
        const Constraint& c = sim.constraints[i];
        if (!only.empty() && c.name != only) continue;
        DrivenError after = driven_error(sim, c);
        json row = {{"constraint", c.name},
                    {"type", constraint_type_name(c.type)},
                    {"target", c.target}, {"source", c.source},
                    {"weight", c.weight},
                    {"resolves", after.resolves}};
        if (after.resolves) {
            row["error_before"] = before[i].err;
            row["error_after"] = after.err;
            row["position_offset_after"] = after.pos;
            row["rotation_offset_deg_after"] = after.rot_deg;
            row["within_tolerance"] = after.err <= tol;
            ++measured;
            over += after.err > tol;
            worst_before = std::max(worst_before, before[i].err);
            if (after.err > worst_after) {
                worst_after = after.err;
                worst_name = c.name;
            }
        }
        rows.push_back(row);
    }
    if (!only.empty() && rows.empty())
        return fail("constraint_residual_report: no constraint named '" +
                    only + "'");
    return ok({{"constraints", rows},
               {"measured", measured},
               {"applied", applied}, {"skipped", skipped},
               {"over_tolerance", over},
               {"tolerance", tol},
               {"worst_error_before", worst_before},
               {"worst_error_after", worst_after},
               {"worst_constraint", worst_name},
               {"converged", over == 0},
               {"model", "real evaluator (apply_constraints) run on a "
                         "scene copy; driven-channel error before/after; "
                         "scene untouched. Partial weights and later "
                         "constraints moving a source leave residual — "
                         "measured, not assumed zero"}});
}

RigDomainResult constraint_dependency_audit_op(const Scene& s, const json& op) {
    (void)op;
    json issues = json::array();
    int self = 0, feedback = 0, ancestor_source = 0, dangling = 0;
    // Bone dependency graph: target -> source (source must settle first).
    std::map<std::string, std::vector<std::string>> edges;
    std::set<std::pair<std::string, std::string>> directed;
    for (const Constraint& c : s.constraints) {
        int ti = s.find_node(c.target), si = s.find_node(c.source);
        bool target_ok = ti >= 0 &&
            s.nodes[static_cast<size_t>(ti)].type == NodeType::Bone;
        if (!target_ok || si < 0) {
            ++dangling;
            issues.push_back({{"issue", "dangling_constraint"},
                              {"constraint", c.name}});
            continue;
        }
        if (ti == si) {
            ++self;
            issues.push_back({{"issue", "self_constraint"},
                              {"constraint", c.name}, {"bone", c.target}});
            continue;
        }
        if (is_ancestor(s, ti, si)) {
            ++feedback;
            issues.push_back({{"issue", "feedback_source_descendant"},
                              {"constraint", c.name},
                              {"target", c.target}, {"source", c.source},
                              {"note", "source moves when target poses; "
                                       "evaluation order decides the result"}});
        }
        if (is_ancestor(s, si, ti)) ++ancestor_source;
        if (s.nodes[static_cast<size_t>(si)].type == NodeType::Bone) {
            edges[c.target].push_back(c.source);
            directed.insert({c.target, c.source});
        }
    }
    int mutual = 0;
    for (const auto& e : directed)
        if (e.first < e.second && directed.count({e.second, e.first})) {
            ++mutual;
            issues.push_back({{"issue", "mutual_constraint_pair"},
                              {"a", e.first}, {"b", e.second}});
        }
    // Cycle detection by DFS colouring; each back edge names its path.
    std::map<std::string, int> colour;  // 0 white 1 grey 2 black
    std::vector<std::string> stack;
    json cycles = json::array();
    std::function<void(const std::string&)> dfs =
        [&](const std::string& u) {
            colour[u] = 1;
            stack.push_back(u);
            for (const std::string& v : edges[u]) {
                if (colour[v] == 1) {
                    json path = json::array();
                    bool on = false;
                    for (const std::string& n : stack) {
                        if (n == v) on = true;
                        if (on) path.push_back(n);
                    }
                    path.push_back(v);
                    cycles.push_back(path);
                } else if (colour[v] == 0) {
                    dfs(v);
                }
            }
            stack.pop_back();
            colour[u] = 2;
        };
    for (const auto& kv : edges)
        if (colour[kv.first] == 0) dfs(kv.first);
    for (const auto& cy : cycles)
        issues.push_back({{"issue", "dependency_cycle"}, {"path", cy}});
    return ok({{"constraints", static_cast<int>(s.constraints.size())},
               {"self_constraints", self},
               {"feedback", feedback},
               {"ancestor_source", ancestor_source},
               {"mutual_pairs", mutual},
               {"cycles", cycles},
               {"cycle_count", static_cast<int>(cycles.size())},
               {"dangling", dangling},
               {"issues", issues},
               {"healthy", issues.empty()},
               {"model", "dependency edges target->source over bones; "
                         "feedback = source is a descendant of target; "
                         "ancestor_source is counted, not an issue "
                         "(parent-driven constraints are legitimate)"}});
}

RigDomainResult constraint_influence_report_op(const Scene& s, const json& op) {
    double eps = num(op, "epsilon", 1e-6);
    if (!(eps >= 0.0))
        return fail("constraint_influence_report: epsilon must be >= 0");
    if (s.constraints.size() > 512)
        return fail("constraint_influence_report: " +
                    std::to_string(s.constraints.size()) +
                    " constraints over the 512 simulation cap");
    json rows = json::array();
    int inert = 0;
    double worst = 0.0;
    std::string worst_name;
    for (const Constraint& c : s.constraints) {
        json row = {{"constraint", c.name},
                    {"type", constraint_type_name(c.type)},
                    {"target", c.target}, {"source", c.source},
                    {"weight", c.weight}};
        int ti = s.find_node(c.target);
        if (ti < 0 || s.nodes[static_cast<size_t>(ti)].type != NodeType::Bone ||
            s.find_node(c.source) < 0) {
            row["resolves"] = false;
            row["inert"] = true;
            ++inert;
            rows.push_back(row);
            continue;
        }
        Scene sim = s;
        sim.constraints = {c};
        Mat4 before = s.world_matrix(ti);
        int skipped = 0;
        apply_constraints(sim, &skipped);
        Mat4 after = sim.world_matrix(ti);
        double move = length(origin_of(after) - origin_of(before));
        double rot = rotation_delta_deg(before, after);
        double influence = move + rot / 180.0;
        bool is_inert = influence <= eps;
        inert += is_inert;
        if (influence > worst) {
            worst = influence;
            worst_name = c.name;
        }
        row["resolves"] = true;
        row["origin_move"] = move;
        row["rotation_move_deg"] = rot;
        row["influence"] = influence;
        row["inert"] = is_inert;
        row["inert_reason"] = !is_inert ? ""
            : c.weight <= 0.0f ? "zero_weight" : "already_satisfied";
        rows.push_back(row);
    }
    return ok({{"constraints", rows},
               {"total", static_cast<int>(s.constraints.size())},
               {"inert", inert},
               {"epsilon", eps},
               {"worst_influence", worst},
               {"worst_constraint", worst_name},
               {"model", "each constraint applied alone on a scene copy; "
                         "influence = origin move + rotation move/180; "
                         "scene untouched"}});
}

RigDomainResult constraint_bake_pass_op(Scene& s, const json& op) {
    std::string only = str(op, "constraint");
    if (!only.empty()) {
        bool found = false;
        for (const Constraint& c : s.constraints)
            if (c.name == only) found = true;
        if (!found)
            return fail("constraint_bake_pass: no constraint named '" +
                        only + "'");
    }
    std::map<std::string, Vec3> before;
    for (int i : bone_indices(s))
        before[s.nodes[static_cast<size_t>(i)].name] =
            origin_of(s.world_matrix(i));
    std::vector<Constraint> original = s.constraints;
    std::vector<Constraint> to_bake, kept;
    for (const Constraint& c : original)
        (only.empty() || c.name == only ? to_bake : kept).push_back(c);
    s.constraints = to_bake;
    int skipped = 0;
    int applied = apply_constraints(s, &skipped);
    json baked = json::array(), kept_names = json::array();
    for (const Constraint& c : to_bake) {
        int ti = s.find_node(c.target), si = s.find_node(c.source);
        bool resolves = ti >= 0 && si >= 0 &&
            s.nodes[static_cast<size_t>(ti)].type == NodeType::Bone;
        // Aim with coincident source/target is skipped by the evaluator;
        // keep it rather than baking nothing and deleting the intent.
        if (resolves && c.type == ConstraintType::Aim &&
            length(origin_of(s.world_matrix(si)) -
                   origin_of(s.world_matrix(ti))) < 1e-9f)
            resolves = false;
        if (resolves) {
            baked.push_back(c.name);
        } else {
            kept.push_back(c);
            kept_names.push_back({{"constraint", c.name},
                                  {"reason", "did_not_apply"}});
        }
    }
    std::map<std::string, Vec3> after_bake;
    for (int i : bone_indices(s))
        after_bake[s.nodes[static_cast<size_t>(i)].name] =
            origin_of(s.world_matrix(i));
    s.constraints = kept;
    // Drift of removal itself, re-measured across the removal;
    // movement from `before` is the bake, reported apart.
    double max_drift = 0.0, bake_move = 0.0;
    for (int i : bone_indices(s)) {
        const std::string& nm = s.nodes[static_cast<size_t>(i)].name;
        max_drift = std::max(max_drift, static_cast<double>(
            length(origin_of(s.world_matrix(i)) - after_bake[nm])));
        bake_move = std::max(bake_move, static_cast<double>(
            length(origin_of(s.world_matrix(i)) - before[nm])));
    }
    return ok({{"baked", baked},
               {"baked_count", static_cast<int>(baked.size())},
               {"applied", applied}, {"skipped", skipped},
               {"kept", kept_names},
               {"remaining_constraints",
                static_cast<int>(s.constraints.size())},
               {"max_bake_move", bake_move},
               {"removal_drift", max_drift},
               {"model", "constraints evaluated onto pose, then removed; "
                         "the pose stays, later set_frame no longer "
                         "re-drives baked bones. Dangling/unapplied "
                         "constraints are kept and named"}});
}

RigDomainResult rest_bind_audit_op(const Scene& s, const json& op) {
    double tol = num(op, "tolerance", 1e-5);
    if (!(tol > 0.0))
        return fail("rest_bind_audit: tolerance must be positive");
    BindHealth h = bind_health(s, tol);
    return ok({{"meshes", h.meshes}, {"joints", h.joints},
               {"stale_joints", h.stale},
               {"bad_joints", h.bad_joint},
               {"inv_bind_mismatch_meshes", h.inv_bind_mismatch},
               {"joint_position_mismatch_meshes", h.joint_pos_mismatch},
               {"max_inv_bind_deviation", h.max_inv_dev},
               {"max_palette_deviation", h.max_palette_dev},
               {"max_joint_position_deviation", h.max_pos_dev},
               {"tolerance", tol},
               {"rows", h.rows},
               {"healthy", h.stale == 0 && h.bad_joint == 0 &&
                               h.inv_bind_mismatch == 0 &&
                               h.joint_pos_mismatch == 0},
               {"model", "stored inv_bind vs inverse(rest) and palette "
                         "rest*inv_bind vs identity, joint_positions vs "
                         "rest origins; stale = deviation over tolerance "
                         "(rest moved after bind, or bind never ran)"}});
}

RigDomainResult rest_bind_repair_op(Scene& s, const json& op) {
    double tol = num(op, "tolerance", 1e-5);
    if (!(tol > 0.0))
        return fail("rest_bind_repair: tolerance must be positive");
    BindHealth before = bind_health(s, tol);
    int repaired = 0, unrepaired = 0;
    for (Mesh& m : s.meshes) {
        if (m.joints.empty()) continue;
        m.inv_bind.resize(m.joints.size(), Mat4::identity());
        m.joint_positions.resize(m.joints.size(), Vec3{0, 0, 0});
        for (size_t j = 0; j < m.joints.size(); ++j) {
            int ji = m.joints[j];
            if (ji < 0 || ji >= static_cast<int>(s.nodes.size())) {
                ++unrepaired;
                continue;
            }
            Mat4 want = invert_affine(s.rest_matrix(ji));
            Vec3 want_pos = origin_of(s.rest_matrix(ji));
            if (mat_max_dev(m.inv_bind[j], want) > tol ||
                length(m.joint_positions[j] - want_pos) > tol)
                ++repaired;
            m.inv_bind[j] = want;
            m.joint_positions[j] = want_pos;
        }
    }
    BindHealth after = bind_health(s, tol);
    return ok({{"meshes", before.meshes}, {"joints", before.joints},
               {"stale_before", before.stale},
               {"stale_after", after.stale},
               {"repaired_joints", repaired},
               {"unrepaired_bad_joints", unrepaired},
               {"max_inv_bind_deviation_before", before.max_inv_dev},
               {"max_inv_bind_deviation_after", after.max_inv_dev},
               {"max_palette_deviation_before", before.max_palette_dev},
               {"max_palette_deviation_after", after.max_palette_dev},
               {"model", "inv_bind := inverse(rest), joint_positions := "
                         "rest origins, arrays resized to joints; bad "
                         "joint indices named unrepaired, never guessed"}});
}

RigDomainResult ik_solve_verify_op(const Scene& s, const json& op) {
    std::string target = str(op, "target");
    if (target.empty()) target = str(op, "bone");
    int tip = target.empty() ? -1 : s.find_node(target);
    if (tip < 0)
        return fail("ik_solve_verify: 'target' must name a tip bone");
    if (!op.contains("at") || !op["at"].is_array() || op["at"].size() != 3)
        return fail("ik_solve_verify: 'at' must be a declared [x,y,z] point");
    Vec3 at = {op["at"][0].get<float>(), op["at"][1].get<float>(),
               op["at"][2].get<float>()};
    Chain ch = chain_for(s, tip);
    if (!ch.valid)
        return fail("ik_solve_verify: '" + target + "' " + ch.why);
    double dist = length(at - ch.root_pos);
    double reach = ch.upper + ch.lower;
    Scene sim = s;
    bool solved = ik_two_bone(sim, tip, at);
    Vec3 tip_after = origin_of(sim.world_matrix(tip));
    Vec3 mid_after = origin_of(sim.world_matrix(ch.mid));
    Vec3 root_after = origin_of(sim.world_matrix(ch.root));
    double upper_after = length(mid_after - root_after);
    double lower_after = length(tip_after - mid_after);
    Chain after_ch = ch;
    after_ch.root_pos = root_after;
    after_ch.mid_pos = mid_after;
    after_ch.tip_pos = tip_after;
    return ok({{"tip", target},
               {"root", s.nodes[static_cast<size_t>(ch.root)].name},
               {"mid", s.nodes[static_cast<size_t>(ch.mid)].name},
               {"at", v3(at)},
               {"reachable", dist <= reach &&
                                 dist >= std::fabs(ch.upper - ch.lower)},
               {"solved", solved},
               {"tip_error", length(tip_after - at)},
               {"tip_after", v3(tip_after)},
               {"upper_length_before", ch.upper},
               {"lower_length_before", ch.lower},
               {"upper_length_after", upper_after},
               {"lower_length_after", lower_after},
               {"length_deviation",
                std::max(std::fabs(upper_after - ch.upper),
                         std::fabs(lower_after - ch.lower))},
               {"bend_before_deg", bend_angle_deg(ch)},
               {"bend_after_deg", bend_angle_deg(after_ch)},
               {"scene_untouched", true},
               {"model", "real ik_two_bone solver run on a scene copy; "
                         "tip error and segment preservation measured, "
                         "not inferred from reachability"}});
}

RigDomainResult bone_axis_report_op(const Scene& s, const json& op) {
    double threshold = num(op, "threshold_deg", 30.0);
    if (!(threshold >= 0.0 && threshold <= 90.0))
        return fail("bone_axis_report: threshold_deg must be 0..90");
    json rows = json::array();
    int measured = 0, misaligned = 0, non_unit = 0, zero_child = 0;
    double worst = 0.0;
    std::string worst_bone;
    const char* axis_names[6] = {"+x", "-x", "+y", "-y", "+z", "-z"};
    Vec3 axes[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0},
                    {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (int i : bone_indices(s)) {
        const Node& n = s.nodes[static_cast<size_t>(i)];
        bool scale_ok = std::fabs(n.scale.x - 1.0f) <= 1e-6f &&
                        std::fabs(n.scale.y - 1.0f) <= 1e-6f &&
                        std::fabs(n.scale.z - 1.0f) <= 1e-6f;
        non_unit += !scale_ok;
        int child = first_bone_child(s, i);
        if (child < 0) continue;
        Vec3 off = s.nodes[static_cast<size_t>(child)].translation;
        if (length(off) < 1e-9f) {
            ++zero_child;
            continue;
        }
        Vec3 dir = normalize(off);
        double best = 180.0;
        int best_axis = 0;
        for (int a = 0; a < 6; ++a) {
            double cs = std::max(-1.0, std::min(1.0,
                static_cast<double>(dot(dir, axes[a]))));
            double ang = std::acos(cs) * 180.0 / kPi;
            if (ang < best) { best = ang; best_axis = a; }
        }
        ++measured;
        misaligned += best > threshold;
        if (best > worst) { worst = best; worst_bone = n.name; }
        double roll = 0.0;
        if (n.parent >= 0 &&
            s.nodes[static_cast<size_t>(n.parent)].type == NodeType::Bone)
            roll = rotation_delta_deg(s.rest_matrix(n.parent),
                                      s.rest_matrix(i));
        rows.push_back({{"bone", n.name},
                        {"child", s.nodes[static_cast<size_t>(child)].name},
                        {"child_direction_local", v3(dir)},
                        {"dominant_axis", axis_names[best_axis]},
                        {"axis_alignment_deg", best},
                        {"misaligned", best > threshold},
                        {"rest_rotation_delta_vs_parent_deg", roll},
                        {"unit_scale", scale_ok}});
    }
    return ok({{"measured", measured},
               {"misaligned", misaligned},
               {"threshold_deg", threshold},
               {"worst_alignment_deg", worst},
               {"worst_bone", worst_bone},
               {"non_unit_scale_bones", non_unit},
               {"zero_length_child_offsets", zero_child},
               {"rows", rows},
               {"model", "child offset direction in bone-local space vs "
                         "nearest signed axis; large alignment angle = "
                         "roll convention an exporter/IK solver cannot "
                         "assume. Rest rotation delta vs parent is the "
                         "roll discontinuity, measured"}});
}

RigDomainResult pose_symmetry_report_op(const Scene& s, const json& op) {
    double tol = num(op, "tolerance_deg", 1.0);
    if (!(tol >= 0.0))
        return fail("pose_symmetry_report: tolerance_deg must be >= 0");
    SymHealth h = symmetry_health(s, tol);
    json unpaired = json::array();
    for (const std::string& u : h.unpaired) unpaired.push_back(u);
    return ok({{"pairs", h.pairs},
               {"asymmetric", h.asymmetric},
               {"tolerance_deg", tol},
               {"worst_rotation_delta_deg", h.worst_rot},
               {"worst_location_delta", h.worst_loc},
               {"worst_pair", h.worst_base},
               {"unpaired", unpaired},
               {"rows", h.rows},
               {"symmetric", h.asymmetric == 0},
               {"model", ".L/.R and _L/_R pairs; mirror convention "
                         "rotation (x,-y,-z), location (-x,y,z) as in "
                         "motion_mirror_clip; Euler-component delta, "
                         "stated"}});
}

RigDomainResult pose_symmetry_repair_op(Scene& s, const json& op) {
    std::string source = str(op, "source", "left");
    double tol = num(op, "tolerance_deg", 1.0);
    if (source != "left" && source != "right" && source != "average")
        return fail("pose_symmetry_repair: source must be left, right "
                    "or average");
    if (!(tol >= 0.0))
        return fail("pose_symmetry_repair: tolerance_deg must be >= 0");
    SymHealth before = symmetry_health(s, tol);
    if (before.pairs == 0)
        return fail("pose_symmetry_repair: no .L/.R bone pairs exist");
    std::vector<std::string> unpaired;
    int changed = 0;
    for (const SymPair& p : symmetry_pairs(s, unpaired)) {
        Node& L = s.nodes[static_cast<size_t>(p.left)];
        Node& R = s.nodes[static_cast<size_t>(p.right)];
        Vec3 want_l_rot = L.pose_rot, want_r_rot = R.pose_rot;
        Vec3 want_l_loc = L.pose_loc, want_r_loc = R.pose_loc;
        if (source == "left") {
            want_r_rot = mirror_rot(L.pose_rot);
            want_r_loc = mirror_loc(L.pose_loc);
        } else if (source == "right") {
            want_l_rot = mirror_rot(R.pose_rot);
            want_l_loc = mirror_loc(R.pose_loc);
        } else {
            Vec3 avg_rot = lerp(L.pose_rot, mirror_rot(R.pose_rot), 0.5f);
            Vec3 avg_loc = lerp(L.pose_loc, mirror_loc(R.pose_loc), 0.5f);
            want_l_rot = avg_rot;
            want_r_rot = mirror_rot(avg_rot);
            want_l_loc = avg_loc;
            want_r_loc = mirror_loc(avg_loc);
        }
        if (length(want_l_rot - L.pose_rot) > 1e-9f ||
            length(want_r_rot - R.pose_rot) > 1e-9f ||
            length(want_l_loc - L.pose_loc) > 1e-9f ||
            length(want_r_loc - R.pose_loc) > 1e-9f)
            ++changed;
        L.pose_rot = want_l_rot;
        R.pose_rot = want_r_rot;
        L.pose_loc = want_l_loc;
        R.pose_loc = want_r_loc;
    }
    SymHealth after = symmetry_health(s, tol);
    return ok({{"source", source},
               {"pairs", before.pairs},
               {"pairs_changed", changed},
               {"asymmetric_before", before.asymmetric},
               {"asymmetric_after", after.asymmetric},
               {"worst_rotation_delta_before_deg", before.worst_rot},
               {"worst_rotation_delta_after_deg", after.worst_rot},
               {"model", "declared source side mirrored onto the other "
                         "(average meets in the middle); asymmetry "
                         "re-measured after"}});
}

RigDomainResult bone_hierarchy_report_op(const Scene& s, const json& op) {
    (void)op;
    std::vector<int> bones = bone_indices(s);
    std::map<int, std::vector<int>> children;
    std::map<std::string, int> name_count;
    int roots = 0, non_bone_parent = 0, leaves = 0, max_branch = 0;
    for (int i : bones) {
        const Node& n = s.nodes[static_cast<size_t>(i)];
        ++name_count[n.name];
        if (n.parent < 0 || n.parent >= static_cast<int>(s.nodes.size()) ||
            s.nodes[static_cast<size_t>(n.parent)].type != NodeType::Bone) {
            ++roots;
            if (n.parent >= 0) ++non_bone_parent;
        } else {
            children[n.parent].push_back(i);
        }
    }
    json duplicates = json::array();
    for (const auto& kv : name_count)
        if (kv.second > 1)
            duplicates.push_back({{"name", kv.first}, {"count", kv.second}});
    // Depth with cycle detection per bone.
    std::map<int, int> depth;
    int cycles = 0, max_depth = 0, deepest = -1;
    for (int i : bones) {
        std::set<int> seen;
        int d = 0, cur = i;
        bool cycle = false;
        while (true) {
            if (!seen.insert(cur).second) { cycle = true; break; }
            int p = s.nodes[static_cast<size_t>(cur)].parent;
            if (p < 0 || p >= static_cast<int>(s.nodes.size()) ||
                s.nodes[static_cast<size_t>(p)].type != NodeType::Bone)
                break;
            cur = p;
            ++d;
        }
        cycles += cycle;
        depth[i] = cycle ? -1 : d;
        if (!cycle && d > max_depth) { max_depth = d; deepest = i; }
        int kids = static_cast<int>(children[i].size());
        leaves += kids == 0;
        max_branch = std::max(max_branch, kids);
    }
    std::map<int, int> histogram;
    for (const auto& kv : depth)
        if (kv.second >= 0) ++histogram[kv.second];
    json hist = json::array();
    for (const auto& kv : histogram)
        hist.push_back({{"depth", kv.first}, {"bones", kv.second}});
    json longest = json::array();
    if (deepest >= 0) {
        std::vector<std::string> chain;
        int cur = deepest;
        std::set<int> seen;
        while (cur >= 0 && seen.insert(cur).second) {
            chain.push_back(s.nodes[static_cast<size_t>(cur)].name);
            int p = s.nodes[static_cast<size_t>(cur)].parent;
            if (p < 0 || p >= static_cast<int>(s.nodes.size()) ||
                s.nodes[static_cast<size_t>(p)].type != NodeType::Bone)
                break;
            cur = p;
        }
        for (auto it = chain.rbegin(); it != chain.rend(); ++it)
            longest.push_back(*it);
    }
    json root_names = json::array();
    for (int i : bones) {
        const Node& n = s.nodes[static_cast<size_t>(i)];
        if (n.parent < 0 || n.parent >= static_cast<int>(s.nodes.size()) ||
            s.nodes[static_cast<size_t>(n.parent)].type != NodeType::Bone)
            root_names.push_back(n.name);
    }
    return ok({{"bones", static_cast<int>(bones.size())},
               {"roots", roots},
               {"root_names", root_names},
               {"non_bone_parent_bones", non_bone_parent},
               {"leaves", leaves},
               {"max_depth", max_depth},
               {"max_branching", max_branch},
               {"depth_histogram", hist},
               {"longest_chain", longest},
               {"parent_cycles", cycles},
               {"duplicate_names", duplicates},
               {"healthy", cycles == 0 && duplicates.empty()},
               {"model", "bone-only parent graph; a root is a bone whose "
                         "parent is absent or not a bone (multiple "
                         "trees are measured, not judged)"}});
}

RigDomainResult bone_motion_census_op(const Scene& s, const json& op) {
    double still_eps = num(op, "still_threshold", 1e-6);
    if (!(still_eps >= 0.0))
        return fail("bone_motion_census: still_threshold must be >= 0");
    std::string err;
    const Clip* clip = resolve_clip(s, op, "bone_motion_census", err);
    if (!clip) return fail(err);
    std::vector<int> bones = bone_indices(s);
    long long work = static_cast<long long>(bones.size()) *
                     std::max(1, clip->end() - clip->start() + 1);
    if (work > 200000)
        return fail("bone_motion_census: " + std::to_string(work) +
                    " bone-frames over the 200000 sampling cap");
    double fps = clip->fps > 0 ? clip->fps : 24.0;
    json rows = json::array();
    int still = 0;
    double total_path = 0.0, energy = 0.0, fastest_speed = 0.0;
    std::string fastest;
    for (int i : bones) {
        std::vector<Vec3> path;
        if (!sample_path(s, *clip, i, path, err, "bone_motion_census"))
            return fail(err);
        double len = 0.0, max_step = 0.0;
        for (size_t k = 1; k < path.size(); ++k) {
            double step = length(path[k] - path[k - 1]);
            len += step;
            max_step = std::max(max_step, step);
        }
        double mean_speed = path.size() > 1
            ? len / static_cast<double>(path.size() - 1) * fps : 0.0;
        double max_speed = max_step * fps;
        bool is_still = len <= still_eps;
        still += is_still;
        total_path += len;
        energy += mean_speed * mean_speed;
        if (max_speed > fastest_speed) {
            fastest_speed = max_speed;
            fastest = s.nodes[static_cast<size_t>(i)].name;
        }
        rows.push_back({{"bone", s.nodes[static_cast<size_t>(i)].name},
                        {"path_length", len},
                        {"mean_speed", mean_speed},
                        {"max_speed", max_speed},
                        {"still", is_still}});
    }
    return ok({{"clip", clip->name},
               {"bones", static_cast<int>(bones.size())},
               {"frames", clip->end() - clip->start() + 1},
               {"still_bones", still},
               {"moving_bones", static_cast<int>(bones.size()) - still},
               {"total_path_length", total_path},
               {"motion_energy_proxy", energy},
               {"fastest_bone", fastest},
               {"fastest_max_speed", fastest_speed},
               {"still_threshold", still_eps},
               {"rows", rows},
               {"model", "every bone's world origin sampled per integer "
                         "frame; energy proxy = sum of squared mean "
                         "speeds (stated proxy, not physics)"}});
}

RigDomainResult pose_range_report_op(const Scene& s, const json& op) {
    double limit = num(op, "limit_deg", 180.0);
    if (!(limit > 0.0))
        return fail("pose_range_report: limit_deg must be positive");
    std::string err;
    const Clip* clip = resolve_clip(s, op, "pose_range_report", err);
    if (!clip) return fail(err);
    if (clip->end() - clip->start() > kMaxSpan)
        return fail("pose_range_report: clip '" + clip->name + "' spans " +
                    std::to_string(clip->end() - clip->start()) +
                    " frames, over the " + std::to_string(kMaxSpan) +
                    " frame sampling cap");
    struct Range {
        Vec3 rot_min, rot_max, loc_min, loc_max;
        double max_rot_mag = 0.0;
        int frames = 0, worst_frame = 0;
        bool seen = false;
    };
    std::map<std::string, Range> ranges;
    for (int f = clip->start(); f <= clip->end(); ++f) {
        std::vector<std::pair<std::string, AnimSample>> raw;
        sample_clip_full(*clip, f, raw);
        for (const auto& kv : raw) {
            int ni = s.find_node(kv.first);
            if (ni < 0 ||
                s.nodes[static_cast<size_t>(ni)].type != NodeType::Bone)
                continue;
            Range& r = ranges[kv.first];
            Vec3 rot = kv.second.has_rotation ? kv.second.rotation_deg
                : s.nodes[static_cast<size_t>(ni)].pose_rot;
            Vec3 loc = kv.second.has_location ? kv.second.location
                : s.nodes[static_cast<size_t>(ni)].pose_loc;
            if (!r.seen) {
                r.rot_min = r.rot_max = rot;
                r.loc_min = r.loc_max = loc;
                r.seen = true;
            }
            r.rot_min = {std::min(r.rot_min.x, rot.x),
                         std::min(r.rot_min.y, rot.y),
                         std::min(r.rot_min.z, rot.z)};
            r.rot_max = {std::max(r.rot_max.x, rot.x),
                         std::max(r.rot_max.y, rot.y),
                         std::max(r.rot_max.z, rot.z)};
            r.loc_min = {std::min(r.loc_min.x, loc.x),
                         std::min(r.loc_min.y, loc.y),
                         std::min(r.loc_min.z, loc.z)};
            r.loc_max = {std::max(r.loc_max.x, loc.x),
                         std::max(r.loc_max.y, loc.y),
                         std::max(r.loc_max.z, loc.z)};
            double mag = length(rot);
            if (mag > r.max_rot_mag) {
                r.max_rot_mag = mag;
                r.worst_frame = f;
            }
            ++r.frames;
        }
    }
    if (ranges.empty())
        return fail("pose_range_report: clip '" + clip->name +
                    "' drives no bones");
    json rows = json::array();
    int over = 0;
    double worst = 0.0;
    std::string worst_bone;
    for (const auto& kv : ranges) {
        const Range& r = kv.second;
        bool is_over = r.max_rot_mag > limit;
        over += is_over;
        if (r.max_rot_mag > worst) {
            worst = r.max_rot_mag;
            worst_bone = kv.first;
        }
        rows.push_back({{"bone", kv.first},
                        {"frames_driven", r.frames},
                        {"rotation_min_deg", v3(r.rot_min)},
                        {"rotation_max_deg", v3(r.rot_max)},
                        {"rotation_range_deg", length(r.rot_max - r.rot_min)},
                        {"max_rotation_magnitude_deg", r.max_rot_mag},
                        {"worst_frame", r.worst_frame},
                        {"location_range", length(r.loc_max - r.loc_min)},
                        {"over_limit", is_over}});
    }
    int bones = static_cast<int>(bone_indices(s).size());
    return ok({{"clip", clip->name},
               {"bones_driven", static_cast<int>(ranges.size())},
               {"bones_undriven", bones - static_cast<int>(ranges.size())},
               {"limit_deg", limit},
               {"over_limit", over},
               {"worst_bone", worst_bone},
               {"worst_rotation_magnitude_deg", worst},
               {"rows", rows},
               {"model", "sampled pose channels per integer frame; "
                         "magnitude is Euler-component length (stated), "
                         "limit is declared intent, not anatomy"}});
}

RigDomainResult control_rig_audit_op(const Scene& s, const json& op) {
    double tol = num(op, "tolerance", 0.01);
    if (!(tol > 0.0))
        return fail("control_rig_audit: tolerance must be positive");
    json rows = json::array(), orphans = json::array();
    std::set<std::string> controlled;
    int controls = 0, offset = 0;
    double worst = 0.0;
    std::string worst_control;
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i) {
        const Node& n = s.nodes[static_cast<size_t>(i)];
        if (n.name.rfind("CTRL_", 0) != 0) continue;
        ++controls;
        std::string bone_name = n.name.substr(5);
        int bi = s.find_node(bone_name);
        if (bi < 0 ||
            s.nodes[static_cast<size_t>(bi)].type != NodeType::Bone) {
            orphans.push_back({{"control", n.name}, {"bone", bone_name}});
            rows.push_back({{"control", n.name}, {"bone", bone_name},
                            {"orphan", true}});
            continue;
        }
        controlled.insert(bone_name);
        double dist = length(origin_of(s.world_matrix(i)) -
                             origin_of(s.world_matrix(bi)));
        double rot = rotation_delta_deg(s.world_matrix(i),
                                        s.world_matrix(bi));
        bool is_offset = dist > tol;
        offset += is_offset;
        if (dist > worst) { worst = dist; worst_control = n.name; }
        rows.push_back({{"control", n.name}, {"bone", bone_name},
                        {"orphan", false},
                        {"offset_distance", dist},
                        {"offset_rotation_deg", rot},
                        {"offset", is_offset}});
    }
    json uncontrolled = json::array();
    for (int i : bone_indices(s))
        if (!controlled.count(s.nodes[static_cast<size_t>(i)].name))
            uncontrolled.push_back(s.nodes[static_cast<size_t>(i)].name);
    return ok({{"controls", controls},
               {"orphan_controls", orphans},
               {"orphan_count", static_cast<int>(orphans.size())},
               {"offset_controls", offset},
               {"tolerance", tol},
               {"worst_offset", worst},
               {"worst_control", worst_control},
               {"bones_without_control", uncontrolled},
               {"rows", rows},
               {"healthy", orphans.empty()},
               {"model", "CTRL_<bone> controls vs live bone world "
                         "transforms; offset is measured, not judged — "
                         "an IK target legitimately sits off its tip, "
                         "an FK control off its bone is stale. Orphan = "
                         "bone gone, always a defect"}});
}

RigDomainResult bone_stretch_repair_op(Scene& s, const json& op) {
    double limit = num(op, "limit", 1.1);
    if (!(limit >= 1.0))
        return fail("bone_stretch_repair: limit must be >= 1");
    std::string only = str(op, "target");
    if (!only.empty() && s.find_node(only) < 0)
        return fail("bone_stretch_repair: no node named '" + only + "'");
    RigDomainResult before = bone_stretch_report_op(s, op);
    json repaired = json::array();
    for (int i : bone_indices(s)) {
        if (!only.empty() &&
            s.nodes[static_cast<size_t>(i)].name != only)
            continue;
        int child = first_bone_child(s, i);
        if (child < 0) continue;
        double rest = length(s.nodes[static_cast<size_t>(child)].translation);
        if (rest < 1e-9) continue;
        double live = length(origin_of(s.world_matrix(child)) -
                             origin_of(s.world_matrix(i)));
        if (live / rest <= limit) continue;
        Vec3 old_loc = s.nodes[static_cast<size_t>(child)].pose_loc;
        s.nodes[static_cast<size_t>(child)].pose_loc = {0, 0, 0};
        double live_after = length(origin_of(s.world_matrix(child)) -
                                   origin_of(s.world_matrix(i)));
        repaired.push_back(
            {{"bone", s.nodes[static_cast<size_t>(i)].name},
             {"child", s.nodes[static_cast<size_t>(child)].name},
             {"ratio_before", live / rest},
             {"ratio_after", live_after / rest},
             {"cleared_pose_loc", v3(old_loc)}});
    }
    RigDomainResult after = bone_stretch_report_op(s, op);
    return ok({{"limit", limit},
               {"repaired", repaired},
               {"repaired_count", static_cast<int>(repaired.size())},
               {"worst_ratio_before", before.data["worst_ratio"]},
               {"worst_ratio_after", after.data["worst_ratio"]},
               {"over_limit_before",
                static_cast<int>(before.data["over_limit"].size())},
               {"over_limit_after",
                static_cast<int>(after.data["over_limit"].size())},
               {"model", "over-limit segment: child pose_loc cleared to "
                         "rest offset (the stretch source bone_stretch_"
                         "report measures); non-unit ancestor scale can "
                         "leave residual stretch, re-measured and named "
                         "in over_limit_after"}});
}

RigDomainResult rig_round2_audit_op(const Scene& s, const json& op) {
    json issues = json::array();
    auto add = [&](const std::string& kind, int count) {
        if (count > 0)
            issues.push_back({{"issue", kind}, {"count", count}});
    };
    StackHealth stack = stack_health(s);
    add("dangling_constraints", stack.dangling);
    add("duplicate_constraints", stack.duplicates);
    add("conflicting_full_weight", stack.conflicts);
    add("bad_constraint_weight", stack.bad_weight);
    RigDomainResult dep = constraint_dependency_audit_op(s, op);
    if (dep.ok) {
        add("self_constraints", dep.data["self_constraints"].get<int>());
        add("feedback_constraints", dep.data["feedback"].get<int>());
        add("mutual_constraint_pairs", dep.data["mutual_pairs"].get<int>());
        add("dependency_cycles", dep.data["cycle_count"].get<int>());
    }
    RigDomainResult residual = constraint_residual_report_op(s, op);
    if (residual.ok)
        add("constraint_residual_over_tolerance",
            residual.data["over_tolerance"].get<int>());
    RigDomainResult influence = constraint_influence_report_op(s, op);
    if (influence.ok)
        add("inert_constraints", influence.data["inert"].get<int>());
    BindHealth bind = bind_health(s, 1e-5);
    add("stale_bind_joints", bind.stale);
    add("bad_bind_joints", bind.bad_joint);
    add("bind_array_mismatch_meshes",
        bind.inv_bind_mismatch + bind.joint_pos_mismatch);
    SymHealth sym = symmetry_health(s, 1.0);
    add("asymmetric_pose_pairs", sym.asymmetric);
    RigDomainResult hier = bone_hierarchy_report_op(s, op);
    if (hier.ok) {
        add("bone_parent_cycles", hier.data["parent_cycles"].get<int>());
        add("duplicate_bone_names",
            static_cast<int>(hier.data["duplicate_names"].size()));
    }
    RigDomainResult ctrl = control_rig_audit_op(s, op);
    if (ctrl.ok)
        add("orphan_controls", ctrl.data["orphan_count"].get<int>());
    RigDomainResult stretch = bone_stretch_report_op(s, op);
    if (stretch.ok)
        add("bone_over_stretch",
            static_cast<int>(stretch.data["over_limit"].size()));
    double score = std::max(
        0.0, 1.0 - 0.1 * std::min(10, static_cast<int>(issues.size())));
    return ok({{"bones", static_cast<int>(bone_indices(s).size())},
               {"constraints", stack.total},
               {"issues", issues},
               {"issue_count", static_cast<int>(issues.size())},
               {"score", score},
               {"healthy", issues.empty()},
               {"model", "composed round-2 audit: stack + dependency + "
                         "residual + influence + bind staleness + "
                         "symmetry + hierarchy + controls + stretch; "
                         "score is a stated heuristic, issues measured. "
                         "Clip-dependent census/range excluded (no clip "
                         "declared)"}});
}

}  // namespace kiln
