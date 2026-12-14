#include "deform.hpp"

#include "scene.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <utility>

namespace kiln {
namespace {

using nlohmann::json;

DeformResult fail(const std::string& msg) {
    DeformResult r;
    r.ok = false;
    r.message = msg;
    return r;
}

std::string str_of(const json& op, const char* key, const std::string& dflt = "") {
    if (op.contains(key) && op[key].is_string()) return op[key].get<std::string>();
    return dflt;
}
double num_of(const json& op, const char* key, double dflt) {
    if (op.contains(key) && op[key].is_number()) return op[key].get<double>();
    return dflt;
}
int int_of(const json& op, const char* key, int dflt) {
    if (op.contains(key) && op[key].is_number()) return op[key].get<int>();
    return dflt;
}

json vec_json(Vec3 v) { return json::array({v.x, v.y, v.z}); }

// Resolve the mesh node an op acts on: explicit "target" name, else the
// first skinned mesh node, else the first mesh node. -1 when none, with
// the refusal named by the caller.
int resolve_mesh_node(const Scene& s, const json& op, std::string& err) {
    const std::string target = str_of(op, "target");
    if (!target.empty()) {
        const int idx = s.find_node(target);
        if (idx < 0) { err = "no node named '" + target + "'"; return -1; }
        if (s.nodes[static_cast<size_t>(idx)].mesh < 0) {
            err = "node '" + target + "' has no mesh";
            return -1;
        }
        return idx;
    }
    int first_mesh = -1;
    for (size_t i = 0; i < s.nodes.size(); ++i) {
        const int mi = s.nodes[i].mesh;
        if (mi < 0 || mi >= static_cast<int>(s.meshes.size())) continue;
        if (first_mesh < 0) first_mesh = static_cast<int>(i);
        if (!s.meshes[static_cast<size_t>(mi)].skin.empty())
            return static_cast<int>(i);
    }
    if (first_mesh < 0) err = "scene has no mesh node";
    return first_mesh;
}

const Mesh& mesh_of(const Scene& s, int node_idx) {
    return s.meshes[static_cast<size_t>(s.nodes[static_cast<size_t>(node_idx)].mesh)];
}
Mesh& mesh_of(Scene& s, int node_idx) {
    return s.meshes[static_cast<size_t>(s.nodes[static_cast<size_t>(node_idx)].mesh)];
}

// World-space posed positions (shape keys + skinning via deform_positions,
// then the mesh node's world matrix).
std::vector<Vec3> posed_world(const Scene& s, int node_idx) {
    std::vector<Vec3> local;
    deform_positions(s, node_idx, local);
    const Mat4 mw = s.world_matrix(node_idx);
    for (Vec3& p : local) p = transform_point(mw, p);
    return local;
}

// World-space rest positions: base positions (no shape keys, no pose)
// through the mesh node's rest matrix.
std::vector<Vec3> rest_world(const Scene& s, int node_idx) {
    const Mesh& m = mesh_of(s, node_idx);
    const Mat4 mw = s.rest_matrix(node_idx);
    std::vector<Vec3> out = m.positions;
    for (Vec3& p : out) p = transform_point(mw, p);
    return out;
}

double signed_volume(const Mesh& m, const std::vector<Vec3>& pos) {
    double v = 0;
    for (const Face& f : m.faces) {
        if (f.v.size() < 3) continue;
        const Vec3 a = pos[f.v[0]];
        for (size_t k = 1; k + 1 < f.v.size(); ++k) {
            const Vec3 b = pos[f.v[k]];
            const Vec3 c = pos[f.v[k + 1]];
            v += dot(a, cross(b, c)) / 6.0;
        }
    }
    return v;
}

double surface_area(const Mesh& m, const std::vector<Vec3>& pos) {
    double a = 0;
    for (const Face& f : m.faces) {
        if (f.v.size() < 3) continue;
        const Vec3 p0 = pos[f.v[0]];
        for (size_t k = 1; k + 1 < f.v.size(); ++k)
            a += 0.5 * length(cross(pos[f.v[k]] - p0, pos[f.v[k + 1]] - p0));
    }
    return a;
}

std::vector<Edge> mesh_edges(const Mesh& m) {
    std::set<std::pair<uint32_t, uint32_t>> seen;
    std::vector<Edge> edges;
    for (const Face& f : m.faces) {
        for (size_t k = 0; k < f.v.size(); ++k) {
            const uint32_t a = f.v[k], b = f.v[(k + 1) % f.v.size()];
            if (a == b) continue;
            if (seen.insert({std::min(a, b), std::max(a, b)}).second)
                edges.push_back(make_edge(a, b));
        }
    }
    return edges;
}

struct StretchStats {
    double mean = 1, max = 1, min = 1, p95 = 1;
    int stretched = 0;    // ratio > 1.25
    int compressed = 0;   // ratio < 0.8
    std::vector<std::pair<double, Edge>> worst;  // ratio, edge, desc
};

StretchStats stretch_stats(const Mesh& m, const std::vector<Vec3>& rest,
                           const std::vector<Vec3>& posed) {
    StretchStats st;
    std::vector<double> ratios;
    for (const Edge& e : mesh_edges(m)) {
        const double lr = length(rest[e.a] - rest[e.b]);
        if (lr < 1e-9) continue;
        const double ratio = length(posed[e.a] - posed[e.b]) / lr;
        ratios.push_back(ratio);
        st.worst.push_back({ratio, e});
        if (ratio > 1.25) ++st.stretched;
        if (ratio < 0.8) ++st.compressed;
    }
    if (!ratios.empty()) {
        double sum = 0;
        for (double r : ratios) sum += r;
        st.mean = sum / static_cast<double>(ratios.size());
        std::vector<double> sorted = ratios;
        std::sort(sorted.begin(), sorted.end());
        st.min = sorted.front();
        st.max = sorted.back();
        st.p95 = sorted[static_cast<size_t>(0.95 * (sorted.size() - 1))];
    }
    std::sort(st.worst.begin(), st.worst.end(),
              [](const auto& a, const auto& b) {
                  return std::abs(a.first - 1) > std::abs(b.first - 1);
              });
    return st;
}

struct DeformMeasure {
    double rest_volume = 0, posed_volume = 0, volume_ratio = 1;
    double rest_area = 0, posed_area = 0, area_ratio = 1;
    StretchStats stretch;
};

DeformMeasure measure(const Scene& s, int node_idx) {
    const Mesh& m = mesh_of(s, node_idx);
    const std::vector<Vec3> rest = rest_world(s, node_idx);
    const std::vector<Vec3> posed = posed_world(s, node_idx);
    DeformMeasure d;
    d.rest_volume = signed_volume(m, rest);
    d.posed_volume = signed_volume(m, posed);
    if (std::abs(d.rest_volume) > 1e-12)
        d.volume_ratio = d.posed_volume / d.rest_volume;
    d.rest_area = surface_area(m, rest);
    d.posed_area = surface_area(m, posed);
    if (d.rest_area > 1e-12) d.area_ratio = d.posed_area / d.rest_area;
    d.stretch = stretch_stats(m, rest, posed);
    return d;
}

json measure_json(const DeformMeasure& d) {
    return {
        {"rest_volume", d.rest_volume},
        {"posed_volume", d.posed_volume},
        {"volume_ratio", d.volume_ratio},
        {"volume_loss", 1.0 - d.volume_ratio},
        {"rest_area", d.rest_area},
        {"posed_area", d.posed_area},
        {"area_ratio", d.area_ratio},
        {"edge_stretch_mean", d.stretch.mean},
        {"edge_stretch_max", d.stretch.max},
        {"edge_stretch_min", d.stretch.min},
        {"edge_stretch_p95", d.stretch.p95},
        {"edges_stretched", d.stretch.stretched},
        {"edges_compressed", d.stretch.compressed},
    };
}

int axis_index(const std::string& axis, bool& ok) {
    ok = true;
    if (axis == "x") return 0;
    if (axis == "y") return 1;
    if (axis == "z") return 2;
    ok = false;
    return 1;
}

Vec3 axis_vec(int axis) {
    return axis == 0 ? Vec3{1, 0, 0} : axis == 1 ? Vec3{0, 1, 0} : Vec3{0, 0, 1};
}

void add_axis_angle(Vec3& rot_deg, int axis, double angle) {
    if (axis == 0) rot_deg.x += static_cast<float>(angle);
    else if (axis == 1) rot_deg.y += static_cast<float>(angle);
    else rot_deg.z += static_cast<float>(angle);
}

// Simulate rotating `bone` by `angle` degrees about `axis` (added to its
// current pose) on a scene copy; measure the mesh deformation there.
bool simulate(const Scene& s, int node_idx, const std::string& bone, int axis,
              double angle, DeformMeasure& out, std::string& err) {
    const int bi = s.find_node(bone);
    if (bi < 0) { err = "no bone named '" + bone + "'"; return false; }
    if (s.nodes[static_cast<size_t>(bi)].type != NodeType::Bone) {
        err = "node '" + bone + "' is not a bone";
        return false;
    }
    Scene copy = s;
    add_axis_angle(copy.nodes[static_cast<size_t>(bi)].pose_rot, axis, angle);
    out = measure(copy, node_idx);
    return true;
}

// Weight of joint slot `joint` (index into mesh.joints) on a vertex.
double joint_weight(const Mesh& m, size_t vert, int joint) {
    if (vert >= m.skin.size()) return 0;
    const SkinVert& sv = m.skin[vert];
    double w = 0;
    for (int k = 0; k < 4; ++k)
        if (sv.j[k] == joint) w += sv.w[k];
    return w;
}

int joint_slot_of_bone(const Scene& s, const Mesh& m, const std::string& bone) {
    const int bi = s.find_node(bone);
    if (bi < 0) return -1;
    for (size_t j = 0; j < m.joints.size(); ++j)
        if (m.joints[j] == bi) return static_cast<int>(j);
    return -1;
}

std::string joint_name(const Scene& s, const Mesh& m, int joint) {
    if (joint < 0 || joint >= static_cast<int>(m.joints.size())) return "?";
    const int ni = m.joints[static_cast<size_t>(joint)];
    if (ni < 0 || ni >= static_cast<int>(s.nodes.size())) return "?";
    return s.nodes[static_cast<size_t>(ni)].name;
}

struct WeightAudit {
    int verts = 0;
    int bad_sum = 0, orphan = 0, negative = 0, over_one = 0;
    int duplicate_slot = 0, bad_joint = 0, zero_weight = 0;
    double max_sum_dev = 0;
    double gradient_mean = 0, gradient_max = 0;
    int sharp_edges = 0;
    std::vector<std::pair<double, Edge>> worst_gradient;
    std::vector<int> orphan_verts;
};

WeightAudit audit_weights(const Mesh& m) {
    WeightAudit a;
    a.verts = static_cast<int>(m.skin.size());
    for (size_t i = 0; i < m.skin.size(); ++i) {
        const SkinVert& sv = m.skin[i];
        double sum = 0;
        std::set<int> slots;
        bool dup = false;
        for (int k = 0; k < 4; ++k) {
            sum += sv.w[k];
            if (sv.w[k] < -1e-6f) ++a.negative;
            if (sv.w[k] > 1.0f + 1e-6f) ++a.over_one;
            if (sv.w[k] > 1e-6f) {
                if (sv.j[k] >= static_cast<int>(m.joints.size())) ++a.bad_joint;
                if (!slots.insert(sv.j[k]).second) dup = true;
            }
        }
        if (dup) ++a.duplicate_slot;
        const double dev = std::abs(sum - 1.0);
        a.max_sum_dev = std::max(a.max_sum_dev, dev);
        if (dev > 1e-3) ++a.bad_sum;
        if (sum <= 1e-6) {
            ++a.zero_weight;
            ++a.orphan;
            if (a.orphan_verts.size() < 20) a.orphan_verts.push_back(static_cast<int>(i));
        }
    }
    // Gradient: per-edge max |weight difference| over joint slots.
    double gsum = 0;
    int gcount = 0;
    for (const Edge& e : mesh_edges(m)) {
        if (e.a >= m.skin.size() || e.b >= m.skin.size()) continue;
        std::map<int, double> wa, wb;
        for (int k = 0; k < 4; ++k) {
            wa[m.skin[e.a].j[k]] += m.skin[e.a].w[k];
            wb[m.skin[e.b].j[k]] += m.skin[e.b].w[k];
        }
        double g = 0;
        for (const auto& [j, w] : wa) g = std::max(g, std::abs(w - wb[j]));
        for (const auto& [j, w] : wb) g = std::max(g, std::abs(w - wa[j]));
        gsum += g;
        ++gcount;
        a.gradient_max = std::max(a.gradient_max, g);
        if (g > 0.5) ++a.sharp_edges;
        a.worst_gradient.push_back({g, e});
    }
    if (gcount) a.gradient_mean = gsum / gcount;
    std::sort(a.worst_gradient.begin(), a.worst_gradient.end(),
              [](const auto& x, const auto& y) { return x.first > y.first; });
    return a;
}

json audit_json(const WeightAudit& a) {
    json worst = json::array();
    for (size_t i = 0; i < a.worst_gradient.size() && i < 10; ++i)
        worst.push_back({{"edge", {a.worst_gradient[i].second.a,
                                   a.worst_gradient[i].second.b}},
                         {"gradient", a.worst_gradient[i].first}});
    return {
        {"verts", a.verts},
        {"bad_sum", a.bad_sum},
        {"orphan_verts", a.orphan},
        {"orphan_sample", a.orphan_verts},
        {"zero_weight", a.zero_weight},
        {"negative_weights", a.negative},
        {"over_one_weights", a.over_one},
        {"duplicate_slots", a.duplicate_slot},
        {"bad_joint_refs", a.bad_joint},
        {"max_sum_deviation", a.max_sum_dev},
        {"gradient_mean", a.gradient_mean},
        {"gradient_max", a.gradient_max},
        {"sharp_edges", a.sharp_edges},
        {"worst_gradient_edges", worst},
    };
}

// Renormalise one vertex's weights in place; returns true when changed.
bool normalise_vert(SkinVert& sv, int joint_count) {
    bool changed = false;
    // Merge duplicate slots, drop negative / bad-joint entries.
    std::map<int, double> merged;
    for (int k = 0; k < 4; ++k) {
        if (sv.w[k] <= 0) continue;
        if (sv.j[k] >= joint_count) { changed = true; continue; }
        if (merged.count(sv.j[k])) changed = true;
        merged[sv.j[k]] += sv.w[k];
    }
    double sum = 0;
    for (const auto& [j, w] : merged) sum += w;
    if (sum <= 1e-9) return changed;
    std::vector<std::pair<double, int>> ranked;
    for (const auto& [j, w] : merged) ranked.push_back({w / sum, j});
    std::sort(ranked.begin(), ranked.end(),
              [](const auto& x, const auto& y) { return x.first > y.first; });
    SkinVert out;
    double kept = 0;
    for (size_t k = 0; k < ranked.size() && k < 4; ++k) {
        out.j[k] = static_cast<uint16_t>(ranked[k].second);
        out.w[k] = static_cast<float>(ranked[k].first);
        kept += ranked[k].first;
    }
    if (kept > 1e-9 && std::abs(kept - 1.0) > 1e-9)
        for (int k = 0; k < 4; ++k)
            out.w[k] = static_cast<float>(out.w[k] / kept);
    for (int k = 0; k < 4; ++k)
        if (out.j[k] != sv.j[k] || std::abs(out.w[k] - sv.w[k]) > 1e-7f)
            changed = true;
    sv = out;
    return changed;
}

}  // namespace

// ---------------------------------------------------------------- verify deep

DeformResult verify_rig_deep_op(const Scene& s, const json& op) {
    (void)op;
    json bones = json::array();
    json findings = json::array();
    int bone_count = 0, orphan_bones = 0;
    for (size_t i = 0; i < s.nodes.size(); ++i) {
        const Node& n = s.nodes[i];
        if (n.type != NodeType::Bone) continue;
        ++bone_count;
        // Influence census over every skinned mesh that lists this bone.
        int verts = 0, dominant = 0;
        double total = 0, max_w = 0, entropy_sum = 0;
        for (const Mesh& m : s.meshes) {
            int slot = -1;
            for (size_t j = 0; j < m.joints.size(); ++j)
                if (m.joints[j] == static_cast<int>(i)) slot = static_cast<int>(j);
            if (slot < 0) continue;
            for (size_t v = 0; v < m.skin.size(); ++v) {
                const double w = joint_weight(m, v, slot);
                if (w <= 1e-6) continue;
                ++verts;
                total += w;
                max_w = std::max(max_w, w);
                if (w > 0.5) ++dominant;
                entropy_sum += -w * std::log2(w);
            }
        }
        if (verts == 0) {
            ++orphan_bones;
            findings.push_back({{"kind", "orphan_bone"}, {"bone", n.name},
                                {"detail", "bone influences no vertices"}});
        }
        // Bone length vs distance to nearest child bone.
        double child_dist = -1;
        const Vec3 here = transform_point(s.rest_matrix(static_cast<int>(i)), {0, 0, 0});
        for (size_t c = 0; c < s.nodes.size(); ++c) {
            if (s.nodes[c].parent != static_cast<int>(i)) continue;
            if (s.nodes[c].type != NodeType::Bone) continue;
            const Vec3 cp = transform_point(s.rest_matrix(static_cast<int>(c)), {0, 0, 0});
            const double d = length(cp - here);
            if (child_dist < 0 || d < child_dist) child_dist = d;
        }
        double length_ratio = -1;
        if (child_dist > 1e-9 && n.bone_length > 0) {
            length_ratio = n.bone_length / child_dist;
            if (length_ratio < 0.5 || length_ratio > 2.0)
                findings.push_back(
                    {{"kind", "bone_length_mismatch"}, {"bone", n.name},
                     {"bone_length", n.bone_length},
                     {"child_distance", child_dist},
                     {"ratio", length_ratio}});
        }
        bones.push_back({{"bone", n.name},
                         {"influenced_verts", verts},
                         {"total_weight", total},
                         {"mean_weight", verts ? total / verts : 0.0},
                         {"max_weight", max_w},
                         {"dominant_verts", dominant},
                         {"mean_entropy_bits", verts ? entropy_sum / verts : 0.0},
                         {"bone_length", n.bone_length},
                         {"child_distance", child_dist},
                         {"length_ratio", length_ratio}});
    }
    DeformResult r;
    r.message = "rig deep: " + std::to_string(bone_count) + " bone(s), " +
                std::to_string(orphan_bones) + " orphan, " +
                std::to_string(findings.size()) + " finding(s)";
    r.data = {{"bones", bones},
              {"bone_count", bone_count},
              {"orphan_bones", orphan_bones},
              {"findings", findings},
              {"finding_count", findings.size()}};
    return r;
}

DeformResult verify_anim_deep_op(const Scene& s, const json& op) {
    const std::string clip_name = str_of(op, "clip");
    json clips = json::array();
    json findings = json::array();
    int checked = 0;
    for (const Clip& clip : s.clips) {
        if (!clip_name.empty() && clip.name != clip_name) continue;
        ++checked;
        json tracks = json::array();
        for (const Track& t : clip.tracks) {
            double max_vel_jump = 0, max_overshoot = 0, loop_delta = 0;
            int jump_frame = -1;
            const auto& keys = t.keys;
            for (size_t k = 1; k + 1 < keys.size(); ++k) {
                const double dt_in = std::max(1, keys[k].frame - keys[k - 1].frame);
                const double dt_out = std::max(1, keys[k + 1].frame - keys[k].frame);
                const Vec3 v_in = (keys[k].value - keys[k - 1].value) *
                                  static_cast<float>(1.0 / dt_in);
                const Vec3 v_out = (keys[k + 1].value - keys[k].value) *
                                   static_cast<float>(1.0 / dt_out);
                const double jump = length(v_out - v_in);
                if (jump > max_vel_jump) {
                    max_vel_jump = jump;
                    jump_frame = keys[k].frame;
                }
            }
            // Overshoot: cubic Hermite sample of each segment vs the
            // endpoint value range, per component.
            for (size_t k = 0; k + 1 < keys.size(); ++k) {
                const double dt = std::max(1, keys[k + 1].frame - keys[k].frame);
                const float a[3] = {keys[k].value.x, keys[k].value.y, keys[k].value.z};
                const float b[3] = {keys[k + 1].value.x, keys[k + 1].value.y,
                                    keys[k + 1].value.z};
                const float m0[3] = {keys[k].out_tan.x, keys[k].out_tan.y,
                                     keys[k].out_tan.z};
                const float m1[3] = {keys[k + 1].in_tan.x, keys[k + 1].in_tan.y,
                                     keys[k + 1].in_tan.z};
                for (int c = 0; c < 3; ++c) {
                    const double lo = std::min(a[c], b[c]);
                    const double hi = std::max(a[c], b[c]);
                    for (int step = 1; step < 16; ++step) {
                        const double u = step / 16.0;
                        const double u2 = u * u, u3 = u2 * u;
                        const double h00 = 2 * u3 - 3 * u2 + 1;
                        const double h10 = u3 - 2 * u2 + u;
                        const double h01 = -2 * u3 + 3 * u2;
                        const double h11 = u3 - u2;
                        const double v = h00 * a[c] + h10 * dt * m0[c] +
                                         h01 * b[c] + h11 * dt * m1[c];
                        max_overshoot = std::max(
                            max_overshoot, std::max(lo - v, v - hi));
                    }
                }
            }
            if (keys.size() >= 2)
                loop_delta = length(keys.back().value - keys.front().value);
            const char* channel = t.channel == Channel::Location    ? "location"
                                  : t.channel == Channel::Rotation  ? "rotation"
                                  : t.channel == Channel::Scale     ? "scale"
                                                                    : "weights";
            tracks.push_back({{"node", t.node},
                              {"channel", channel},
                              {"keys", keys.size()},
                              {"max_velocity_jump", max_vel_jump},
                              {"velocity_jump_frame", jump_frame},
                              {"max_overshoot", max_overshoot},
                              {"loop_delta", loop_delta}});
            if (max_overshoot > 0.05)
                findings.push_back({{"kind", "curve_overshoot"},
                                    {"clip", clip.name}, {"node", t.node},
                                    {"channel", channel},
                                    {"overshoot", max_overshoot}});
            if (loop_delta > 0.05 && keys.size() >= 2 &&
                keys.back().frame > keys.front().frame)
                findings.push_back({{"kind", "loop_seam"},
                                    {"clip", clip.name}, {"node", t.node},
                                    {"channel", channel},
                                    {"loop_delta", loop_delta}});
        }
        clips.push_back({{"clip", clip.name}, {"fps", clip.fps},
                         {"tracks", tracks}});
    }
    if (!clip_name.empty() && checked == 0)
        return fail("verify_anim_deep: no clip named '" + clip_name + "'");
    DeformResult r;
    r.message = "anim deep: " + std::to_string(checked) + " clip(s), " +
                std::to_string(findings.size()) + " finding(s)";
    r.data = {{"clips", clips}, {"findings", findings},
              {"finding_count", findings.size()}};
    return r;
}

DeformResult verify_material_deep_op(const Scene& s, const json& op) {
    (void)op;
    json materials = json::array();
    json findings = json::array();
    for (const Material& mat : s.materials) {
        // Energy budget, per channel, worst channel reported:
        //   diffuse  = albedo * (1-metallic) * (1-transmission)
        //   specular = mix(F0_dielectric, albedo, metallic) * specular_factor
        //   transmitted = transmission * attenuation_color
        // A passive surface cannot return more than it receives:
        // diffuse + specular + transmitted <= 1 per channel.
        const double f0d = std::pow((mat.ior - 1.0) / (mat.ior + 1.0), 2.0);
        const float alb[3] = {mat.albedo.x, mat.albedo.y, mat.albedo.z};
        const float att[3] = {mat.attenuation_color.x, mat.attenuation_color.y,
                              mat.attenuation_color.z};
        double worst = 0;
        int worst_channel = 0;
        for (int c = 0; c < 3; ++c) {
            const double diffuse =
                alb[c] * (1.0 - mat.metallic) * (1.0 - mat.transmission);
            const double specular =
                (f0d * (1.0 - mat.metallic) + alb[c] * mat.metallic) *
                mat.specular_factor;
            const double transmitted = mat.transmission * att[c];
            const double total = diffuse + specular + transmitted;
            if (total > worst) { worst = total; worst_channel = c; }
        }
        const bool conserves = worst <= 1.001;
        if (!conserves)
            findings.push_back({{"kind", "energy_not_conserved"},
                                {"material", mat.name},
                                {"worst_channel", worst_channel},
                                {"energy_out", worst}});
        if (mat.opacity < 0.999f && mat.transmission > 0.001f)
            findings.push_back({{"kind", "opacity_plus_transmission"},
                                {"material", mat.name},
                                {"opacity", mat.opacity},
                                {"transmission", mat.transmission},
                                {"detail", "both fade paths active; "
                                           "transmission already replaces "
                                           "diffuse, opacity double-counts"}});
        if (mat.metallic > 0.5f && mat.sss > 0.01f)
            findings.push_back({{"kind", "metallic_subsurface"},
                                {"material", mat.name},
                                {"metallic", mat.metallic},
                                {"sss", mat.sss}});
        materials.push_back({{"material", mat.name},
                             {"energy_out_worst_channel", worst},
                             {"worst_channel", worst_channel},
                             {"f0_dielectric", f0d},
                             {"conserves_energy", conserves},
                             {"emission", mat.emission}});
    }
    DeformResult r;
    r.message = "material deep: " + std::to_string(s.materials.size()) +
                " material(s), " + std::to_string(findings.size()) +
                " finding(s)";
    r.data = {{"materials", materials}, {"findings", findings},
              {"finding_count", findings.size()}};
    return r;
}

DeformResult verify_physics_deep_op(const Scene& s, const json& op) {
    std::string err;
    const int node_idx = resolve_mesh_node(s, op, err);
    if (node_idx < 0) return fail("verify_physics_deep: " + err);
    const Mesh& m = mesh_of(s, node_idx);
    const std::vector<Vec3> pos = rest_world(s, node_idx);
    // Tetrahedral integration over fan triangles (signed): volume,
    // centre of mass, inertia tensor diagonal about the COM.
    double volume = 0;
    Vec3 com{0, 0, 0};
    double ixx = 0, iyy = 0, izz = 0;
    for (const Face& f : m.faces) {
        if (f.v.size() < 3) continue;
        const Vec3 a = pos[f.v[0]];
        for (size_t k = 1; k + 1 < f.v.size(); ++k) {
            const Vec3 b = pos[f.v[k]];
            const Vec3 c = pos[f.v[k + 1]];
            const double v = dot(a, cross(b, c)) / 6.0;
            volume += v;
            com += (a + b + c) * static_cast<float>(v / 4.0);
            // Inertia of tetrahedron (origin, a, b, c), density 1:
            // I = V/10 * sum over vertex pairs of the standard form.
            const Vec3 vs[3] = {a, b, c};
            for (int p = 0; p < 3; ++p)
                for (int q = 0; q < 3; ++q) {
                    const double w = (p == q ? 2.0 : 1.0) * v / 20.0;
                    ixx += w * (vs[p].y * vs[q].y + vs[p].z * vs[q].z);
                    iyy += w * (vs[p].x * vs[q].x + vs[p].z * vs[q].z);
                    izz += w * (vs[p].x * vs[q].x + vs[p].y * vs[q].y);
                }
        }
    }
    if (std::abs(volume) < 1e-12)
        return fail("verify_physics_deep: mesh '" + m.name +
                    "' has zero signed volume (open or flat); mass/inertia "
                    "cannot be integrated");
    com = com / static_cast<float>(volume);
    // Parallel-axis shift to COM (density 1, mass = volume).
    ixx -= volume * (com.y * com.y + com.z * com.z);
    iyy -= volume * (com.x * com.x + com.z * com.z);
    izz -= volume * (com.x * com.x + com.y * com.y);
    const double density = num_of(op, "density", 1000.0);
    if (!(density > 0))
        return fail("verify_physics_deep: density must be positive");
    const double mass = std::abs(volume) * density;
    json findings = json::array();
    const MeshStats stats = mesh_stats(m);
    if (!stats.watertight())
        findings.push_back({{"kind", "not_watertight"},
                            {"boundary_edges", stats.boundary_edges},
                            {"nonmanifold_edges", stats.nonmanifold_edges},
                            {"detail", "volume integral is approximate "
                                       "for an open mesh"}});
    if (volume < 0)
        findings.push_back({{"kind", "inverted_winding"},
                            {"signed_volume", volume}});
    json data = {{"target", s.nodes[static_cast<size_t>(node_idx)].name},
                 {"volume", volume},
                 {"abs_volume", std::abs(volume)},
                 {"centre_of_mass", vec_json(com)},
                 {"density", density},
                 {"mass", mass},
                 {"inertia_diag_density1", {ixx, iyy, izz}},
                 {"inertia_diag", {ixx * density, iyy * density, izz * density}},
                 {"radius_of_gyration",
                  std::sqrt(std::max(0.0, (ixx + iyy + izz) /
                                              (2.0 * std::abs(volume))))},
                 {"watertight", stats.watertight()},
                 {"findings", findings}};
    if (op.contains("mass") && op["mass"].is_number()) {
        const double given = op["mass"].get<double>();
        const double implied_density = given / std::abs(volume);
        data["given_mass"] = given;
        data["implied_density"] = implied_density;
        // Plausible solid densities: cork ~200 to tungsten ~19300 kg/m3
        // in world-units-as-metres; outside that, name it.
        const bool plausible = implied_density >= 50 && implied_density <= 25000;
        data["density_plausible"] = plausible;
        if (!plausible)
            findings.push_back({{"kind", "implausible_density"},
                                {"implied_density", implied_density}});
        data["findings"] = findings;
    }
    DeformResult r;
    r.message = "physics deep: volume " + std::to_string(volume) +
                ", mass " + std::to_string(mass) + " at density " +
                std::to_string(density);
    r.data = data;
    return r;
}

// ------------------------------------------------------------- read-only deform

DeformResult skin_weight_audit_op(const Scene& s, const json& op) {
    std::string err;
    const int node_idx = resolve_mesh_node(s, op, err);
    if (node_idx < 0) return fail("skin_weight_audit: " + err);
    const Mesh& m = mesh_of(s, node_idx);
    if (m.skin.empty())
        return fail("skin_weight_audit: mesh '" + m.name + "' is not skinned");
    DeformResult r;
    r.data = audit_json(audit_weights(m));
    r.data["target"] = s.nodes[static_cast<size_t>(node_idx)].name;
    r.data["joints"] = m.joints.size();
    r.message = "skin audit '" + m.name + "': " +
                std::to_string(r.data["bad_sum"].get<int>()) + " bad sum(s), " +
                std::to_string(r.data["orphan_verts"].get<int>()) + " orphan(s)";
    return r;
}

DeformResult weight_gradient_report_op(const Scene& s, const json& op) {
    std::string err;
    const int node_idx = resolve_mesh_node(s, op, err);
    if (node_idx < 0) return fail("weight_gradient_report: " + err);
    const Mesh& m = mesh_of(s, node_idx);
    if (m.skin.empty())
        return fail("weight_gradient_report: mesh '" + m.name +
                    "' is not skinned");
    const WeightAudit a = audit_weights(m);
    json worst = json::array();
    const int limit = std::max(1, std::min(50, int_of(op, "limit", 10)));
    for (size_t i = 0; i < a.worst_gradient.size() &&
                       i < static_cast<size_t>(limit);
         ++i)
        worst.push_back({{"edge", {a.worst_gradient[i].second.a,
                                   a.worst_gradient[i].second.b}},
                         {"gradient", a.worst_gradient[i].first}});
    DeformResult r;
    r.data = {{"target", s.nodes[static_cast<size_t>(node_idx)].name},
              {"gradient_mean", a.gradient_mean},
              {"gradient_max", a.gradient_max},
              {"sharp_edges_over_0_5", a.sharp_edges},
              {"worst_edges", worst}};
    r.message = "weight gradient '" + m.name + "': mean " +
                std::to_string(a.gradient_mean) + ", max " +
                std::to_string(a.gradient_max);
    return r;
}

DeformResult deform_quality_report_op(const Scene& s, const json& op) {
    std::string err;
    const int node_idx = resolve_mesh_node(s, op, err);
    if (node_idx < 0) return fail("deform_quality_report: " + err);
    const DeformMeasure d = measure(s, node_idx);
    DeformResult r;
    r.data = measure_json(d);
    r.data["target"] = s.nodes[static_cast<size_t>(node_idx)].name;
    r.data["skinned"] = !mesh_of(s, node_idx).skin.empty();
    r.message = "deform quality: volume ratio " +
                std::to_string(d.volume_ratio) + ", max edge stretch " +
                std::to_string(d.stretch.max);
    return r;
}

DeformResult deform_volume_report_op(const Scene& s, const json& op) {
    (void)op;
    json meshes = json::array();
    double total_rest = 0, total_posed = 0;
    for (size_t i = 0; i < s.nodes.size(); ++i) {
        if (s.nodes[i].mesh < 0 ||
            s.nodes[i].mesh >= static_cast<int>(s.meshes.size()))
            continue;
        const DeformMeasure d = measure(s, static_cast<int>(i));
        total_rest += d.rest_volume;
        total_posed += d.posed_volume;
        meshes.push_back({{"target", s.nodes[i].name},
                          {"rest_volume", d.rest_volume},
                          {"posed_volume", d.posed_volume},
                          {"volume_ratio", d.volume_ratio},
                          {"volume_loss", 1.0 - d.volume_ratio}});
    }
    DeformResult r;
    r.data = {{"meshes", meshes},
              {"total_rest_volume", total_rest},
              {"total_posed_volume", total_posed},
              {"total_volume_ratio",
               std::abs(total_rest) > 1e-12 ? total_posed / total_rest : 1.0}};
    r.message = "volume report: " + std::to_string(meshes.size()) +
                " mesh(es)";
    return r;
}

DeformResult deform_stretch_map_op(const Scene& s, const json& op) {
    std::string err;
    const int node_idx = resolve_mesh_node(s, op, err);
    if (node_idx < 0) return fail("deform_stretch_map: " + err);
    const Mesh& m = mesh_of(s, node_idx);
    const DeformMeasure d = measure(s, node_idx);
    const int limit = std::max(1, std::min(100, int_of(op, "limit", 20)));
    json worst = json::array();
    for (size_t i = 0; i < d.stretch.worst.size() &&
                       i < static_cast<size_t>(limit);
         ++i)
        worst.push_back({{"edge", {d.stretch.worst[i].second.a,
                                   d.stretch.worst[i].second.b}},
                         {"ratio", d.stretch.worst[i].first}});
    // Per-face area ratio extremes.
    const std::vector<Vec3> rest = rest_world(s, node_idx);
    const std::vector<Vec3> posed = posed_world(s, node_idx);
    double face_max = 1, face_min = 1;
    int face_max_i = -1, face_min_i = -1;
    for (size_t fi = 0; fi < m.faces.size(); ++fi) {
        const Face& f = m.faces[fi];
        if (f.v.size() < 3) continue;
        auto tri_area = [](const std::vector<Vec3>& p, const Face& fc) {
            double a = 0;
            for (size_t k = 1; k + 1 < fc.v.size(); ++k)
                a += 0.5 * length(cross(p[fc.v[k]] - p[fc.v[0]],
                                        p[fc.v[k + 1]] - p[fc.v[0]]));
            return a;
        };
        const double ra = tri_area(rest, f);
        if (ra < 1e-12) continue;
        const double ratio = tri_area(posed, f) / ra;
        if (ratio > face_max) { face_max = ratio; face_max_i = static_cast<int>(fi); }
        if (ratio < face_min) { face_min = ratio; face_min_i = static_cast<int>(fi); }
    }
    DeformResult r;
    r.data = measure_json(d);
    r.data["target"] = s.nodes[static_cast<size_t>(node_idx)].name;
    r.data["worst_edges"] = worst;
    r.data["face_area_ratio_max"] = face_max;
    r.data["face_area_ratio_max_face"] = face_max_i;
    r.data["face_area_ratio_min"] = face_min;
    r.data["face_area_ratio_min_face"] = face_min_i;
    r.message = "stretch map '" + m.name + "': max edge ratio " +
                std::to_string(d.stretch.max) + ", min " +
                std::to_string(d.stretch.min);
    return r;
}

DeformResult deform_twist_report_op(const Scene& s, const json& op) {
    std::string err;
    const int node_idx = resolve_mesh_node(s, op, err);
    if (node_idx < 0) return fail("deform_twist_report: " + err);
    const std::string bone = str_of(op, "bone");
    if (bone.empty())
        return fail("deform_twist_report: 'bone' is required");
    bool axis_ok = true;
    const int axis = axis_index(str_of(op, "axis", "y"), axis_ok);
    if (!axis_ok)
        return fail("deform_twist_report: axis must be x, y or z");
    const double angle = num_of(op, "angle", 180.0);
    DeformMeasure sim;
    if (!simulate(s, node_idx, bone, axis, angle, sim, err))
        return fail("deform_twist_report: " + err);
    // Cross-section collapse: bin vertices by rest position along the
    // bone axis; per bin, mean squared radial distance posed vs rest.
    // Candy-wrapper collapse shows as a deep minimum in the blend zone.
    const int bi = s.find_node(bone);
    const Vec3 bone_pos =
        transform_point(s.rest_matrix(bi), {0, 0, 0});
    const Vec3 axis_dir = normalize(transform_dir(
        s.rest_matrix(bi), axis_vec(axis)));
    Scene copy = s;
    add_axis_angle(copy.nodes[static_cast<size_t>(bi)].pose_rot, axis, angle);
    const std::vector<Vec3> rest = rest_world(s, node_idx);
    const std::vector<Vec3> posed = posed_world(copy, node_idx);
    const int bins = 10;
    double lo = 1e30, hi = -1e30;
    std::vector<double> along(rest.size());
    for (size_t i = 0; i < rest.size(); ++i) {
        along[i] = dot(rest[i] - bone_pos, axis_dir);
        lo = std::min(lo, along[i]);
        hi = std::max(hi, along[i]);
    }
    json sections = json::array();
    double min_ratio = 1;
    int min_bin = -1;
    for (int b = 0; b < bins; ++b) {
        double rest_r2 = 0, posed_r2 = 0;
        int count = 0;
        const double b_lo = lo + (hi - lo) * b / bins;
        const double b_hi = lo + (hi - lo) * (b + 1) / bins;
        for (size_t i = 0; i < rest.size(); ++i) {
            if (along[i] < b_lo || (b + 1 < bins && along[i] >= b_hi)) continue;
            const Vec3 rr = (rest[i] - bone_pos) -
                            axis_dir * static_cast<float>(along[i]);
            const double pa = dot(posed[i] - bone_pos, axis_dir);
            const Vec3 pr = (posed[i] - bone_pos) -
                            axis_dir * static_cast<float>(pa);
            rest_r2 += dot(rr, rr);
            posed_r2 += dot(pr, pr);
            ++count;
        }
        const double ratio =
            rest_r2 > 1e-12 ? posed_r2 / rest_r2 : 1.0;
        if (count && ratio < min_ratio) { min_ratio = ratio; min_bin = b; }
        sections.push_back({{"bin", b},
                            {"along_min", b_lo},
                            {"along_max", b_hi},
                            {"verts", count},
                            {"section_area_ratio", ratio}});
    }
    DeformResult r;
    r.data = measure_json(sim);
    r.data["target"] = s.nodes[static_cast<size_t>(node_idx)].name;
    r.data["bone"] = bone;
    r.data["axis"] = str_of(op, "axis", "y");
    r.data["angle"] = angle;
    r.data["sections"] = sections;
    r.data["min_section_area_ratio"] = min_ratio;
    r.data["min_section_bin"] = min_bin;
    r.data["candy_wrapper"] = min_ratio < 0.5;
    r.message = "twist '" + bone + "' " + std::to_string(angle) +
                "deg: volume ratio " + std::to_string(sim.volume_ratio) +
                ", min section ratio " + std::to_string(min_ratio);
    return r;
}

DeformResult deform_joint_report_op(const Scene& s, const json& op) {
    std::string err;
    const int node_idx = resolve_mesh_node(s, op, err);
    if (node_idx < 0) return fail("deform_joint_report: " + err);
    const Mesh& m = mesh_of(s, node_idx);
    if (m.skin.empty())
        return fail("deform_joint_report: mesh '" + m.name +
                    "' is not skinned");
    const std::vector<Vec3> rest = rest_world(s, node_idx);
    const std::vector<Vec3> posed = posed_world(s, node_idx);
    json joints = json::array();
    for (size_t j = 0; j < m.joints.size(); ++j) {
        int verts = 0;
        double total_w = 0, disp_sum = 0, disp_max = 0;
        for (size_t v = 0; v < m.skin.size() && v < rest.size(); ++v) {
            const double w = joint_weight(m, v, static_cast<int>(j));
            if (w <= 1e-6) continue;
            ++verts;
            total_w += w;
            const double disp = length(posed[v] - rest[v]) * w;
            disp_sum += disp;
            disp_max = std::max(disp_max, disp);
        }
        joints.push_back({{"joint", joint_name(s, m, static_cast<int>(j))},
                          {"influenced_verts", verts},
                          {"total_weight", total_w},
                          {"weighted_mean_displacement",
                           total_w > 0 ? disp_sum / total_w : 0.0},
                          {"weighted_max_displacement", disp_max}});
    }
    DeformResult r;
    r.data = {{"target", s.nodes[static_cast<size_t>(node_idx)].name},
              {"joints", joints}};
    r.message = "joint report: " + std::to_string(joints.size()) + " joint(s)";
    return r;
}

DeformResult pose_stress_test_op(const Scene& s, const json& op) {
    std::string err;
    const int node_idx = resolve_mesh_node(s, op, err);
    if (node_idx < 0) return fail("pose_stress_test: " + err);
    const Mesh& m = mesh_of(s, node_idx);
    if (m.skin.empty())
        return fail("pose_stress_test: mesh '" + m.name + "' is not skinned");
    std::vector<double> angles = {90, 180, -90, -180};
    if (op.contains("angles") && op["angles"].is_array()) {
        angles.clear();
        for (const auto& a : op["angles"])
            if (a.is_number()) angles.push_back(a.get<double>());
        if (angles.empty())
            return fail("pose_stress_test: 'angles' must hold numbers");
    }
    const std::string only_bone = str_of(op, "bone");
    json joints = json::array();
    std::string worst_bone;
    double worst_loss = -1;
    for (size_t j = 0; j < m.joints.size(); ++j) {
        const std::string name = joint_name(s, m, static_cast<int>(j));
        if (!only_bone.empty() && name != only_bone) continue;
        double joint_worst_loss = -1, joint_worst_stretch = 1;
        std::string joint_worst_case;
        for (int axis = 0; axis < 3; ++axis)
            for (double angle : angles) {
                DeformMeasure sim;
                std::string serr;
                if (!simulate(s, node_idx, name, axis, angle, sim, serr))
                    continue;
                const double loss = 1.0 - sim.volume_ratio;
                if (loss > joint_worst_loss) {
                    joint_worst_loss = loss;
                    joint_worst_case =
                        std::string(1, "xyz"[axis]) + " " +
                        std::to_string(static_cast<int>(angle)) + "deg";
                }
                joint_worst_stretch =
                    std::max(joint_worst_stretch, sim.stretch.max);
            }
        joints.push_back({{"joint", name},
                          {"worst_volume_loss", joint_worst_loss},
                          {"worst_case", joint_worst_case},
                          {"worst_edge_stretch", joint_worst_stretch}});
        if (joint_worst_loss > worst_loss) {
            worst_loss = joint_worst_loss;
            worst_bone = name;
        }
    }
    if (!only_bone.empty() && joints.empty())
        return fail("pose_stress_test: bone '" + only_bone +
                    "' is not a joint of '" + m.name + "'");
    DeformResult r;
    r.data = {{"target", s.nodes[static_cast<size_t>(node_idx)].name},
              {"angles", angles},
              {"joints", joints},
              {"worst_joint", worst_bone},
              {"worst_volume_loss", worst_loss}};
    r.message = "pose stress: worst joint '" + worst_bone +
                "' volume loss " + std::to_string(worst_loss);
    return r;
}

DeformResult deform_compare_op(const Scene& s, const json& op) {
    std::string err;
    const int node_idx = resolve_mesh_node(s, op, err);
    if (node_idx < 0) return fail("deform_compare: " + err);
    const std::string bone = str_of(op, "bone");
    if (bone.empty()) return fail("deform_compare: 'bone' is required");
    bool axis_ok = true;
    const int axis = axis_index(str_of(op, "axis", "y"), axis_ok);
    if (!axis_ok) return fail("deform_compare: axis must be x, y or z");
    const double angle = num_of(op, "angle", 90.0);
    DeformMeasure sim;
    if (!simulate(s, node_idx, bone, axis, angle, sim, err))
        return fail("deform_compare: " + err);
    const DeformMeasure current = measure(s, node_idx);
    DeformResult r;
    r.data = {{"target", s.nodes[static_cast<size_t>(node_idx)].name},
              {"bone", bone},
              {"axis", str_of(op, "axis", "y")},
              {"angle", angle},
              {"current", measure_json(current)},
              {"simulated", measure_json(sim)},
              {"volume_ratio_delta", sim.volume_ratio - current.volume_ratio}};
    r.message = "deform compare '" + bone + "': volume ratio " +
                std::to_string(current.volume_ratio) + " -> " +
                std::to_string(sim.volume_ratio);
    return r;
}

DeformResult corrective_list_op(const Scene& s, const json& op) {
    std::string err;
    const int node_idx = resolve_mesh_node(s, op, err);
    if (node_idx < 0) return fail("corrective_list: " + err);
    const Mesh& m = mesh_of(s, node_idx);
    json shapes = json::array();
    for (const ShapeKey& sh : m.shapes) {
        double max_delta = 0, mean_delta = 0;
        for (const Vec3& d : sh.delta) {
            const double l = length(d);
            max_delta = std::max(max_delta, l);
            mean_delta += l;
        }
        if (!sh.delta.empty()) mean_delta /= sh.delta.size();
        shapes.push_back(
            {{"name", sh.name},
             {"value", sh.value},
             {"corrective", sh.name.rfind("corrective_", 0) == 0},
             {"max_delta", max_delta},
             {"mean_delta", mean_delta}});
    }
    DeformResult r;
    r.data = {{"target", s.nodes[static_cast<size_t>(node_idx)].name},
              {"shape_keys", shapes}};
    r.message = "correctives: " + std::to_string(shapes.size()) +
                " shape key(s)";
    return r;
}

DeformResult deform_gate_op(const Scene& s, const json& op) {
    std::string err;
    const int node_idx = resolve_mesh_node(s, op, err);
    if (node_idx < 0) return fail("deform_gate: " + err);
    const Mesh& m = mesh_of(s, node_idx);
    const double max_loss = num_of(op, "max_volume_loss", 0.25);
    const double max_stretch = num_of(op, "max_edge_stretch", 2.0);
    const DeformMeasure d = measure(s, node_idx);
    json failures = json::array();
    if (1.0 - d.volume_ratio > max_loss)
        failures.push_back({{"check", "volume_loss"},
                            {"measured", 1.0 - d.volume_ratio},
                            {"limit", max_loss}});
    if (d.stretch.max > max_stretch)
        failures.push_back({{"check", "edge_stretch"},
                            {"measured", d.stretch.max},
                            {"limit", max_stretch}});
    if (!m.skin.empty()) {
        const WeightAudit a = audit_weights(m);
        if (a.bad_sum > 0 || a.orphan > 0 || a.bad_joint > 0)
            failures.push_back({{"check", "skin_weights"},
                                {"bad_sum", a.bad_sum},
                                {"orphan_verts", a.orphan},
                                {"bad_joint_refs", a.bad_joint}});
    }
    DeformResult r;
    r.ok = failures.empty();
    r.data = measure_json(d);
    r.data["target"] = s.nodes[static_cast<size_t>(node_idx)].name;
    r.data["passed"] = failures.empty();
    r.data["failures"] = failures;
    r.message = failures.empty()
                    ? "deform gate passed"
                    : "deform gate FAILED: " +
                          std::to_string(failures.size()) + " check(s)";
    return r;
}

DeformResult deform_audit_op(const Scene& s, const json& op) {
    std::string err;
    const int node_idx = resolve_mesh_node(s, op, err);
    if (node_idx < 0) return fail("deform_audit: " + err);
    const Mesh& m = mesh_of(s, node_idx);
    const DeformMeasure d = measure(s, node_idx);
    json checks = json::array();
    int passed = 0, total = 0;
    auto check = [&](const std::string& name, bool ok, json detail) {
        ++total;
        if (ok) ++passed;
        detail["check"] = name;
        detail["passed"] = ok;
        checks.push_back(detail);
    };
    check("volume_preserved", std::abs(1.0 - d.volume_ratio) <= 0.25,
          {{"volume_ratio", d.volume_ratio}});
    check("edge_stretch_bounded", d.stretch.max <= 2.0,
          {{"edge_stretch_max", d.stretch.max}});
    check("area_preserved", std::abs(1.0 - d.area_ratio) <= 0.35,
          {{"area_ratio", d.area_ratio}});
    if (!m.skin.empty()) {
        const WeightAudit a = audit_weights(m);
        check("weights_normalised", a.bad_sum == 0 && a.orphan == 0,
              {{"bad_sum", a.bad_sum}, {"orphan_verts", a.orphan}});
        check("weight_gradient_smooth", a.gradient_max <= 0.9,
              {{"gradient_max", a.gradient_max},
               {"sharp_edges", a.sharp_edges}});
    }
    DeformResult r;
    r.data = measure_json(d);
    r.data["target"] = s.nodes[static_cast<size_t>(node_idx)].name;
    r.data["checks"] = checks;
    r.data["score"] = total ? static_cast<double>(passed) / total : 1.0;
    r.data["passed"] = passed;
    r.data["total"] = total;
    r.message = "deform audit: " + std::to_string(passed) + "/" +
                std::to_string(total) + " checks passed";
    return r;
}

// --------------------------------------------------------------- mutating ops

DeformResult skin_weight_repair_op(Scene& s, const json& op) {
    std::string err;
    const int node_idx = resolve_mesh_node(s, op, err);
    if (node_idx < 0) return fail("skin_weight_repair: " + err);
    Mesh& m = mesh_of(s, node_idx);
    if (m.skin.empty())
        return fail("skin_weight_repair: mesh '" + m.name + "' is not skinned");
    if (m.joints.empty())
        return fail("skin_weight_repair: mesh '" + m.name + "' has no joints");
    const WeightAudit before = audit_weights(m);
    int repaired = 0, orphans_fixed = 0;
    for (size_t v = 0; v < m.skin.size(); ++v) {
        SkinVert& sv = m.skin[v];
        double sum = 0;
        for (int k = 0; k < 4; ++k)
            if (sv.w[k] > 0 && sv.j[k] < static_cast<int>(m.joints.size()))
                sum += sv.w[k];
        if (sum <= 1e-9) {
            // Orphan: bind fully to the nearest joint position.
            int best = 0;
            double best_d = 1e30;
            const Vec3 p = v < m.positions.size() ? m.positions[v] : Vec3{};
            const Vec3 world =
                transform_point(s.rest_matrix(node_idx), p);
            for (size_t j = 0; j < m.joints.size(); ++j) {
                Vec3 jp;
                if (j < m.joint_positions.size())
                    jp = m.joint_positions[j];
                else if (m.joints[j] >= 0 &&
                         m.joints[j] < static_cast<int>(s.nodes.size()))
                    jp = transform_point(s.rest_matrix(m.joints[j]), {0, 0, 0});
                const double d = length(world - jp);
                if (d < best_d) { best_d = d; best = static_cast<int>(j); }
            }
            sv = SkinVert{};
            sv.j[0] = static_cast<uint16_t>(best);
            sv.w[0] = 1.0f;
            ++orphans_fixed;
            ++repaired;
            continue;
        }
        if (normalise_vert(sv, static_cast<int>(m.joints.size()))) ++repaired;
    }
    const WeightAudit after = audit_weights(m);
    DeformResult r;
    r.data = {{"target", s.nodes[static_cast<size_t>(node_idx)].name},
              {"repaired_verts", repaired},
              {"orphans_fixed", orphans_fixed},
              {"before", audit_json(before)},
              {"after", audit_json(after)}};
    r.message = "skin repair '" + m.name + "': " + std::to_string(repaired) +
                " vert(s) repaired, bad sums " +
                std::to_string(before.bad_sum) + " -> " +
                std::to_string(after.bad_sum);
    return r;
}

DeformResult skin_weight_smooth_op(Scene& s, const json& op) {
    std::string err;
    const int node_idx = resolve_mesh_node(s, op, err);
    if (node_idx < 0) return fail("skin_weight_smooth: " + err);
    Mesh& m = mesh_of(s, node_idx);
    if (m.skin.empty())
        return fail("skin_weight_smooth: mesh '" + m.name + "' is not skinned");
    const int iterations = std::max(1, std::min(50, int_of(op, "iterations", 3)));
    const double strength = std::max(0.0, std::min(1.0, num_of(op, "strength", 0.5)));
    const WeightAudit before = audit_weights(m);
    const std::vector<Edge> edges = mesh_edges(m);
    std::vector<std::vector<int>> neighbours(m.skin.size());
    for (const Edge& e : edges) {
        if (e.a < m.skin.size() && e.b < m.skin.size()) {
            neighbours[e.a].push_back(static_cast<int>(e.b));
            neighbours[e.b].push_back(static_cast<int>(e.a));
        }
    }
    const int joint_count = static_cast<int>(m.joints.size());
    for (int it = 0; it < iterations; ++it) {
        std::vector<std::map<int, double>> next(m.skin.size());
        for (size_t v = 0; v < m.skin.size(); ++v) {
            std::map<int, double> acc;
            for (int k = 0; k < 4; ++k)
                if (m.skin[v].w[k] > 0) acc[m.skin[v].j[k]] += m.skin[v].w[k];
            if (!neighbours[v].empty() && strength > 0) {
                std::map<int, double> avg;
                for (int nb : neighbours[v])
                    for (int k = 0; k < 4; ++k)
                        if (m.skin[static_cast<size_t>(nb)].w[k] > 0)
                            avg[m.skin[static_cast<size_t>(nb)].j[k]] +=
                                m.skin[static_cast<size_t>(nb)].w[k] /
                                static_cast<double>(neighbours[v].size());
                std::map<int, double> blended;
                for (const auto& [j, w] : acc)
                    blended[j] += w * (1.0 - strength);
                for (const auto& [j, w] : avg) blended[j] += w * strength;
                acc = blended;
            }
            next[v] = acc;
        }
        for (size_t v = 0; v < m.skin.size(); ++v) {
            SkinVert sv;
            std::vector<std::pair<double, int>> ranked;
            for (const auto& [j, w] : next[v])
                if (w > 1e-9) ranked.push_back({w, j});
            std::sort(ranked.begin(), ranked.end(),
                      [](const auto& x, const auto& y) {
                          return x.first > y.first;
                      });
            double kept = 0;
            for (size_t k = 0; k < ranked.size() && k < 4; ++k) {
                sv.j[k] = static_cast<uint16_t>(ranked[k].second);
                sv.w[k] = static_cast<float>(ranked[k].first);
                kept += ranked[k].first;
            }
            if (kept > 1e-9)
                for (int k = 0; k < 4; ++k)
                    sv.w[k] = static_cast<float>(sv.w[k] / kept);
            m.skin[v] = sv;
            normalise_vert(m.skin[v], joint_count);
        }
    }
    const WeightAudit after = audit_weights(m);
    DeformResult r;
    r.data = {{"target", s.nodes[static_cast<size_t>(node_idx)].name},
              {"iterations", iterations},
              {"strength", strength},
              {"gradient_mean_before", before.gradient_mean},
              {"gradient_mean_after", after.gradient_mean},
              {"gradient_max_before", before.gradient_max},
              {"gradient_max_after", after.gradient_max},
              {"sharp_edges_before", before.sharp_edges},
              {"sharp_edges_after", after.sharp_edges}};
    r.message = "weight smooth '" + m.name + "': gradient mean " +
                std::to_string(before.gradient_mean) + " -> " +
                std::to_string(after.gradient_mean);
    return r;
}

DeformResult skin_weight_prune_op(Scene& s, const json& op) {
    std::string err;
    const int node_idx = resolve_mesh_node(s, op, err);
    if (node_idx < 0) return fail("skin_weight_prune: " + err);
    Mesh& m = mesh_of(s, node_idx);
    if (m.skin.empty())
        return fail("skin_weight_prune: mesh '" + m.name + "' is not skinned");
    const double threshold = num_of(op, "threshold", 0.01);
    if (threshold < 0 || threshold >= 1)
        return fail("skin_weight_prune: threshold must be in [0, 1)");
    const int max_influences =
        std::max(1, std::min(4, int_of(op, "max_influences", 4)));
    int pruned = 0, verts_changed = 0;
    for (SkinVert& sv : m.skin) {
        std::vector<std::pair<double, int>> kept;
        for (int k = 0; k < 4; ++k) {
            if (sv.w[k] <= 0) continue;
            if (sv.w[k] < threshold) { ++pruned; continue; }
            kept.push_back({sv.w[k], sv.j[k]});
        }
        std::sort(kept.begin(), kept.end(),
                  [](const auto& x, const auto& y) { return x.first > y.first; });
        if (static_cast<int>(kept.size()) > max_influences) {
            pruned += static_cast<int>(kept.size()) - max_influences;
            kept.resize(static_cast<size_t>(max_influences));
        }
        if (kept.empty()) continue;  // never orphan a vertex by pruning
        SkinVert out;
        double sum = 0;
        for (size_t k = 0; k < kept.size(); ++k) {
            out.j[k] = static_cast<uint16_t>(kept[k].second);
            out.w[k] = static_cast<float>(kept[k].first);
            sum += kept[k].first;
        }
        for (int k = 0; k < 4; ++k)
            out.w[k] = static_cast<float>(out.w[k] / sum);
        bool changed = false;
        for (int k = 0; k < 4; ++k)
            if (out.j[k] != sv.j[k] || std::abs(out.w[k] - sv.w[k]) > 1e-7f)
                changed = true;
        if (changed) { sv = out; ++verts_changed; }
    }
    DeformResult r;
    r.data = {{"target", s.nodes[static_cast<size_t>(node_idx)].name},
              {"threshold", threshold},
              {"max_influences", max_influences},
              {"pruned_influences", pruned},
              {"verts_changed", verts_changed},
              {"after", audit_json(audit_weights(m))}};
    r.message = "weight prune '" + m.name + "': " + std::to_string(pruned) +
                " influence(s) pruned";
    return r;
}

DeformResult skin_weight_transfer_op(Scene& s, const json& op) {
    std::string err;
    const int node_idx = resolve_mesh_node(s, op, err);
    if (node_idx < 0) return fail("skin_weight_transfer: " + err);
    const std::string source_name = str_of(op, "source");
    if (source_name.empty())
        return fail("skin_weight_transfer: 'source' mesh node is required");
    const int src_idx = s.find_node(source_name);
    if (src_idx < 0 || s.nodes[static_cast<size_t>(src_idx)].mesh < 0)
        return fail("skin_weight_transfer: no mesh node named '" +
                    source_name + "'");
    const Mesh& src = mesh_of(s, src_idx);
    if (src.skin.empty())
        return fail("skin_weight_transfer: source '" + source_name +
                    "' is not skinned");
    Mesh& m = mesh_of(s, node_idx);
    // Map source joints to target joint slots by bone node identity;
    // target adopts source joint list when it has none.
    if (m.joints.empty()) {
        m.joints = src.joints;
        m.joint_positions = src.joint_positions;
        m.inv_bind = src.inv_bind;
    }
    std::map<int, int> slot_map;  // source slot -> target slot
    for (size_t j = 0; j < src.joints.size(); ++j) {
        int found = -1;
        for (size_t t = 0; t < m.joints.size(); ++t)
            if (m.joints[t] == src.joints[j]) found = static_cast<int>(t);
        if (found < 0) {
            found = static_cast<int>(m.joints.size());
            m.joints.push_back(src.joints[j]);
            if (j < src.joint_positions.size())
                m.joint_positions.push_back(src.joint_positions[j]);
            if (j < src.inv_bind.size()) m.inv_bind.push_back(src.inv_bind[j]);
        }
        slot_map[static_cast<int>(j)] = found;
    }
    const std::vector<Vec3> src_world = rest_world(s, src_idx);
    const std::vector<Vec3> dst_world = rest_world(s, node_idx);
    m.skin.assign(m.positions.size(), SkinVert{});
    double dist_sum = 0, dist_max = 0;
    for (size_t v = 0; v < m.positions.size(); ++v) {
        int best = -1;
        double best_d = 1e30;
        for (size_t u = 0; u < src_world.size() && u < src.skin.size(); ++u) {
            const double d = length(dst_world[v] - src_world[u]);
            if (d < best_d) { best_d = d; best = static_cast<int>(u); }
        }
        if (best < 0) continue;
        dist_sum += best_d;
        dist_max = std::max(dist_max, best_d);
        SkinVert sv;
        const SkinVert& ssv = src.skin[static_cast<size_t>(best)];
        for (int k = 0; k < 4; ++k) {
            sv.j[k] = static_cast<uint16_t>(slot_map[ssv.j[k]]);
            sv.w[k] = ssv.w[k];
        }
        m.skin[v] = sv;
        normalise_vert(m.skin[v], static_cast<int>(m.joints.size()));
    }
    DeformResult r;
    r.data = {{"target", s.nodes[static_cast<size_t>(node_idx)].name},
              {"source", source_name},
              {"verts", m.positions.size()},
              {"mean_nearest_distance",
               m.positions.empty() ? 0.0 : dist_sum / m.positions.size()},
              {"max_nearest_distance", dist_max},
              {"after", audit_json(audit_weights(m))}};
    r.message = "weight transfer '" + source_name + "' -> '" + m.name +
                "': mean nearest distance " +
                std::to_string(r.data["mean_nearest_distance"].get<double>());
    return r;
}

DeformResult weight_mirror_op(Scene& s, const json& op) {
    std::string err;
    const int node_idx = resolve_mesh_node(s, op, err);
    if (node_idx < 0) return fail("weight_mirror: " + err);
    Mesh& m = mesh_of(s, node_idx);
    if (m.skin.empty())
        return fail("weight_mirror: mesh '" + m.name + "' is not skinned");
    // Joint slot mirror map by .L/.R (or _L/_R) name suffix.
    auto mirrored_name = [](const std::string& n) -> std::string {
        if (n.size() >= 2) {
            const std::string tail = n.substr(n.size() - 2);
            if (tail == ".L" || tail == "_L")
                return n.substr(0, n.size() - 1) + "R";
            if (tail == ".R" || tail == "_R")
                return n.substr(0, n.size() - 1) + "L";
        }
        return n;
    };
    std::map<int, int> mirror_slot;
    int mirrored_joints = 0;
    for (size_t j = 0; j < m.joints.size(); ++j) {
        const std::string name = joint_name(s, m, static_cast<int>(j));
        const std::string twin = mirrored_name(name);
        int slot = static_cast<int>(j);
        if (twin != name) {
            const int found = joint_slot_of_bone(s, m, twin);
            if (found >= 0) { slot = found; ++mirrored_joints; }
        }
        mirror_slot[static_cast<int>(j)] = slot;
    }
    if (mirrored_joints == 0)
        return fail("weight_mirror: no .L/.R joint pairs on '" + m.name + "'");
    const std::vector<Vec3> world = rest_world(s, node_idx);
    const std::vector<SkinVert> old = m.skin;
    int changed = 0;
    for (size_t v = 0; v < m.skin.size() && v < world.size(); ++v) {
        Vec3 mirrored = world[v];
        mirrored.x = -mirrored.x;
        int best = -1;
        double best_d = 1e30;
        for (size_t u = 0; u < world.size(); ++u) {
            const double d = length(mirrored - world[u]);
            if (d < best_d) { best_d = d; best = static_cast<int>(u); }
        }
        if (best < 0 || static_cast<size_t>(best) >= old.size()) continue;
        SkinVert sv;
        const SkinVert& osv = old[static_cast<size_t>(best)];
        for (int k = 0; k < 4; ++k) {
            sv.j[k] = static_cast<uint16_t>(mirror_slot[osv.j[k]]);
            sv.w[k] = osv.w[k];
        }
        bool diff = false;
        for (int k = 0; k < 4; ++k)
            if (sv.j[k] != m.skin[v].j[k] ||
                std::abs(sv.w[k] - m.skin[v].w[k]) > 1e-7f)
                diff = true;
        if (diff) ++changed;
        m.skin[v] = sv;
        normalise_vert(m.skin[v], static_cast<int>(m.joints.size()));
    }
    DeformResult r;
    r.data = {{"target", s.nodes[static_cast<size_t>(node_idx)].name},
              {"mirrored_joints", mirrored_joints},
              {"verts_changed", changed},
              {"after", audit_json(audit_weights(m))}};
    r.message = "weight mirror '" + m.name + "': " +
                std::to_string(changed) + " vert(s) changed";
    return r;
}

// Corrective weight curve: sharpen one bone's weight distribution,
// w' = w^p / (w^p + (1-w)^p), other joints scaled to fill 1-w'.
// Linear-blend skinning collapses the w=0.5 blend zone to the bone
// axis under a 180-degree twist, and no pre-skin shape delta can fix
// those vertices (the averaged rotation annihilates radial offsets).
// Narrowing the blend zone is the corrective that actually preserves
// volume; the trade is a sharper transition, measured in the result.
void sharpen_bone_weights(Mesh& m, int slot, double exponent) {
    if (exponent <= 1.0) return;
    for (size_t v = 0; v < m.skin.size(); ++v) {
        const double w = joint_weight(m, v, slot);
        if (w <= 1e-9 || w >= 1.0 - 1e-9) continue;
        // Exponent >= 50 is the snap limit: w >= 0.5 binds fully to
        // this bone, below binds fully away. The exact w=0.5 ring is
        // the fixed point of every finite exponent and the centre of
        // candy-wrapper collapse; snapping it to one side preserves
        // volume at the cost of a sharp transition (measured).
        double nw;
        if (exponent >= 50.0) {
            nw = w >= 0.5 ? 1.0 : 0.0;
        } else {
            const double wp = std::pow(w, exponent);
            const double op = std::pow(1.0 - w, exponent);
            nw = wp / (wp + op);
        }
        const double other_scale = (1.0 - nw) / (1.0 - w);
        SkinVert& sv = m.skin[v];
        for (int k = 0; k < 4; ++k) {
            if (sv.w[k] <= 0) continue;
            sv.w[k] = static_cast<float>(
                sv.j[k] == slot ? nw * (sv.w[k] / w)
                                : sv.w[k] * other_scale);
        }
        normalise_vert(sv, static_cast<int>(m.joints.size()));
    }
}

DeformResult deform_correct_op(Scene& s, const json& op) {
    std::string err;
    const int node_idx = resolve_mesh_node(s, op, err);
    if (node_idx < 0) return fail("deform_correct: " + err);
    Mesh& m = mesh_of(s, node_idx);
    if (m.skin.empty())
        return fail("deform_correct: mesh '" + m.name + "' is not skinned");
    const std::string bone = str_of(op, "bone");
    if (bone.empty()) return fail("deform_correct: 'bone' is required");
    bool axis_ok = true;
    const std::string axis_name = str_of(op, "axis", "y");
    const int axis = axis_index(axis_name, axis_ok);
    if (!axis_ok) return fail("deform_correct: axis must be x, y or z");
    const double angle = num_of(op, "angle", 180.0);
    const int bi = s.find_node(bone);
    if (bi < 0 || s.nodes[static_cast<size_t>(bi)].type != NodeType::Bone)
        return fail("deform_correct: no bone named '" + bone + "'");
    const int slot = joint_slot_of_bone(s, m, bone);
    if (slot < 0)
        return fail("deform_correct: bone '" + bone +
                    "' is not a joint of '" + m.name + "'");
    DeformMeasure before;
    if (!simulate(s, node_idx, bone, axis, angle, before, err))
        return fail("deform_correct: " + err);
    if (std::abs(before.rest_volume) < 1e-12)
        return fail("deform_correct: mesh '" + m.name +
                    "' has zero rest volume; nothing to preserve");

    // Corrective delta: radial expansion away from the bone axis, scaled
    // by the blend factor 4w(1-w) (peak where skinning blends half/half —
    // where candy-wrapper collapse lives; fully-bound verts rotate
    // rigidly and need nothing). Gain searched against measured posed
    // volume on scene copies; the best gain wins, named in the result.
    const Vec3 bone_pos = transform_point(s.rest_matrix(bi), {0, 0, 0});
    const Vec3 axis_dir =
        normalize(transform_dir(s.rest_matrix(bi), axis_vec(axis)));
    const std::vector<Vec3> rest = rest_world(s, node_idx);
    const Mat4 inv_mesh = invert_affine(s.rest_matrix(node_idx));
    // Delta has two components: radial expansion (helps bend/blend
    // zones) and axial expansion away from the joint plane. Axial is
    // the component that survives a 180-degree twist: at w=0.5 the
    // averaged skinning rotation annihilates radial offsets but keeps
    // axis-parallel ones, so stretching the collapsed zone along the
    // bone restores the volume the cones lost.
    auto build_delta = [&](double gain, double axial_gain) {
        std::vector<Vec3> delta(m.positions.size(), Vec3{0, 0, 0});
        for (size_t v = 0; v < m.positions.size() && v < rest.size(); ++v) {
            const double w = joint_weight(m, v, slot);
            const double blend = 4.0 * w * (1.0 - w);
            if (blend < 1e-6) continue;
            const Vec3 rel = rest[v] - bone_pos;
            const double along = dot(rel, axis_dir);
            const Vec3 radial =
                rel - axis_dir * static_cast<float>(along);
            const double sign = along >= 0 ? 1.0 : -1.0;
            const Vec3 world_delta =
                radial * static_cast<float>(gain * blend) +
                axis_dir * static_cast<float>(axial_gain * blend * sign);
            delta[v] = transform_dir(inv_mesh, world_delta);
        }
        return delta;
    };
    const std::string shape_name =
        str_of(op, "name",
               "corrective_" + bone + "_" + axis_name +
                   std::to_string(static_cast<int>(std::llround(angle))));
    double best_gain = 0, best_ratio = before.volume_ratio;
    double best_exponent = 1.0, best_axial = 0.0;
    for (double exponent : {1.0, 2.0, 4.0, 100.0})
    for (double gain : {0.0, 0.5})
    for (double axial = 0.0; axial <= 2.0001; axial += 0.1) {
        Scene copy = s;
        Mesh& cm = mesh_of(copy, node_idx);
        sharpen_bone_weights(cm, slot, exponent);
        cm.shapes.erase(
            std::remove_if(cm.shapes.begin(), cm.shapes.end(),
                           [&](const ShapeKey& sh) {
                               return sh.name == shape_name;
                           }),
            cm.shapes.end());
        ShapeKey sh;
        sh.name = shape_name;
        sh.delta = build_delta(gain, axial);
        sh.value = 1.0f;
        cm.shapes.push_back(sh);
        add_axis_angle(copy.nodes[static_cast<size_t>(bi)].pose_rot, axis,
                       angle);
        const DeformMeasure trial = measure(copy, node_idx);
        if (std::abs(1.0 - trial.volume_ratio) <
            std::abs(1.0 - best_ratio)) {
            best_ratio = trial.volume_ratio;
            best_gain = gain;
            best_axial = axial;
            best_exponent = exponent;
        }
    }
    // Commit: sharpen weights, replace any same-named shape, set
    // value 1, apply the pose
    // so the scene sits in the corrected state the numbers describe.
    m.shapes.erase(std::remove_if(m.shapes.begin(), m.shapes.end(),
                                  [&](const ShapeKey& sh) {
                                      return sh.name == shape_name;
                                  }),
                   m.shapes.end());
    sharpen_bone_weights(m, slot, best_exponent);
    ShapeKey shape;
    shape.name = shape_name;
    shape.delta = build_delta(best_gain, best_axial);
    shape.value = 1.0f;
    m.shapes.push_back(shape);
    add_axis_angle(s.nodes[static_cast<size_t>(bi)].pose_rot, axis, angle);
    const DeformMeasure after = measure(s, node_idx);
    DeformResult r;
    r.data = {{"target", s.nodes[static_cast<size_t>(node_idx)].name},
              {"bone", bone},
              {"axis", axis_name},
              {"angle", angle},
              {"shape_key", shape_name},
              {"gain", best_gain},
              {"weight_exponent", best_exponent},
              {"axial_gain", best_axial},
              {"volume_ratio_before", before.volume_ratio},
              {"volume_loss_before", 1.0 - before.volume_ratio},
              {"volume_ratio_after", after.volume_ratio},
              {"volume_loss_after", 1.0 - after.volume_ratio},
              {"edge_stretch_max_before", before.stretch.max},
              {"edge_stretch_max_after", after.stretch.max},
              {"note", "weight curve sharpened (exponent in result) and shape "
                       "value is 1 with pose applied; set shape value "
                       "with the pose (corrective_apply)"}};
    r.message = "deform correct '" + bone + "': volume loss " +
                std::to_string(1.0 - before.volume_ratio) + " -> " +
                std::to_string(1.0 - after.volume_ratio) + " (gain " +
                std::to_string(best_gain) + ")";
    return r;
}

DeformResult deform_volume_restore_op(Scene& s, const json& op) {
    std::string err;
    const int node_idx = resolve_mesh_node(s, op, err);
    if (node_idx < 0) return fail("deform_volume_restore: " + err);
    Mesh& m = mesh_of(s, node_idx);
    const DeformMeasure before = measure(s, node_idx);
    if (std::abs(before.rest_volume) < 1e-12 ||
        std::abs(before.posed_volume) < 1e-12)
        return fail("deform_volume_restore: mesh '" + m.name +
                    "' has zero volume on one side of the pose");
    // Uniform expansion shape about the rest centroid, gain searched so
    // posed volume returns to rest volume.
    const std::vector<Vec3> rest = rest_world(s, node_idx);
    Vec3 centroid{0, 0, 0};
    for (const Vec3& p : rest) centroid += p;
    if (!rest.empty())
        centroid = centroid / static_cast<float>(rest.size());
    const Mat4 inv_mesh = invert_affine(s.rest_matrix(node_idx));
    const std::string shape_name = str_of(op, "name", "corrective_volume");
    auto build_delta = [&](double gain) {
        std::vector<Vec3> delta(m.positions.size(), Vec3{0, 0, 0});
        for (size_t v = 0; v < m.positions.size() && v < rest.size(); ++v)
            delta[v] = transform_dir(
                inv_mesh, (rest[v] - centroid) * static_cast<float>(gain));
        return delta;
    };
    double best_gain = 0, best_ratio = before.volume_ratio;
    for (double gain = -0.5; gain <= 0.5001; gain += 0.01) {
        if (std::abs(gain) < 1e-9) continue;
        Scene copy = s;
        Mesh& cm = mesh_of(copy, node_idx);
        cm.shapes.erase(
            std::remove_if(cm.shapes.begin(), cm.shapes.end(),
                           [&](const ShapeKey& sh) {
                               return sh.name == shape_name;
                           }),
            cm.shapes.end());
        ShapeKey sh;
        sh.name = shape_name;
        sh.delta = build_delta(gain);
        sh.value = 1.0f;
        cm.shapes.push_back(sh);
        const DeformMeasure trial = measure(copy, node_idx);
        if (std::abs(1.0 - trial.volume_ratio) <
            std::abs(1.0 - best_ratio)) {
            best_ratio = trial.volume_ratio;
            best_gain = gain;
        }
    }
    m.shapes.erase(std::remove_if(m.shapes.begin(), m.shapes.end(),
                                  [&](const ShapeKey& sh) {
                                      return sh.name == shape_name;
                                  }),
                   m.shapes.end());
    ShapeKey shape;
    shape.name = shape_name;
    shape.delta = build_delta(best_gain);
    shape.value = 1.0f;
    m.shapes.push_back(shape);
    const DeformMeasure after = measure(s, node_idx);
    DeformResult r;
    r.data = {{"target", s.nodes[static_cast<size_t>(node_idx)].name},
              {"shape_key", shape_name},
              {"gain", best_gain},
              {"volume_ratio_before", before.volume_ratio},
              {"volume_ratio_after", after.volume_ratio},
              {"volume_loss_before", 1.0 - before.volume_ratio},
              {"volume_loss_after", 1.0 - after.volume_ratio}};
    r.message = "volume restore '" + m.name + "': ratio " +
                std::to_string(before.volume_ratio) + " -> " +
                std::to_string(after.volume_ratio);
    return r;
}

DeformResult deform_relax_op(Scene& s, const json& op) {
    std::string err;
    const int node_idx = resolve_mesh_node(s, op, err);
    if (node_idx < 0) return fail("deform_relax: " + err);
    Mesh& m = mesh_of(s, node_idx);
    if (m.positions.empty() || m.faces.empty())
        return fail("deform_relax: mesh '" + m.name + "' has no faces");
    const int iterations = std::max(1, std::min(100, int_of(op, "iterations", 5)));
    const double strength = std::max(0.0, std::min(1.0, num_of(op, "strength", 0.3)));
    const std::vector<Vec3> rest_before = rest_world(s, node_idx);
    const double volume_before = signed_volume(m, rest_before);
    const double area_before = surface_area(m, rest_before);
    // Taubin lambda/mu smoothing on base positions: relaxes faceting
    // without the volume shrinkage plain Laplacian causes.
    const std::vector<Edge> edges = mesh_edges(m);
    std::vector<std::vector<int>> neighbours(m.positions.size());
    for (const Edge& e : edges) {
        neighbours[e.a].push_back(static_cast<int>(e.b));
        neighbours[e.b].push_back(static_cast<int>(e.a));
    }
    auto step = [&](double factor) {
        std::vector<Vec3> next = m.positions;
        for (size_t v = 0; v < m.positions.size(); ++v) {
            if (neighbours[v].empty()) continue;
            Vec3 avg{0, 0, 0};
            for (int nb : neighbours[v]) avg += m.positions[static_cast<size_t>(nb)];
            avg = avg / static_cast<float>(neighbours[v].size());
            next[v] = m.positions[v] +
                      (avg - m.positions[v]) * static_cast<float>(factor);
        }
        m.positions = next;
    };
    for (int it = 0; it < iterations; ++it) {
        step(strength);
        step(-strength * 1.02);
    }
    mesh_sync_render(m);
    const std::vector<Vec3> rest_after = rest_world(s, node_idx);
    const double volume_after = signed_volume(m, rest_after);
    const double area_after = surface_area(m, rest_after);
    DeformResult r;
    r.data = {{"target", s.nodes[static_cast<size_t>(node_idx)].name},
              {"iterations", iterations},
              {"strength", strength},
              {"volume_before", volume_before},
              {"volume_after", volume_after},
              {"area_before", area_before},
              {"area_after", area_after}};
    r.message = "deform relax '" + m.name + "': area " +
                std::to_string(area_before) + " -> " +
                std::to_string(area_after);
    return r;
}

DeformResult corrective_apply_op(Scene& s, const json& op) {
    std::string err;
    const int node_idx = resolve_mesh_node(s, op, err);
    if (node_idx < 0) return fail("corrective_apply: " + err);
    Mesh& m = mesh_of(s, node_idx);
    const std::string name = str_of(op, "name");
    if (name.empty()) return fail("corrective_apply: 'name' is required");
    ShapeKey* shape = nullptr;
    for (ShapeKey& sh : m.shapes)
        if (sh.name == name) shape = &sh;
    if (!shape)
        return fail("corrective_apply: no shape key '" + name + "' on '" +
                    m.name + "'");
    const double value = num_of(op, "value", 1.0);
    shape->value = static_cast<float>(value);
    json data = {{"target", s.nodes[static_cast<size_t>(node_idx)].name},
                 {"shape_key", name},
                 {"value", value}};
    const std::string bone = str_of(op, "bone");
    if (!bone.empty()) {
        bool axis_ok = true;
        const int axis = axis_index(str_of(op, "axis", "y"), axis_ok);
        if (!axis_ok) return fail("corrective_apply: axis must be x, y or z");
        const int bi = s.find_node(bone);
        if (bi < 0 || s.nodes[static_cast<size_t>(bi)].type != NodeType::Bone)
            return fail("corrective_apply: no bone named '" + bone + "'");
        const double angle = num_of(op, "angle", 180.0);
        // Set (not add) the pose component so apply is idempotent.
        Vec3& rot = s.nodes[static_cast<size_t>(bi)].pose_rot;
        if (axis == 0) rot.x = static_cast<float>(angle);
        else if (axis == 1) rot.y = static_cast<float>(angle);
        else rot.z = static_cast<float>(angle);
        data["bone"] = bone;
        data["angle"] = angle;
    }
    const DeformMeasure d = measure(s, node_idx);
    data["volume_ratio"] = d.volume_ratio;
    data["volume_loss"] = 1.0 - d.volume_ratio;
    DeformResult r;
    r.data = data;
    r.message = "corrective '" + name + "' applied at value " +
                std::to_string(value) + ", volume ratio " +
                std::to_string(d.volume_ratio);
    return r;
}

DeformResult corrective_remove_op(Scene& s, const json& op) {
    std::string err;
    const int node_idx = resolve_mesh_node(s, op, err);
    if (node_idx < 0) return fail("corrective_remove: " + err);
    Mesh& m = mesh_of(s, node_idx);
    const std::string name = str_of(op, "name");
    if (name.empty()) return fail("corrective_remove: 'name' is required");
    const size_t before = m.shapes.size();
    m.shapes.erase(std::remove_if(m.shapes.begin(), m.shapes.end(),
                                  [&](const ShapeKey& sh) {
                                      return sh.name == name;
                                  }),
                   m.shapes.end());
    if (m.shapes.size() == before)
        return fail("corrective_remove: no shape key '" + name + "' on '" +
                    m.name + "'");
    DeformResult r;
    r.data = {{"target", s.nodes[static_cast<size_t>(node_idx)].name},
              {"removed", name},
              {"shape_keys_remaining", m.shapes.size()}};
    r.message = "corrective '" + name + "' removed";
    return r;
}

DeformResult pose_stress_repair_op(Scene& s, const json& op) {
    std::string err;
    const int node_idx = resolve_mesh_node(s, op, err);
    if (node_idx < 0) return fail("pose_stress_repair: " + err);
    Mesh& m = mesh_of(s, node_idx);
    if (m.skin.empty())
        return fail("pose_stress_repair: mesh '" + m.name + "' is not skinned");
    DeformResult stress_before = pose_stress_test_op(s, op);
    if (!stress_before.ok) return stress_before;
    const std::string worst =
        stress_before.data.value("worst_joint", std::string());
    const double loss_before =
        stress_before.data.value("worst_volume_loss", 0.0);
    // Repair: sharpen the worst joint's weight curve (narrower blend
    // zone collapses less under extreme rotation — smoothing would
    // widen the zone and lose more volume). Exponent searched against
    // the stress test itself.
    const double gradient_before = audit_weights(m).gradient_mean;
    const int worst_slot = joint_slot_of_bone(s, m, worst);
    double best_exponent = 1.0, best_loss = loss_before;
    if (worst_slot >= 0) {
        for (double exponent : {1.5, 2.0, 4.0, 100.0}) {
            Scene copy = s;
            sharpen_bone_weights(mesh_of(copy, node_idx), worst_slot,
                                 exponent);
            DeformResult trial = pose_stress_test_op(copy, op);
            const double loss =
                trial.data.value("worst_volume_loss", 1.0);
            if (loss < best_loss) {
                best_loss = loss;
                best_exponent = exponent;
            }
        }
        sharpen_bone_weights(m, worst_slot, best_exponent);
    }
    DeformResult smooth;
    smooth.data = {{"gradient_mean_before", gradient_before},
                   {"gradient_mean_after", audit_weights(m).gradient_mean}};
    DeformResult stress_after = pose_stress_test_op(s, op);
    DeformResult r;
    r.data = {{"target", s.nodes[static_cast<size_t>(node_idx)].name},
              {"worst_joint_before", worst},
              {"worst_volume_loss_before", loss_before},
              {"worst_joint_after",
               stress_after.data.value("worst_joint", std::string())},
              {"worst_volume_loss_after",
               stress_after.data.value("worst_volume_loss", 0.0)},
              {"weight_exponent", best_exponent},
              {"gradient_mean_before",
               smooth.data.value("gradient_mean_before", 0.0)},
              {"gradient_mean_after",
               smooth.data.value("gradient_mean_after", 0.0)}};
    r.message = "pose stress repair: worst volume loss " +
                std::to_string(loss_before) + " -> " +
                std::to_string(r.data["worst_volume_loss_after"].get<double>());
    return r;
}

DeformResult deform_repair_pass_op(Scene& s, const json& op) {
    std::string err;
    const int node_idx = resolve_mesh_node(s, op, err);
    if (node_idx < 0) return fail("deform_repair_pass: " + err);
    Mesh& m = mesh_of(s, node_idx);
    if (m.skin.empty())
        return fail("deform_repair_pass: mesh '" + m.name + "' is not skinned");
    DeformResult audit_before = deform_audit_op(s, op);
    json steps = json::array();
    DeformResult repair = skin_weight_repair_op(s, op);
    steps.push_back({{"step", "skin_weight_repair"},
                     {"repaired_verts",
                      repair.data.value("repaired_verts", 0)}});
    json smooth_op = op;
    smooth_op["iterations"] = int_of(op, "iterations", 3);
    smooth_op["strength"] = num_of(op, "strength", 0.5);
    DeformResult smooth = skin_weight_smooth_op(s, smooth_op);
    steps.push_back({{"step", "skin_weight_smooth"},
                     {"gradient_mean_before",
                      smooth.data.value("gradient_mean_before", 0.0)},
                     {"gradient_mean_after",
                      smooth.data.value("gradient_mean_after", 0.0)}});
    DeformResult prune = skin_weight_prune_op(s, op);
    steps.push_back({{"step", "skin_weight_prune"},
                     {"pruned_influences",
                      prune.data.value("pruned_influences", 0)}});
    // Corrective for the worst stress joint when a bone/angle is named
    // or the stress test finds a joint losing over 10% volume.
    DeformResult stress = pose_stress_test_op(s, op);
    const double worst_loss =
        stress.data.value("worst_volume_loss", 0.0);
    const std::string worst_joint =
        stress.data.value("worst_joint", std::string());
    if (worst_loss > 0.10 && !worst_joint.empty()) {
        // Find the worst case axis/angle for that joint from the report.
        std::string worst_case;
        for (const auto& j : stress.data["joints"])
            if (j.value("joint", std::string()) == worst_joint)
                worst_case = j.value("worst_case", std::string());
        std::string axis_name = "y";
        double angle = 180;
        if (!worst_case.empty()) {
            axis_name = worst_case.substr(0, 1);
            angle = std::stod(worst_case.substr(2));
        }
        json correct_op = op;
        correct_op["bone"] = worst_joint;
        correct_op["axis"] = axis_name;
        correct_op["angle"] = angle;
        DeformResult correct = deform_correct_op(s, correct_op);
        steps.push_back({{"step", "deform_correct"},
                         {"bone", worst_joint},
                         {"axis", axis_name},
                         {"angle", angle},
                         {"volume_loss_before",
                          correct.data.value("volume_loss_before", 0.0)},
                         {"volume_loss_after",
                          correct.data.value("volume_loss_after", 0.0)}});
        // Return to rest: corrective stored at value 0, pose removed,
        // so the audit compares rest states. corrective_apply
        // reactivates pose+shape together.
        const int wbi = s.find_node(worst_joint);
        if (wbi >= 0) {
            bool aok = true;
            const int ax = axis_index(axis_name, aok);
            add_axis_angle(s.nodes[static_cast<size_t>(wbi)].pose_rot,
                           ax, -angle);
        }
        for (ShapeKey& sh : m.shapes)
            if (sh.name == correct.data.value("shape_key", std::string()))
                sh.value = 0.0f;
    }
    DeformResult audit_after = deform_audit_op(s, op);
    DeformResult r;
    r.data = {{"target", s.nodes[static_cast<size_t>(node_idx)].name},
              {"steps", steps},
              {"score_before", audit_before.data.value("score", 0.0)},
              {"score_after", audit_after.data.value("score", 0.0)},
              {"worst_joint", worst_joint},
              {"worst_volume_loss", worst_loss}};
    r.message = "deform repair pass '" + m.name + "': score " +
                std::to_string(r.data["score_before"].get<double>()) +
                " -> " + std::to_string(r.data["score_after"].get<double>());
    return r;
}

}  // namespace kiln
