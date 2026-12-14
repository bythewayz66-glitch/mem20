#include "scene.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <sstream>
#include <tuple>

namespace kiln {
namespace {

int bone(Scene& s, const std::string& name, int parent, Vec3 local, Vec3 rest, float length) {
    Node n;
    n.type = NodeType::Bone;
    n.name = name;
    n.translation = local;
    n.rotation_deg = rest;
    n.parent = parent;
    n.bone_length = length;
    return s.add_node(std::move(n));
}

}  // namespace

int add_bone(Scene& s, const std::string& name, int parent, Vec3 local, Vec3 rest_rot, float length) {
    return bone(s, name, parent, local, rest_rot, length);
}

int rig_biped(Scene& s, bool apose) {
    float arm_z = apose ? 40.0f : 0.0f;
    int hips = bone(s, "Hips", -1, {0, 0.95f, 0}, {0, 0, 0}, 0.18f);
    int spine = bone(s, "Spine", hips, {0, 0.16f, 0}, {0, 0, 0}, 0.16f);
    int chest = bone(s, "Chest", spine, {0, 0.18f, 0}, {0, 0, 0}, 0.16f);
    int neck = bone(s, "Neck", chest, {0, 0.20f, 0}, {0, 0, 0}, 0.08f);
    bone(s, "Head", neck, {0, 0.12f, 0}, {0, 0, 0}, 0.14f);
    int sl = bone(s, "Shoulder.L", chest, {0.08f, 0.16f, 0}, {0, 0, 0}, 0.08f);
    int sr = bone(s, "Shoulder.R", chest, {-0.08f, 0.16f, 0}, {0, 0, 0}, 0.08f);
    int ual = bone(s, "UpperArm.L", sl, {0.12f, 0, 0}, {0, 0, arm_z}, 0.26f);
    int uar = bone(s, "UpperArm.R", sr, {-0.12f, 0, 0}, {0, 0, -arm_z}, 0.26f);
    int fal = bone(s, "Forearm.L", ual, {0.26f, 0, 0}, {0, 0, 0}, 0.24f);
    int far = bone(s, "Forearm.R", uar, {-0.26f, 0, 0}, {0, 0, 0}, 0.24f);
    bone(s, "Hand.L", fal, {0.24f, 0, 0}, {0, 0, 0}, 0.10f);
    bone(s, "Hand.R", far, {-0.24f, 0, 0}, {0, 0, 0}, 0.10f);
    int ull = bone(s, "UpperLeg.L", hips, {0.10f, -0.04f, 0}, {0, 0, 0}, 0.40f);
    int ulr = bone(s, "UpperLeg.R", hips, {-0.10f, -0.04f, 0}, {0, 0, 0}, 0.40f);
    int lll = bone(s, "LowerLeg.L", ull, {0, -0.40f, 0}, {0, 0, 0}, 0.38f);
    int llr = bone(s, "LowerLeg.R", ulr, {0, -0.40f, 0}, {0, 0, 0}, 0.38f);
    bone(s, "Foot.L", lll, {0, -0.38f, 0.06f}, {0, 0, 0}, 0.14f);
    bone(s, "Foot.R", llr, {0, -0.38f, 0.06f}, {0, 0, 0}, 0.14f);
    s.selection = hips;
    return hips;
}

int rig_quadruped(Scene& s) {
    int hips = bone(s, "Hips", -1, {0, 0.55f, -0.25f}, {0, 0, 0}, 0.16f);
    int chest = bone(s, "Chest", hips, {0, 0.08f, 0.40f}, {0, 0, 0}, 0.18f);
    int neck = bone(s, "Neck", chest, {0, 0.10f, 0.22f}, {0, 0, 0}, 0.16f);
    bone(s, "Head", neck, {0, 0.06f, 0.16f}, {0, 0, 0}, 0.14f);
    int tail0 = bone(s, "Tail", hips, {0, 0.04f, -0.16f}, {0, 0, 0}, 0.14f);
    bone(s, "TailTip", tail0, {0, -0.02f, -0.16f}, {0, 0, 0}, 0.12f);
    auto leg = [&](const char* side, int parent, Vec3 at) {
        std::string S = side;
        int u = bone(s, "UpperLeg." + S, parent, at, {0, 0, 0}, 0.22f);
        int l = bone(s, "LowerLeg." + S, u, {0, -0.22f, 0}, {0, 0, 0}, 0.20f);
        bone(s, "Foot." + S, l, {0, -0.20f, 0.04f}, {0, 0, 0}, 0.08f);
    };
    leg("FL", chest, {0.10f, -0.06f, 0.08f});
    leg("FR", chest, {-0.10f, -0.06f, 0.08f});
    leg("BL", hips, {0.10f, -0.04f, 0.02f});
    leg("BR", hips, {-0.10f, -0.04f, 0.02f});
    s.selection = hips;
    return hips;
}

int rig_avian(Scene& s) {
    // Bird: upright body, wings as arm chains, two digitigrade legs.
    int hips = bone(s, "Hips", -1, {0, 0.42f, 0}, {0, 0, 0}, 0.10f);
    int spine = bone(s, "Spine", hips, {0, 0.08f, 0}, {0, 0, 0}, 0.10f);
    int chest = bone(s, "Chest", spine, {0, 0.10f, 0.02f}, {0, 0, 0}, 0.10f);
    int neck = bone(s, "Neck", chest, {0, 0.12f, 0.04f}, {0, 0, 0}, 0.08f);
    bone(s, "Head", neck, {0, 0.10f, 0.02f}, {0, 0, 0}, 0.08f);
    bone(s, "Beak", s.find_node("Head"), {0, 0.02f, 0.08f}, {0, 0, 0}, 0.05f);
    int tail = bone(s, "Tail", hips, {0, 0.02f, -0.10f}, {0, 0, 0}, 0.10f);
    bone(s, "TailTip", tail, {0, 0, -0.12f}, {0, 0, 0}, 0.08f);
    auto wing = [&](const char* side, float sx) {
        std::string S = side;
        int sh = bone(s, "Shoulder." + S, chest, {0.06f * sx, 0.08f, 0}, {0, 0, 0}, 0.06f);
        int up = bone(s, "UpperWing." + S, sh, {0.10f * sx, 0, 0}, {0, 0, 0}, 0.18f);
        int fo = bone(s, "Forewing." + S, up, {0.18f * sx, 0, 0}, {0, 0, 0}, 0.16f);
        bone(s, "WingTip." + S, fo, {0.16f * sx, 0, 0}, {0, 0, 0}, 0.10f);
    };
    wing("L", 1.0f);
    wing("R", -1.0f);
    auto leg = [&](const char* side, float sx) {
        std::string S = side;
        int up = bone(s, "UpperLeg." + S, hips, {0.05f * sx, -0.02f, 0}, {0, 0, 0}, 0.16f);
        int lo = bone(s, "LowerLeg." + S, up, {0, -0.16f, 0}, {0, 0, 0}, 0.14f);
        int ft = bone(s, "Foot." + S, lo, {0, -0.14f, 0.03f}, {0, 0, 0}, 0.06f);
        bone(s, "Toe." + S, ft, {0, -0.01f, 0.06f}, {0, 0, 0}, 0.04f);
    };
    leg("L", 1.0f);
    leg("R", -1.0f);
    s.selection = hips;
    return hips;
}

int rig_insect(Scene& s) {
    // Insect: thorax root, head + abdomen, six three-segment legs, antennae.
    int thorax = bone(s, "Thorax", -1, {0, 0.25f, 0}, {0, 0, 0}, 0.12f);
    int head = bone(s, "Head", thorax, {0, 0.02f, 0.12f}, {0, 0, 0}, 0.06f);
    bone(s, "Antenna.L", head, {0.03f, 0.04f, 0.06f}, {0, 0, 0}, 0.05f);
    bone(s, "Antenna.R", head, {-0.03f, 0.04f, 0.06f}, {0, 0, 0}, 0.05f);
    int ab0 = bone(s, "Abdomen", thorax, {0, 0, -0.10f}, {0, 0, 0}, 0.08f);
    bone(s, "AbdomenTip", ab0, {0, 0, -0.10f}, {0, 0, 0}, 0.06f);
    // Six legs: front/mid/rear on each side, coxa -> femur -> tibia -> foot.
    const char* tags[6] = {"FL", "FR", "ML", "MR", "BL", "BR"};
    float sx[6] = {1, -1, 1, -1, 1, -1};
    float sz[6] = {0.08f, 0.08f, 0.0f, 0.0f, -0.08f, -0.08f};
    for (int i = 0; i < 6; ++i) {
        std::string S = tags[i];
        int co = bone(s, "Coxa." + S, thorax, {0.05f * sx[i], -0.01f, sz[i]}, {0, 0, 0}, 0.04f);
        int fe = bone(s, "Femur." + S, co, {0.06f * sx[i], 0, 0}, {0, 0, 0}, 0.08f);
        int ti = bone(s, "Tibia." + S, fe, {0.05f * sx[i], -0.06f, 0}, {0, 0, 0}, 0.08f);
        bone(s, "Foot." + S, ti, {0.02f * sx[i], -0.08f, 0}, {0, 0, 0}, 0.03f);
    }
    s.selection = thorax;
    return thorax;
}

int rig_serpent(Scene& s) {
    // Serpent: a single chain — head, eight vertebrae, tail tip — plus a
    // jaw. No limbs; locomotion is a travelling wave down the chain.
    int head = bone(s, "Head", -1, {0, 0.15f, 0.55f}, {0, 0, 0}, 0.10f);
    bone(s, "Jaw", head, {0, -0.03f, 0.06f}, {0, 0, 0}, 0.05f);
    int prev = head;
    for (int i = 1; i <= 8; ++i) {
        std::string name = "Spine" + std::to_string(i);
        prev = bone(s, name, prev, {0, 0, -0.13f}, {0, 0, 0}, 0.10f);
    }
    bone(s, "TailTip", prev, {0, 0, -0.12f}, {0, 0, 0}, 0.08f);
    s.selection = head;
    return head;
}

int rig_face(Scene& s) {
    int head = s.find_node("Head");
    Vec3 at = head >= 0 ? Vec3{0, 0.10f, 0.10f} : Vec3{0, 1.55f, 0.08f};
    int root = bone(s, "Face", head, at, {0, 0, 0}, 0.08f);
    bone(s, "Jaw", root, {0, -0.06f, 0.02f}, {0, 0, 0}, 0.06f);
    bone(s, "Eye.L", root, {0.035f, 0.03f, 0.06f}, {0, 0, 0}, 0.02f);
    bone(s, "Eye.R", root, {-0.035f, 0.03f, 0.06f}, {0, 0, 0}, 0.02f);
    bone(s, "Brow.L", root, {0.04f, 0.055f, 0.055f}, {0, 0, 0}, 0.02f);
    bone(s, "Brow.R", root, {-0.04f, 0.055f, 0.055f}, {0, 0, 0}, 0.02f);
    bone(s, "Mouth.L", root, {0.03f, -0.02f, 0.06f}, {0, 0, 0}, 0.02f);
    bone(s, "Mouth.R", root, {-0.03f, -0.02f, 0.06f}, {0, 0, 0}, 0.02f);
    bone(s, "Cheek.L", root, {0.05f, 0.0f, 0.04f}, {0, 0, 0}, 0.02f);
    bone(s, "Cheek.R", root, {-0.05f, 0.0f, 0.04f}, {0, 0, 0}, 0.02f);
    bone(s, "Nose", root, {0, 0.01f, 0.08f}, {0, 0, 0}, 0.03f);
    Mesh* mesh = s.selected_mesh();
    if (!mesh) {
        for (auto& n : s.nodes)
            if (n.type == NodeType::Mesh && n.mesh >= 0 && n.mesh < int(s.meshes.size())) {
                mesh = &s.meshes[n.mesh];
                break;
            }
    }
    if (mesh && !mesh->positions.empty()) {
        auto add_shape = [&](const std::string& name, auto fn) {
            ShapeKey sh;
            sh.name = name;
            sh.delta.resize(mesh->positions.size());
            Vec3 c = mesh_centroid(*mesh);
            for (size_t i = 0; i < mesh->positions.size(); ++i) sh.delta[i] = fn(mesh->positions[i], c);
            mesh->shapes.push_back(std::move(sh));
        };
        add_shape("smile", [](Vec3 p, Vec3 c) {
            float f = std::max(0.0f, p.z - c.z) * std::max(0.0f, 0.15f - std::abs(p.y - c.y));
            return Vec3{(p.x - c.x) * 0.4f, 0.35f, 0.1f} * f * 8;
        });
        add_shape("frown", [](Vec3 p, Vec3 c) {
            float f = std::max(0.0f, p.z - c.z) * std::max(0.0f, 0.15f - std::abs(p.y - c.y));
            return Vec3{0, -0.4f, 0} * f * 8;
        });
        add_shape("jaw_open", [](Vec3 p, Vec3 c) {
            float f = std::max(0.0f, c.y - p.y) * std::max(0.0f, p.z - c.z + 0.1f);
            return Vec3{0, -0.8f, 0.2f} * f * 4;
        });
        add_shape("blink.L", [](Vec3 p, Vec3 c) {
            float f = std::max(0.0f, p.x - c.x) * std::max(0.0f, p.y - c.y) * std::max(0.0f, p.z - c.z);
            return Vec3{0, -1.2f, 0} * f * 10;
        });
        add_shape("blink.R", [](Vec3 p, Vec3 c) {
            float f = std::max(0.0f, c.x - p.x) * std::max(0.0f, p.y - c.y) * std::max(0.0f, p.z - c.z);
            return Vec3{0, -1.2f, 0} * f * 10;
        });
        add_shape("brows_up", [](Vec3 p, Vec3 c) {
            float f = std::max(0.0f, p.y - c.y) * std::max(0.0f, p.z - c.z);
            return Vec3{0, 0.6f, 0} * f * 6;
        });
    }
    s.selection = root;
    return root;
}

bool bind_mesh(Scene& s, int mesh_node) {
    if (mesh_node < 0 || mesh_node >= int(s.nodes.size())) return false;
    Node& n = s.nodes[mesh_node];
    if (n.type != NodeType::Mesh || n.mesh < 0) return false;
    Mesh& mesh = s.meshes[n.mesh];
    mesh.joints.clear();
    for (int i = 0; i < int(s.nodes.size()); ++i)
        if (s.nodes[i].type == NodeType::Bone) mesh.joints.push_back(i);
    if (mesh.joints.empty()) return false;
    mesh.inv_bind.resize(mesh.joints.size());
    std::vector<Vec3> jpos(mesh.joints.size());
    for (size_t i = 0; i < mesh.joints.size(); ++i) {
        mesh.inv_bind[i] = invert_affine(s.rest_matrix(mesh.joints[i]));
        Mat4 W = s.rest_matrix(mesh.joints[i]);
        jpos[i] = transform_point(W, {0, 0, 0});
    }
    Mat4 MW = s.world_matrix(mesh_node);
    mesh.skin.assign(mesh.positions.size(), {});
    for (size_t vi = 0; vi < mesh.positions.size(); ++vi) {
        Vec3 p = transform_point(MW, mesh.positions[vi]);
        float d[4] = {1e9f, 1e9f, 1e9f, 1e9f};
        int id[4] = {0, 0, 0, 0};
        for (size_t j = 0; j < mesh.joints.size(); ++j) {
            float dist = length(p - jpos[j]);
            for (int k = 0; k < 4; ++k)
                if (dist < d[k]) {
                    for (int u = 3; u > k; --u) {
                        d[u] = d[u - 1];
                        id[u] = id[u - 1];
                    }
                    d[k] = dist;
                    id[k] = int(j);
                    break;
                }
        }
        float wsum = 0;
        SkinVert sv;
        for (int k = 0; k < 4; ++k) {
            sv.j[k] = uint16_t(id[k]);
            float w = 1.0f / std::max(1e-4f, d[k] * d[k]);
            sv.w[k] = w;
            wsum += w;
        }
        if (wsum > 0)
            for (int k = 0; k < 4; ++k) sv.w[k] /= wsum;
        mesh.skin[vi] = sv;
    }
    return true;
}

std::vector<SkinVert> expand_skin_to_render(const Mesh& m) {
    if (m.skin.empty() || m.skin.size() != m.positions.size() || m.joints.empty())
        return {};
    auto quant = [](float x) { return static_cast<int>(std::lround(x * 10000.0f)); };
    std::map<std::tuple<int, int, int>, size_t> by_pos;
    for (size_t i = 0; i < m.positions.size(); ++i) {
        const Vec3& p = m.positions[i];
        by_pos.emplace(std::make_tuple(quant(p.x), quant(p.y), quant(p.z)), i);
    }
    std::vector<SkinVert> out;
    out.reserve(m.vertices.size());
    for (const Vertex& v : m.vertices) {
        auto it = by_pos.find(std::make_tuple(quant(v.p.x), quant(v.p.y), quant(v.p.z)));
        if (it == by_pos.end()) return {};
        out.push_back(m.skin[it->second]);
    }
    return out;
}

void deform_positions(const Scene& s, int mesh_node, std::vector<Vec3>& out) {
    if (mesh_node < 0 || mesh_node >= int(s.nodes.size())) return;
    int mi = s.nodes[mesh_node].mesh;
    if (mi < 0 || mi >= int(s.meshes.size())) return;
    const Mesh& mesh = s.meshes[mi];
    const std::vector<Vec3>* src = &mesh.positions;
    std::vector<Vec3> lodpos;
    if (mesh.lod > 0 && mesh.lod <= int(mesh.lods.size())) {
        lodpos = mesh.lods[mesh.lod - 1].positions;
        src = &lodpos;
    }
    out = *src;
    for (const auto& sh : mesh.shapes) {
        if (std::abs(sh.value) < 1e-6f) continue;
        size_t n = std::min(out.size(), sh.delta.size());
        for (size_t i = 0; i < n; ++i) out[i] += sh.delta[i] * sh.value;
    }
    if (mesh.skin.size() != src->size() || mesh.joints.empty() || mesh.inv_bind.size() != mesh.joints.size())
        return;
    Mat4 MW = s.world_matrix(mesh_node);
    Mat4 invM = invert_affine(MW);
    std::vector<Mat4> pal(mesh.joints.size());
    for (size_t j = 0; j < mesh.joints.size(); ++j)
        pal[j] = mul(s.world_matrix(mesh.joints[j]), mesh.inv_bind[j]);
    for (size_t i = 0; i < out.size(); ++i) {
        Vec3 p = transform_point(MW, out[i]);
        const SkinVert& sv = mesh.skin[i];
        Vec3 acc{0, 0, 0};
        for (int k = 0; k < 4; ++k) {
            if (sv.w[k] < 1e-6f) continue;
            uint16_t ji = sv.j[k];
            if (ji >= pal.size()) continue;
            acc += transform_point(pal[ji], p) * sv.w[k];
        }
        out[i] = transform_point(invM, acc);
    }
}

namespace {

size_t lod_triangle_count(const Mesh& m) {
    size_t n = 0;
    for (const Face& f : m.faces)
        if (f.v.size() >= 3) n += f.v.size() - 2;
    return n;
}

}  // namespace

bool build_lods(Mesh& m, int levels, std::string& err) {
    mesh_ensure_faces(m);
    if (m.faces.empty()) {
        err = "lod: mesh '" + m.name + "' has no faces";
        return false;
    }
    if (levels < 1) levels = 1;
    if (levels > 3) levels = 3;
    // The ceiling is counted in triangles, not faces: a quad face is two
    // triangles, and the decimator works on triangles. Counting faces
    // would let a quad mesh ship a level at twice its ceiling.
    const size_t l0 = lod_triangle_count(m);
    if (l0 < 4) {
        err = "lod: mesh '" + m.name + "' has " + std::to_string(l0) +
              " triangles, fewer than 4 — nothing to reduce";
        return false;
    }
    // Fractions of the LOD0 triangle count, from budgets.py
    // (LOD_FRACTIONS). Each level is decimated from the original mesh,
    // not chained from the previous level, so every level independently
    // meets its own ceiling instead of compounding the previous level's
    // error.
    static const float kFrac[3] = {0.60f, 0.30f, 0.15f};
    std::vector<LodLevel> built;
    for (int i = 0; i < levels; ++i) {
        Mesh work = m;
        work.lods.clear();
        work.lod = 0;
        if (!decimate_qem(work, kFrac[i], 20000)) {
            err = "lod: LOD" + std::to_string(i + 1) + " of mesh '" + m.name +
                  "' could not be decimated (no valid collapse found); target "
                  "is " +
                  std::to_string(static_cast<size_t>(
                      std::floor(double(l0) * double(kFrac[i])))) +
                  " triangles (" + std::to_string(int(kFrac[i] * 100)) +
                  "% of LOD0's " + std::to_string(l0) +
                  ") — the mesh is too coarse to reduce further; add "
                  "geometry (subdivide) or request fewer LOD levels";
            return false;
        }
        const size_t tris = lod_triangle_count(work);
        const size_t ceiling = static_cast<size_t>(
            std::floor(double(l0) * double(kFrac[i])));
        if (tris > ceiling) {
            // Guidance, not just refusal (#584): the target count and
            // the decimation that reaches it.
            const double ratio =
                tris > 0 ? double(ceiling) / double(tris) : 0.0;
            err = "lod: LOD" + std::to_string(i + 1) + " of mesh '" + m.name +
                  "' reached " + std::to_string(tris) + " triangles, over the ceiling of " +
                  std::to_string(ceiling) + " (" +
                  std::to_string(int(kFrac[i] * 100)) + "% of LOD0's " +
                  std::to_string(l0) + "); target is " +
                  std::to_string(ceiling) + " triangles — decimate the mesh "
                  "to ratio " +
                  std::to_string(ratio) +
                  " of its current count first, or request fewer LOD levels";
            return false;
        }
        LodLevel lv;
        lv.positions = work.positions;
        lv.faces = work.faces;
        lv.corner_attr = work.corner_attr;
        lv.has_uv = work.has_uv;
        lv.skin = work.skin;
        lv.shapes = work.shapes;
        lv.smooth = work.smooth;
        built.push_back(std::move(lv));
    }
    m.lods = std::move(built);
    return true;
}

bool build_lods(Mesh& m, int levels) {
    std::string err;
    return build_lods(m, levels, err);
}

namespace {

float skin_sum(const SkinVert& sv) {
    float s = 0;
    for (int k = 0; k < 4; ++k) s += sv.w[k];
    return s;
}

bool skin_is_zero(const SkinVert& sv) {
    for (int k = 0; k < 4; ++k)
        if (sv.w[k] > 1e-6f) return false;
    return true;
}

/// Renormalise one vertex in place: drop zero slots, rescale to sum 1.
/// Returns false when the vertex has no weight at all.
bool renormalise_vert(SkinVert& sv) {
    float s = skin_sum(sv);
    if (s <= 1e-6f) return false;
    for (int k = 0; k < 4; ++k) sv.w[k] /= s;
    return true;
}

}  // namespace

bool weight_cleanup(const Mat4& mesh_world, Mesh& m, const std::string& mode,
                    float threshold, int iterations, WeightReport* report) {
    WeightReport r;
    if (m.skin.empty() || m.skin.size() != m.positions.size() || m.joints.empty())
        return false;
    r.verts = static_cast<int>(m.positions.size());
    auto measure = [&]() {
        r.zero_weight_before = 0;
        r.max_sum_dev_before = 0.0f;
        for (const SkinVert& sv : m.skin) {
            if (skin_is_zero(sv)) ++r.zero_weight_before;
            r.max_sum_dev_before =
                std::max(r.max_sum_dev_before, std::fabs(skin_sum(sv) - 1.0f));
        }
    };
    measure();
    const int zero_before = r.zero_weight_before;
    const float dev_before = r.max_sum_dev_before;

    const bool do_smooth = mode == "smooth" || mode == "all";
    const bool do_norm = mode == "normalise" || mode == "normalize" || mode == "all";
    const bool do_prune = mode == "prune" || mode == "all";
    if (!do_smooth && !do_norm && !do_prune) return false;
    if (iterations < 1) iterations = 1;
    if (iterations > 8) iterations = 8;

    // Bind every all-zero vertex fully to its nearest joint first: a vertex
    // with no weight exports as a zero-weighted vertex, and no amount of
    // smoothing or pruning can invent a binding for it. Joint positions
    // are the world-space bone positions the skin op recorded, so the
    // vertex is measured in world space through the mesh node's matrix;
    // when joint positions are absent, joint 0 is the only honest fallback.
    for (size_t i = 0; i < m.skin.size(); ++i) {
        if (!skin_is_zero(m.skin[i])) continue;
        size_t best = 0;
        if (m.joint_positions.size() == m.joints.size() && !m.joint_positions.empty()) {
            const Vec3 p = transform_point(mesh_world, m.positions[i]);
            float best_d = 1e30f;
            for (size_t b = 0; b < m.joint_positions.size(); ++b) {
                float d = length(p - m.joint_positions[b]);
                if (d < best_d) { best_d = d; best = b; }
            }
        }
        m.skin[i] = SkinVert{};
        m.skin[i].j[0] = static_cast<uint16_t>(best);
        m.skin[i].w[0] = 1.0f;
        ++r.changed;
    }

    if (do_smooth) {
        // Adjacency from faces: a vertex's neighbours are the vertices it
        // shares a face with. One smoothing pass replaces each vertex's
        // weights with the average of its own and its neighbours' weights,
        // per joint slot, then renormalises. Joints are matched by joint
        // index, not by slot position, so a neighbour bound to a different
        // joint still contributes to the right joint.
        std::vector<std::vector<uint32_t>> adj(m.positions.size());
        for (const Face& f : m.faces)
            for (size_t a = 0; a < f.v.size(); ++a)
                for (size_t b = 0; b < f.v.size(); ++b)
                    if (a != b && f.v[a] < adj.size() && f.v[b] < adj.size())
                        adj[f.v[a]].push_back(f.v[b]);
        for (int it = 0; it < iterations; ++it) {
            std::vector<SkinVert> next = m.skin;
            for (size_t i = 0; i < m.skin.size(); ++i) {
                std::map<uint16_t, float> acc;
                std::map<uint16_t, int> cnt;
                auto add = [&](const SkinVert& sv) {
                    for (int k = 0; k < 4; ++k) {
                        if (sv.w[k] <= 0.0f) continue;
                        acc[sv.j[k]] += sv.w[k];
                        cnt[sv.j[k]] += 1;
                    }
                };
                add(m.skin[i]);
                for (uint32_t nb : adj[i]) add(m.skin[nb]);
                std::vector<std::pair<uint16_t, float>> sorted(acc.begin(), acc.end());
                std::sort(sorted.begin(), sorted.end(),
                          [](const auto& a, const auto& b) { return a.second > b.second; });
                SkinVert sv;
                float s = 0;
                for (size_t k = 0; k < sorted.size() && k < 4; ++k) {
                    sv.j[k] = sorted[k].first;
                    sv.w[k] = sorted[k].second / std::max(1, cnt[sorted[k].first]);
                    s += sv.w[k];
                }
                if (s > 1e-6f) {
                    for (int k = 0; k < 4; ++k) sv.w[k] /= s;
                    if (sv.j[0] != m.skin[i].j[0] ||
                        std::fabs(sv.w[0] - m.skin[i].w[0]) > 1e-4f)
                        ++r.changed;
                    next[i] = sv;
                }
            }
            m.skin = std::move(next);
        }
    }

    if (do_prune) {
        for (SkinVert& sv : m.skin) {
            std::vector<std::pair<uint16_t, float>> kept;
            for (int k = 0; k < 4; ++k)
                if (sv.w[k] >= threshold) kept.push_back({sv.j[k], sv.w[k]});
            if (static_cast<int>(kept.size()) == 4) continue;
            int dropped = 0;
            for (int k = 0; k < 4; ++k)
                if (sv.w[k] > 0.0f && sv.w[k] < threshold) ++dropped;
            if (dropped == 0) continue;
            r.pruned += dropped;
            SkinVert nv;
            float s = 0;
            for (size_t k = 0; k < kept.size() && k < 4; ++k) {
                nv.j[k] = kept[k].first;
                nv.w[k] = kept[k].second;
                s += kept[k].second;
            }
            if (s > 1e-6f) {
                for (int k = 0; k < 4; ++k) nv.w[k] /= s;
                sv = nv;
                ++r.changed;
            }
        }
    }

    if (do_norm || do_prune || do_smooth) {
        for (SkinVert& sv : m.skin) {
            if (skin_is_zero(sv)) continue;
            SkinVert before = sv;
            if (!renormalise_vert(sv)) continue;
            bool moved = false;
            for (int k = 0; k < 4; ++k)
                if (std::fabs(sv.w[k] - before.w[k]) > 1e-4f) moved = true;
            if (moved) ++r.changed;
        }
    }

    r.zero_weight_after = 0;
    r.max_sum_dev_after = 0.0f;
    for (const SkinVert& sv : m.skin) {
        if (skin_is_zero(sv)) ++r.zero_weight_after;
        r.max_sum_dev_after =
            std::max(r.max_sum_dev_after, std::fabs(skin_sum(sv) - 1.0f));
    }
    r.zero_weight_before = zero_before;
    r.max_sum_dev_before = dev_before;
    if (report) *report = r;
    return r.zero_weight_after == 0 && r.max_sum_dev_after <= 1e-3f;
}

bool rig_check(const Scene& s, RigCheck* report) {
    RigCheck r;
    std::set<int> bound_bones;
    for (const Mesh& m : s.meshes) {
        if (m.skin.empty() || m.joints.empty()) continue;
        ++r.meshes;
        r.verts += static_cast<int>(m.positions.size());
        for (size_t i = 0; i < m.skin.size() && i < m.positions.size(); ++i) {
            const SkinVert& sv = m.skin[i];
            if (skin_is_zero(sv)) ++r.zero_weight;
            if (std::fabs(skin_sum(sv) - 1.0f) > 1e-3f) ++r.bad_sum;
            for (int k = 0; k < 4; ++k) {
                if (sv.w[k] <= 1e-6f) continue;
                if (sv.j[k] >= m.joints.size()) ++r.bad_joint;
            }
        }
        for (int j : m.joints) {
            if (j >= 0 && j < static_cast<int>(s.nodes.size()) &&
                s.nodes[static_cast<size_t>(j)].type == NodeType::Bone)
                bound_bones.insert(j);
        }
    }
    int total_bones = 0;
    for (const Node& n : s.nodes)
        if (n.type == NodeType::Bone) ++total_bones;
    r.unbound_bones = total_bones - static_cast<int>(bound_bones.size());
    if (report) *report = r;
    return r.bad_sum == 0 && r.zero_weight == 0 && r.bad_joint == 0 && r.unbound_bones == 0;
}

nlohmann::json describe_scene(const Scene& s) {
    nlohmann::json j = nlohmann::json::object();
    j["selection"] = s.selection >= 0 && s.selection < int(s.nodes.size()) ? s.nodes[s.selection].name : "";
    j["edit_mode"] = edit_mode_name(s.edit_mode);
    j["nodes"] = nlohmann::json::array();
    int bones = 0;
    for (int i = 0; i < int(s.nodes.size()); ++i) {
        const Node& n = s.nodes[i];
        if (n.type == NodeType::Bone) ++bones;
        nlohmann::json jn = nlohmann::json::object();
        jn["name"] = n.name;
        jn["type"] = node_type_name(n.type);
        jn["t"] = nlohmann::json::array({n.translation.x, n.translation.y, n.translation.z});
        if (n.type == NodeType::Bone) {
            jn["pose"] = nlohmann::json::array({n.pose_rot.x, n.pose_rot.y, n.pose_rot.z});
            jn["pose_loc"] = nlohmann::json::array({n.pose_loc.x, n.pose_loc.y, n.pose_loc.z});
            jn["parent"] = n.parent >= 0 && n.parent < int(s.nodes.size()) ? s.nodes[n.parent].name : "";
        }
        // Parentage for every node, not just bones: a text-only agent needs to
        // trace a part back to whatever it belongs to.
        if (n.type != NodeType::Bone) {
            jn["parent"] = n.parent >= 0 && n.parent < int(s.nodes.size()) ? s.nodes[n.parent].name : "";
        }
        jn["scale"] = nlohmann::json::array({n.scale.x, n.scale.y, n.scale.z});
        if (n.type == NodeType::Light) {
            jn["light"] = n.light == LightType::Point   ? "point"
                          : n.light == LightType::Spot ? "spot"
                                                       : "sun";
            jn["light_color"] =
                nlohmann::json::array({n.light_color.x, n.light_color.y, n.light_color.z});
            jn["light_color_space"] = "srgb";
            jn["light_intensity"] = n.light_intensity;
            jn["light_range"] = n.light_range;
            jn["light_angle_deg"] = n.light_angle_deg;
            jn["baked"] = false;
        }
        if (n.type == NodeType::Mesh && n.mesh >= 0 && n.mesh < int(s.meshes.size())) {
            const Mesh& m = s.meshes[n.mesh];
            jn["faces"] = int(m.faces.size());
            jn["verts"] = int(m.positions.size());
            jn["skinned"] = !m.skin.empty();
            jn["lod"] = m.lod;
            jn["lods"] = int(m.lods.size());
            // Per-level triangle counts, so an agent can check the
            // ceilings without exporting. Level 0 is the mesh itself;
            // each reduced level reports whether its UVs and skin
            // survived the decimation.
            {
                nlohmann::json levels = nlohmann::json::array();
                levels.push_back({{"level", 0},
                                  {"triangles", lod_triangle_count(m)},
                                  {"has_uv", m.has_uv},
                                  {"skinned", !m.skin.empty()}});
                for (size_t li = 0; li < m.lods.size(); ++li) {
                    const LodLevel& lv = m.lods[li];
                    size_t tris = 0;
                    for (const Face& f : lv.faces)
                        if (f.v.size() >= 3) tris += f.v.size() - 2;
                    levels.push_back({{"level", int(li) + 1},
                                      {"triangles", tris},
                                      {"has_uv", lv.has_uv},
                                      {"skinned", !lv.skin.empty()}});
                }
                jn["lod_levels"] = std::move(levels);
            }
            // Modifier stack (v2.0 P9 slice 1), so a text-only agent can
            // see the recipe, not just the base geometry. The evaluated
            // result is what `modifier_eval` reports; describe shows the
            // stack itself.
            if (!m.modifiers.empty()) jn["modifiers"] = modifiers_to_json(m.modifiers);
            // Measured bounds, so a caller can answer "how big is this part"
            // without re-deriving them from the transform chain.
            bool have = false;
            float lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};
            for (const Vec3& p : m.positions) {
                const float c[3] = {p.x, p.y, p.z};
                if (!have) {
                    for (int k = 0; k < 3; ++k) lo[k] = hi[k] = c[k];
                    have = true;
                } else {
                    for (int k = 0; k < 3; ++k) {
                        if (c[k] < lo[k]) lo[k] = c[k];
                        if (c[k] > hi[k]) hi[k] = c[k];
                    }
                }
            }
            jn["bounds_measured"] = have;
            if (have) {
                jn["local_min"] = nlohmann::json::array({lo[0], lo[1], lo[2]});
                jn["local_max"] = nlohmann::json::array({hi[0], hi[1], hi[2]});
            }
            // Material, so colour and finish are available to a caller that
            // cannot see them.
            if (n.material >= 0 && n.material < int(s.materials.size())) {
                const Material& mat = s.materials[n.material];
                jn["material"] = mat.name;
                jn["albedo"] = nlohmann::json::array({mat.albedo.x, mat.albedo.y, mat.albedo.z});
                jn["albedo_space"] = mat.albedo_space == ColorSpace::Linear ? "linear" : "srgb";
                jn["roughness"] = mat.roughness;
                jn["metallic"] = mat.metallic;
                jn["emission"] = mat.emission;
                jn["sss"] = mat.sss;
                jn["sss_scale"] = mat.sss_scale;
                // glTF 2.0 core PBR fields (v4.0 P5), so an agent can see
                // the full material it is about to export.
                jn["opacity"] = mat.opacity;
                jn["alpha_mode"] = mat.alpha_mode == Material::AlphaMode::Mask
                                       ? "mask"
                                       : (mat.alpha_mode == Material::AlphaMode::Blend
                                              ? "blend"
                                              : "opaque");
                jn["alpha_cutoff"] = mat.alpha_cutoff;
                jn["double_sided"] = mat.double_sided;
                jn["normal_scale"] = mat.normal_scale;
                jn["occlusion_strength"] = mat.occlusion_strength;
                // Transmission (v5 slice 6), same reason.
                jn["transmission"] = mat.transmission;
                jn["thickness"] = mat.thickness;
                jn["attenuation_color"] = nlohmann::json::array(
                    {mat.attenuation_color.x, mat.attenuation_color.y,
                     mat.attenuation_color.z});
                jn["attenuation_distance"] = mat.attenuation_distance;
                jn["ior"] = mat.ior;
                jn["specular_factor"] = mat.specular_factor;
                jn["specular_color"] = nlohmann::json::array(
                    {mat.specular_color.x, mat.specular_color.y,
                     mat.specular_color.z});
                auto tex_name = [&](int ti) {
                    return ti >= 0 && ti < int(s.textures.size())
                               ? s.textures[static_cast<size_t>(ti)].name
                               : std::string();
                };
                nlohmann::json jt = nlohmann::json::object();
                if (!tex_name(mat.tex_base_color).empty())
                    jt["base_color"] = tex_name(mat.tex_base_color);
                if (!tex_name(mat.tex_metallic_roughness).empty())
                    jt["metallic_roughness"] = tex_name(mat.tex_metallic_roughness);
                if (!tex_name(mat.tex_normal).empty()) jt["normal"] = tex_name(mat.tex_normal);
                if (!tex_name(mat.tex_occlusion).empty())
                    jt["occlusion"] = tex_name(mat.tex_occlusion);
                if (!tex_name(mat.tex_emissive).empty())
                    jt["emissive"] = tex_name(mat.tex_emissive);
                if (!jt.empty()) jn["textures"] = std::move(jt);
            }
            jn["shapes"] = nlohmann::json::array();
            for (const auto& sh : m.shapes) {
                nlohmann::json js = nlohmann::json::object();
                js["name"] = sh.name;
                js["value"] = sh.value;
                jn["shapes"].push_back(std::move(js));
            }
        }
        j["nodes"].push_back(std::move(jn));
    }
    j["bone_count"] = bones;
    j["constraints"] = nlohmann::json::array();
    for (const Constraint& c : s.constraints) {
        const char* t = c.type == ConstraintType::Parent  ? "parent"
                        : c.type == ConstraintType::Point ? "point"
                        : c.type == ConstraintType::Orient ? "orient"
                                                           : "aim";
        j["constraints"].push_back({{"name", c.name},
                                    {"type", t},
                                    {"target", c.target},
                                    {"source", c.source},
                                    {"weight", c.weight}});
    }
    j["texture_count"] = static_cast<int>(s.textures.size());
    j["textures"] = nlohmann::json::array();
    for (const auto& t : s.textures) {
        j["textures"].push_back({{"name", t.name},
                                 {"mime", t.mime_type},
                                 {"width", t.width},
                                 {"height", t.height}});
    }
    // Render environment (v2.0 P11 slice 2): IBL and fog, so an agent
    // can see what lights the scene besides the punctual lights.
    j["environment"] = {
        {"enabled", s.env.enabled},
        {"mode", s.env.mode},
        {"zenith", nlohmann::json::array({s.env.zenith.x, s.env.zenith.y, s.env.zenith.z})},
        {"horizon", nlohmann::json::array({s.env.horizon.x, s.env.horizon.y, s.env.horizon.z})},
        {"ground", nlohmann::json::array({s.env.ground.x, s.env.ground.y, s.env.ground.z})},
        {"intensity", s.env.intensity},
        {"color_space", "srgb"},
        {"texture", s.env.tex >= 0 && s.env.tex < static_cast<int>(s.textures.size())
                        ? s.textures[static_cast<size_t>(s.env.tex)].name
                        : ""},
    };
    j["fog"] = {
        {"enabled", s.fog.enabled},
        {"density", s.fog.density},
        {"albedo", nlohmann::json::array({s.fog.albedo.x, s.fog.albedo.y, s.fog.albedo.z})},
        {"albedo_space", "srgb"},
        {"g", s.fog.g},
    };
    // B-Rep solids (v2.0 P7 slice 1): name, topology and measured
    // volume, so an agent can check a boolean result without
    // re-deriving it from an export.
    j["solids"] = nlohmann::json::array();
    for (const auto& solid : s.solids) {
        const SolidStats st = solid_stats(solid);
        j["solids"].push_back({{"name", solid.name},
                              {"faces", st.faces},
                              {"verts", st.verts},
                              {"edges", st.edges},
                              {"volume", st.volume},
                              {"surface_area", st.surface_area},
                              {"watertight", st.watertight},
                              {"boundary_edges", st.boundary_edges},
                              {"nonmanifold_edges", st.nonmanifold_edges},
                              {"degenerate_faces", st.degenerate_faces}});
    }
    // NURBS curves and surfaces (v2.0 P7 slice 2): the same
    // name-and-shape summary, so an agent can see what the kernel
    // holds without re-deriving it from an export.
    j["curves"] = nlohmann::json::array();
    for (const auto& c : s.curves) {
        j["curves"].push_back({{"name", c.name},
                              {"degree", c.degree},
                              {"points", static_cast<int>(c.points.size())},
                              {"closed", c.closed},
                              {"u_min", nurbs_curve_u_min(c)},
                              {"u_max", nurbs_curve_u_max(c)}});
    }
    j["surfaces"] = nlohmann::json::array();
    for (const auto& surf : s.surfaces) {
        j["surfaces"].push_back({{"name", surf.name},
                                {"degree_u", surf.degree_u},
                                {"degree_v", surf.degree_v},
                                {"rows", static_cast<int>(surf.points.size())},
                                {"cols", static_cast<int>(surf.points[0].size())},
                                {"u_min", nurbs_surface_u_min(surf)},
                                {"u_max", nurbs_surface_u_max(surf)},
                                {"v_min", nurbs_surface_v_min(surf)},
                                {"v_max", nurbs_surface_v_max(surf)}});
    }
    // 2D sketches (v2.0 P7 slice 4): name, geometry and constraint
    // counts, and the last solve's status, so an agent can see
    // whether a sketch is solved, free, or conflicting without
    // re-running the solver.
    j["sketches"] = nlohmann::json::array();
    for (const auto& sk : s.sketches) {
        j["sketches"].push_back({{"name", sk.name},
                                {"geoms", static_cast<int>(sk.geoms.size())},
                                {"constraints", static_cast<int>(sk.constraints.size())},
                                {"status", sk.status},
                                {"max_residual", sk.max_residual},
                                {"dof", sk.dof},
                                {"free_vars", sk.free_vars},
                                {"worst_constraint", sk.worst_constraint}});
    }
    // Metaball sets and cloud volumes (v4.0 P8): name and shape
    // summary, so an agent can see the implicit surfaces and
    // render volumes the kernel holds.
    j["metaballs"] = nlohmann::json::array();
    for (const auto& set : s.metaballs) {
        j["metaballs"].push_back(
            {{"name", set.name},
             {"threshold", set.threshold},
             {"balls", static_cast<int>(set.balls.size())}});
    }
    j["clouds"] = nlohmann::json::array();
    for (const auto& c : s.clouds) {
        j["clouds"].push_back(
            {{"name", c.name},
             {"center", nlohmann::json::array({c.center.x, c.center.y, c.center.z})},
             {"size", nlohmann::json::array({c.size.x, c.size.y, c.size.z})},
             {"density", c.density},
             {"noise", c.noise},
             {"coverage", c.coverage}});
    }
    // Intent compilation (v3.0 P13 slice 1): brief, clause count, plan
    // steps, suite checks, style lock — empty object when nothing is
    // stored, so old scenes describe exactly as before.
    j["intent"] = intent_describe_state(s.intent);
    return j;
}

}  // namespace kiln
