// FBX import, via assimp.
//
// assimp is a real, widely used reader for FBX and a dozen other formats. FBX
// is a proprietary binary format with a long history of revision; hand-rolling a
// parser for it would be the wrong trade, so this wraps the standard library
// and keeps kiln's own mesh model intact.
//
// The scene graph, hierarchy, transforms, materials and per-vertex attributes
// all come across. Geometry is stored in kiln's indexed form (positions +
// faces) so that editing ops work on it, and the per-corner attributes are
// carried in the corner table so normals and UVs survive a round trip instead of
// being dropped or faked.

#include "assimp_io.hpp"

#include <assimp/Importer.hpp>
#include <assimp/postprocess.h>
#include <assimp/scene.h>
#include <assimp/material.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <sstream>
#include <utility>
#include <vector>

namespace kiln {

namespace {

std::string lower_ascii(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

/// Metres per file unit for an FBX file (v4.5). FBX declares its
/// unit in GlobalSettings UnitScaleFactor: 1 unit = that many
/// centimetres, so metres-per-unit = UnitScaleFactor / 100.
/// Blender's default export declares 1.0 and writes centimetre
/// transforms (a cube at (1,2,3) m arrives at [100,300,-200] with
/// scale [100,100,100] and +-1 geometry); kiln's exporters declare
/// 100.0 and write metres, so kiln files convert by exactly 1 and
/// round-trip unchanged. A missing declaration takes the FBX
/// default of 1.0 (centimetres). Non-FBX formats assimp reads
/// through this path declare no FBX unit and are not converted.
double fbx_metres_per_unit(const aiScene* ai, const std::string& path,
                           double& unit_scale_factor) {
    unit_scale_factor = -1.0;
    const std::size_t dot = path.rfind('.');
    if (dot == std::string::npos) return 1.0;
    if (lower_ascii(path.substr(dot)) != ".fbx") return 1.0;
    double usf = 1.0;
    if (ai && ai->mMetaData) {
        double d = 0.0;
        float f = 0.0f;
        if (ai->mMetaData->Get("UnitScaleFactor", d) && d > 0.0 &&
            std::isfinite(d))
            usf = d;
        else if (ai->mMetaData->Get("UnitScaleFactor", f) && f > 0.0f &&
                 std::isfinite(f))
            usf = static_cast<double>(f);
    }
    unit_scale_factor = usf;
    return usf / 100.0;
}

Vec3 to_vec3(const aiVector3D& v) { return Vec3{v.x, v.y, v.z}; }
Vec3 to_vec3(const aiColor3D& c) { return Vec3{c.r, c.g, c.b}; }
Vec2 to_vec2(const aiVector3D& v) { return Vec2{v.x, v.y}; }

/// Quaternion to ZYX Euler degrees, done here rather than taken from assimp.
///
/// assimp 6.0.5 exposes no Euler accessor on aiQuaternion, and its conventions
/// for `Decompose` are not documented in the header, so the conversion is done
/// explicitly. Two representations of rotation in one struct is how they drift,
/// so the result lands in kiln's existing Euler field and nothing else.
Vec3 quat_to_euler_deg(aiQuaternion q) {
    float x = q.x, y = q.y, z = q.z, w = q.w;
    float sinr = 2.0f * (w * x + y * z);
    float cosr = 1.0f - 2.0f * (x * x + y * y);
    float roll = std::atan2(sinr, cosr);

    float sinp = 2.0f * (w * y - z * x);
    float pitch;
    if (std::fabs(sinp) >= 1.0f) {
        pitch = std::copysign(1.5707963f, sinp);  // gimbal lock
    } else {
        pitch = std::asin(sinp);
    }

    float siny = 2.0f * (w * z + x * y);
    float cosy = 1.0f - 2.0f * (y * y + z * z);
    float yaw = std::atan2(siny, cosy);

    const float kRad2Deg = 57.29577951308232f;
    return Vec3{roll * kRad2Deg, pitch * kRad2Deg, yaw * kRad2Deg};
}

/// assimp 4x4 (row-major, rows a/b/c/d) into kiln's Mat4 (column-major
/// storage, at(r, c) = m[c * 4 + r]). Used for bone offset matrices, which
/// are full matrices, not TRS.
Mat4 to_mat4(const aiMatrix4x4& a) {
    const float rows[4][4] = {{a.a1, a.a2, a.a3, a.a4},
                              {a.b1, a.b2, a.b3, a.b4},
                              {a.c1, a.c2, a.c3, a.c4},
                              {a.d1, a.d2, a.d3, a.d4}};
    Mat4 m = Mat4::identity();
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) m.at(r, c) = rows[r][c];
    return m;
}

/// Decompose an assimp 4x4 into kiln's TRS node fields.
///
/// assimp's Decompose signature is (scaling, rotation, position) — in
/// that order. This call used to pass (position, rotation, scaling),
/// which silently swapped the two vectors: every imported node read
/// its scale as its translation ([1, 1, 1] for an unscaled kiln cube,
/// [100, 100, 100] for a Blender cube whose FBX scale is centimetres)
/// and its translation as its scale. Measured Dec 11, 2026 on a
/// nested scene: Child at translation [0.25, -0.5, 0.75] with scale
/// [2, 1, 0.5] came back with the two fields exchanged exactly.
void split_matrix(const aiMatrix4x4& m, Node& n, double k) {
    aiVector3D t(0, 0, 0), sc(1, 1, 1);
    aiQuaternion q(1, 0, 0, 0);
    m.Decompose(sc, q, t);
    n.translation = Vec3{t.x, t.y, t.z} * static_cast<float>(k);
    n.scale = Vec3{sc.x, sc.y, sc.z};
    n.rotation_deg = quat_to_euler_deg(q);
}

int add_material(Scene& s, const aiMaterial* mat, FbxImportStats& stats) {
    if (!mat) return -1;
    aiString name;
    mat->Get(AI_MATKEY_NAME, name);
    Material m;
    if (name.length > 0) m.name = name.C_Str();
    aiColor4D c;
    if (mat->Get(AI_MATKEY_COLOR_DIFFUSE, c) == AI_SUCCESS) {
        m.albedo = Vec3{static_cast<float>(c.r), static_cast<float>(c.g),
                        static_cast<float>(c.b)};
        // FBX stores material colours linear (Blender and the FBX SDK
        // both write them that way), and assimp returns them as stored,
        // so the numbers are recorded as linear: re-exporting them must
        // not convert them a second time.
        m.albedo_space = ColorSpace::Linear;
    }
    float f = 0.45f;
    // assimp's FBX importer already derives roughness from the Phong
    // exponent as 1 - sqrt(shininess / 100); take its value when it has
    // one. The old code divided a raw 0..100 exponent by 1024 and read a
    // roughness of 0.35 back as 0.96 — measured on kiln's own FBX output.
    if (mat->Get(AI_MATKEY_ROUGHNESS_FACTOR, f) == AI_SUCCESS) {
        m.roughness = std::min(1.0f, std::max(0.0f, f));
    } else if (mat->Get(AI_MATKEY_SHININESS, f) == AI_SUCCESS) {
        // Inverse of the export mapping shininess = 100 * (1 - roughness)^2.
        float sN = std::min(1.0f, std::max(0.0f, f / 100.0f));
        m.roughness = 1.0f - std::sqrt(sN);
    }
    f = 0.0f;
    if (mat->Get(AI_MATKEY_METALLIC_FACTOR, f) == AI_SUCCESS) m.metallic = f;
    f = 0.0f;
    if (mat->Get(AI_MATKEY_COLOR_EMISSIVE, c) == AI_SUCCESS) {
        float e = (static_cast<float>(c.r) + static_cast<float>(c.g) +
                   static_cast<float>(c.b)) /
                  3.0f;
        m.emission = e;
    }
    s.materials.push_back(m);
    ++stats.materials;
    return static_cast<int>(s.materials.size()) - 1;
}

/// A mesh that still needs its skin applied once the bone nodes exist.
/// `vert_to_pos` maps each assimp vertex index to the welded position it
/// became, or UINT32_MAX when the vertex is used by no face; bone weights
/// are per assimp vertex, skin is per position.
struct SkinSource {
    int mesh_slot = -1;
    const aiMesh* am = nullptr;
    std::vector<uint32_t> vert_to_pos;
};

/// Build one mesh from an assimp mesh, welding corners on (pos, normal, uv).
int add_mesh(Scene& s, const aiMesh* am, FbxImportStats& stats,
             std::vector<uint32_t>* vert_to_pos, double k) {
    if (!am || am->mNumVertices == 0 || am->mNumFaces == 0) return -1;
    Mesh mesh;
    mesh.name = am->mName.length > 0 ? am->mName.C_Str() : "mesh";
    mesh.smooth = am->HasNormals();

    const bool has_normals = am->HasNormals();
    const bool has_uvs = am->HasTextureCoords(0);
    if (!has_normals) stats.dropped_attributes.push_back("normals (absent in source)");
    if (!has_uvs) stats.dropped_attributes.push_back("uv0 (absent in source)");

    std::map<std::tuple<int, int, int, int, int>, uint32_t> weld;
    // Attributes kept per welded position, so the corner table can be filled in
    // once the faces are known.
    std::vector<Vec3> pos_normal;
    std::vector<Vec2> pos_uv;
    std::vector<char> pos_has_uv;
    auto quant = [](float x) { return static_cast<int>(std::lround(x * 10000.0f)); };
    auto add_corner = [&](unsigned vi) -> uint32_t {
        const aiVector3D& p = am->mVertices[vi];
        Vec3 nrm{0, 1, 0};
        if (has_normals) nrm = to_vec3(am->mNormals[vi]);
        Vec2 uv{0, 0};
        if (has_uvs) uv = to_vec2(am->mTextureCoords[0][vi]);
        auto key = std::make_tuple(quant(p.x), quant(p.y), quant(p.z),
                                   quant(nrm.x), quant(nrm.y) ^ quant(nrm.z));
        auto it = weld.find(key);
        if (it != weld.end()) return it->second;
        uint32_t id = static_cast<uint32_t>(mesh.positions.size());
        const Vec3 pos = Vec3{p.x, p.y, p.z} * static_cast<float>(k);
        mesh.positions.push_back(pos);
        mesh.vertices.push_back(Vertex{pos, nrm, uv});
        pos_normal.push_back(nrm);
        pos_uv.push_back(uv);
        pos_has_uv.push_back(has_uvs ? 1 : 0);
        weld[key] = id;
        return id;
    };

    if (vert_to_pos) vert_to_pos->assign(am->mNumVertices, UINT32_MAX);
    // Corner attributes are appended in lockstep with the faces, because
    // mesh_sync_render reads three entries per face. Without them the render
    // rebuild discards the UVs assimp just gave us.
    for (unsigned fi = 0; fi < am->mNumFaces; ++fi) {
        const aiFace& f = am->mFaces[fi];
        Face face;
        std::vector<CornerAttr> corners;
        for (unsigned k = 0; k < f.mNumIndices; ++k) {
            if (f.mIndices[k] >= am->mNumVertices) continue;
            const uint32_t id = add_corner(f.mIndices[k]);
            if (vert_to_pos) (*vert_to_pos)[f.mIndices[k]] = id;
            face.v.push_back(id);
            CornerAttr ca;
            if (id < pos_normal.size()) {
                ca.n = pos_normal[id];
                ca.uv = pos_uv[id];
                ca.has_uv = id < pos_has_uv.size() && pos_has_uv[id] != 0;
                if (ca.has_uv) mesh.has_uv = true;
            }
            corners.push_back(ca);
        }
        if (face.v.size() >= 3) {
            mesh.faces.push_back(std::move(face));
            for (const CornerAttr& ca : corners) mesh.corner_attr.push_back(ca);
            ++stats.faces;
        }
    }
    if (mesh.faces.empty()) return -1;
    mesh.vertices.shrink_to_fit();
    stats.vertices += static_cast<int>(mesh.positions.size());
    s.meshes.push_back(std::move(mesh));
    ++stats.meshes;
    return static_cast<int>(s.meshes.size()) - 1;
}

int import_node(Scene& s, const aiScene* sc, const aiNode* an, FbxImportStats& stats,
                int parent, const std::set<std::string>& bone_names,
                std::vector<SkinSource>* skin_sources, double k);

int import_children(Scene& s, const aiScene* sc, const aiNode* an, FbxImportStats& stats,
                    int parent, const std::set<std::string>& bone_names,
                    std::vector<SkinSource>* skin_sources, double k) {
    for (unsigned i = 0; i < an->mNumChildren; ++i) {
        import_node(s, sc, an->mChildren[i], stats, parent, bone_names, skin_sources, k);
    }
    return parent;
}

int import_node(Scene& s, const aiScene* sc, const aiNode* an, FbxImportStats& stats,
                int parent, const std::set<std::string>& bone_names,
                std::vector<SkinSource>* skin_sources, double k) {
    if (!an) return -1;
    int self = parent;
    if (an->mNumMeshes > 0) {
        // The aiNode becomes a group empty carrying its transform, and
        // the mesh nodes under it stay identity: the transform must be
        // applied exactly once. This used to create the group only at
        // the root and stamp the same transform on the mesh node too,
        // so a translated root mesh landed at twice its translation
        // in world space, while a nested mesh node's children were
        // parented to its grandparent and lost its transform entirely
        // (measured Dec 11, 2026: Solo at [3, 1, -2] imported as a
        // group and a mesh both at [3, 1, -2]; GrandCube in a
        // three-deep hierarchy came back parented to the top group).
        Node group;
        group.type = NodeType::Empty;
        group.name = an->mName.length > 0 ? an->mName.C_Str() : "group";
        split_matrix(an->mTransformation, group, k);
        group.parent = parent;
        self = s.add_node(group);
        ++stats.nodes;
        for (unsigned i = 0; i < an->mNumMeshes; ++i) {
            const unsigned mi_index = an->mMeshes[i];
            if (mi_index >= sc->mNumMeshes) continue;
            const aiMesh* am = sc->mMeshes[mi_index];
            // mMaterialIndex indexes the scene's material array; guard it
            // rather than trusting an out-of-range value from the file.
            int mat = -1;
            if (am->mMaterialIndex < sc->mNumMaterials) {
                mat = add_material(s, sc->mMaterials[am->mMaterialIndex], stats);
            }
            std::vector<uint32_t> vert_to_pos;
            int mi = add_mesh(s, am, stats, &vert_to_pos, k);
            if (mi < 0) continue;
            if (skin_sources) {
                SkinSource src;
                src.mesh_slot = mi;
                src.am = am;
                src.vert_to_pos = std::move(vert_to_pos);
                skin_sources->push_back(std::move(src));
            }
            Node n;
            n.type = NodeType::Mesh;
            n.name = am->mName.length > 0 ? am->mName.C_Str() : "mesh";
            // Identity local transform: the group above carries the
            // aiNode's transform (see the group comment).
            n.mesh = mi;
            n.material = mat;
            n.parent = self;
            s.add_node(n);
            ++stats.nodes;
        }
    } else {
        // assimp keeps cameras and lights in their own arrays and references
        // them from a node by name, so there is no node type to switch on.
        const std::string name = an->mName.C_Str();
        bool done = false;
        // A node named by a mesh's bone list is a bone. The FBX carries no
        // bone length, so it takes the same 0.2 default the glTF importer
        // uses; the rest pose comes from the node's own transform.
        if (bone_names.count(name) != 0) {
            Node n;
            n.type = NodeType::Bone;
            n.name = name;
            split_matrix(an->mTransformation, n, k);
            n.bone_length = 0.2f;
            n.parent = parent;
            self = s.add_node(n);
            ++stats.nodes;
            ++stats.bones;
            done = true;
        }
        for (unsigned i = 0; i < sc->mNumCameras && !done; ++i) {
            if (name != sc->mCameras[i]->mName.C_Str()) continue;
            Node n;
            n.type = NodeType::Camera;
            n.name = name;
            split_matrix(an->mTransformation, n, k);
            n.fov_deg = sc->mCameras[i]->mHorizontalFOV * 2.0f;
            n.parent = parent;
            self = s.add_node(n);
            ++stats.nodes;
            ++stats.cameras;
            done = true;
        }
        for (unsigned i = 0; i < sc->mNumLights && !done; ++i) {
            if (name != sc->mLights[i]->mName.C_Str()) continue;
            Node n;
            n.type = NodeType::Light;
            n.name = name;
            split_matrix(an->mTransformation, n, k);
            // Spot used to fall through to Sun here: a spot read back as
            // a directional light is wrong in a way that looks right
            // until the light is re-posed. Map all three types.
            n.light = sc->mLights[i]->mType == aiLightSource_POINT ? LightType::Point
                      : sc->mLights[i]->mType == aiLightSource_SPOT ? LightType::Spot
                                                                     : LightType::Sun;
            // assimp's aiLight has no intensity field: the file carries
            // one diffuse colour, which kiln's own exporter writes as
            // (linear colour x intensity). Recover the separation the
            // way the exporter documents it: intensity is the brightest
            // channel, colour is the remaining hue, converted back to
            // the sRGB the scene stores. A white light recovers exactly;
            // a coloured light recovers its hue and its effective
            // brightness (colour x intensity) exactly. The old code took
            // the average of the channels as the intensity and kept the
            // diffuse as the colour, which double-counted the intensity
            // into the colour and darkened every re-export.
            const Vec3 eff = to_vec3(sc->mLights[i]->mColorDiffuse);
            const float peak = std::max({eff.x, eff.y, eff.z});
            n.light_intensity = peak > 0.0f ? peak : 1.0f;
            const Vec3 lin = peak > 0.0f ? eff * (1.0f / peak) : eff;
            n.light_color = linear_to_srgb(lin);
            // No range: assimp 5.3's aiLight has no range/distance
            // field, so an FBX light always arrives with range 0
            // (unlimited). That is a real loss, named in the FBX
            // exporter's report — not a value the importer invented.
            if (n.light == LightType::Spot)
                n.light_angle_deg = 2.0f * rad2deg(sc->mLights[i]->mAngleOuterCone);
            n.parent = parent;
            self = s.add_node(n);
            ++stats.nodes;
            ++stats.lights;
            done = true;
        }
        if (!done) {
            // A plain hierarchy node. It used to be dropped, which
            // silently lost its transform and reparented its children
            // to its own parent; the file header promises the scene
            // graph and transforms come across, so keep it as an
            // empty carrying its transform.
            Node n;
            n.type = NodeType::Empty;
            n.name = name.empty() ? "empty" : name;
            split_matrix(an->mTransformation, n, k);
            n.parent = parent;
            self = s.add_node(n);
            ++stats.nodes;
        }
    }
    return import_children(s, sc, an, stats, self, bone_names, skin_sources, k);
}

/// Apply skinning to the meshes collected by import_node, now that the bone
/// nodes exist and can be found by name. Weights are per assimp vertex and
/// are mapped through the weld table to positions; a position touched by
/// more than four joints keeps its four strongest weights, normalised.
void apply_skins(Scene& s, const std::vector<SkinSource>& sources,
                 FbxImportStats& stats, double k) {
    for (const SkinSource& src : sources) {
        if (!src.am || src.am->mNumBones == 0) continue;
        if (src.mesh_slot < 0 || src.mesh_slot >= static_cast<int>(s.meshes.size()))
            continue;
        Mesh& mesh = s.meshes[static_cast<size_t>(src.mesh_slot)];
        std::vector<int> joint_slots;
        std::vector<Mat4> inv_bind;
        std::vector<int> bone_to_local(src.am->mNumBones, -1);
        for (unsigned b = 0; b < src.am->mNumBones; ++b) {
            const aiBone* bone = src.am->mBones[b];
            if (!bone) continue;
            const std::string bname = bone->mName.C_Str();
            int slot = -1;
            for (size_t q = 0; q < s.nodes.size(); ++q) {
                if (s.nodes[q].type == NodeType::Bone && s.nodes[q].name == bname) {
                    slot = static_cast<int>(q);
                    break;
                }
            }
            if (slot < 0) {
                stats.dropped_attributes.push_back("bone '" + bname +
                                                   "' (node not in file)");
                continue;
            }
            bone_to_local[b] = static_cast<int>(joint_slots.size());
            joint_slots.push_back(slot);
            Mat4 ib = to_mat4(bone->mOffsetMatrix);
            // The offset matrix translation is in file units like
            // every other position; its rotation/scale part is not.
            ib.at(0, 3) *= static_cast<float>(k);
            ib.at(1, 3) *= static_cast<float>(k);
            ib.at(2, 3) *= static_cast<float>(k);
            inv_bind.push_back(ib);
        }
        if (joint_slots.empty()) continue;
        std::vector<std::vector<std::pair<uint16_t, float>>> per_pos(
            mesh.positions.size());
        for (unsigned b = 0; b < src.am->mNumBones; ++b) {
            const aiBone* bone = src.am->mBones[b];
            if (!bone || bone_to_local[b] < 0) continue;
            const uint16_t local = static_cast<uint16_t>(bone_to_local[b]);
            for (unsigned w = 0; w < bone->mNumWeights; ++w) {
                const aiVertexWeight& vw = bone->mWeights[w];
                if (vw.mVertexId >= src.vert_to_pos.size()) continue;
                const uint32_t pos = src.vert_to_pos[vw.mVertexId];
                if (pos == UINT32_MAX || pos >= per_pos.size()) continue;
                if (vw.mWeight <= 0.0f) continue;
                per_pos[pos].push_back({local, vw.mWeight});
            }
        }
        mesh.skin.assign(mesh.positions.size(), SkinVert{});
        int skinned_positions = 0;
        for (size_t pi = 0; pi < per_pos.size(); ++pi) {
            auto& list = per_pos[pi];
            if (list.empty()) continue;
            std::sort(list.begin(), list.end(),
                      [](const std::pair<uint16_t, float>& a,
                         const std::pair<uint16_t, float>& b) { return a.second > b.second; });
            float sum = 0.0f;
            for (size_t k = 0; k < list.size() && k < 4; ++k) sum += list[k].second;
            if (sum <= 1e-6f) continue;
            SkinVert sv;
            for (int k = 0; k < 4; ++k) {
                if (static_cast<size_t>(k) < list.size()) {
                    sv.j[k] = list[static_cast<size_t>(k)].first;
                    sv.w[k] = list[static_cast<size_t>(k)].second / sum;
                }
            }
            mesh.skin[pi] = sv;
            ++skinned_positions;
        }
        if (skinned_positions == 0) continue;
        mesh.joints = std::move(joint_slots);
        mesh.inv_bind = std::move(inv_bind);
        ++stats.skins;
    }
}


/// Import every aiAnimation as a kiln clip: position, rotation and
/// scale channels per node. Shared by import_fbx (animation rides
/// with the geometry, v4.5) and import_mocap (animation only).
/// Position keys are converted by `k` metres-per-unit like every
/// other position; rotation and scale keys are unitless. Bone
/// Location tracks convert to pose deltas against the rig in the
/// scene; other nodes keep absolute parent-frame positions, which
/// is what applying a clip to them means. Constant Location/Scale
/// tracks are dropped and counted (see the loop). Mesh/morph
/// channels are named in `dropped`, never silent.
void import_animations(Scene& scene, const aiScene* ai,
                       const std::string& path, double k,
                       MocapImportStats& stats,
                       std::vector<std::string>& dropped) {
    const std::string stem = [&]() {
        const std::size_t slash = path.find_last_of("/\\");
        std::string base = slash == std::string::npos ? path : path.substr(slash + 1);
        const std::size_t dot = base.rfind('.');
        return dot == std::string::npos ? base : base.substr(0, dot);
    }();
    for (unsigned a = 0; a < ai->mNumAnimations; ++a) {
        const aiAnimation* anim = ai->mAnimations[a];
        if (!anim || anim->mNumChannels == 0) continue;
        const double tps = anim->mTicksPerSecond > 0.0 ? anim->mTicksPerSecond : 0.0;
        const float fps = (tps >= 12.0 && tps <= 240.0) ? static_cast<float>(tps) : 24.0f;
        auto frame_of = [&](double t) {
            const double seconds = tps > 0.0 ? t / tps : t;
            return 1 + static_cast<int>(std::lround(seconds * fps));
        };
        Clip clip;
        clip.name = anim->mName.length > 0 ? anim->mName.C_Str() : stem;
        if (ai->mNumAnimations > 1 && anim->mName.length == 0)
            clip.name = stem + "_" + std::to_string(a + 1);
        if (scene.find_clip(clip.name) >= 0)
            clip.name = clip.name + "_2";
        clip.fps = fps;
        for (unsigned ch = 0; ch < anim->mNumChannels; ++ch) {
            const aiNodeAnim* na = anim->mChannels[ch];
            if (!na) continue;
            const std::string node = na->mNodeName.C_Str();
            if (scene.find_node(node) < 0) stats.unmatched.push_back(node);
            auto add_track = [&](Channel channel, unsigned nkeys, auto get_value) {
                if (nkeys == 0) return;
                Track t;
                t.node = node;
                t.channel = channel;
                for (unsigned k = 0; k < nkeys; ++k) {
                    Keyframe kf;
                    kf.frame = frame_of(get_value(k).first);
                    kf.value = get_value(k).second;
                    kf.interp = Interp::Linear;
                    t.keys.push_back(kf);
                }
                t.keys.erase(std::unique(t.keys.begin(), t.keys.end(),
                                         [](const Keyframe& x, const Keyframe& y) {
                                             return x.frame == y.frame;
                                         }),
                             t.keys.end());
                if (t.keys.empty()) return;
                // Mocap Location tracks are absolute positions in the
                // file's parent frame; Kilnz bone Location tracks are pose
                // deltas from the rest offset. Convert against the rig in
                // the scene now, when the node exists as a bone: delta =
                // R_rest^-1 * (absolute - rest translation). A track whose
                // node is not in the scene stays absolute and is counted,
                // because converting it later would need the rig it will
                // be retargeted onto — import mocap after rigging.
                if (channel == Channel::Location) {
                    const int ni = scene.find_node(node);
                    if (ni >= 0 && scene.nodes[static_cast<size_t>(ni)].type == NodeType::Bone) {
                        const Node& n = scene.nodes[static_cast<size_t>(ni)];
                        const Mat4 r_rest = mat_rotation_part(
                            trs(n.translation, n.rotation_deg, n.scale));
                        const Mat4 inv_r = invert_affine(r_rest);
                        for (Keyframe& kf : t.keys)
                            kf.value = transform_point(inv_r, kf.value - n.translation);
                    } else {
                        ++stats.locations_absolute;
                    }
                }
                // A Location or Scale track whose keys never change carries
                // no motion: assimp fills every joint with its rest offset
                // as a constant Location and an identity Scale. Keeping one
                // would set a bone's pose offset to its own rest offset —
                // the offset twice — the moment the clip is applied.
                // Rotation tracks are kept even when constant: a held
                // rotation is a real pose, and the rig owns no equivalent.
                if (channel == Channel::Location || channel == Channel::Scale) {
                    bool constant = true;
                    for (size_t k = 1; k < t.keys.size(); ++k)
                        if (length(t.keys[k].value - t.keys[0].value) > 1e-6f) {
                            constant = false;
                            break;
                        }
                    if (constant) {
                        ++stats.dropped_static;
                        return;
                    }
                }
                clip.tracks.push_back(std::move(t));
            };
            add_track(Channel::Location, na->mNumPositionKeys,
                      [&](unsigned i) -> std::pair<double, Vec3> {
                          const aiVectorKey& key = na->mPositionKeys[i];
                          return {key.mTime,
                                  to_vec3(key.mValue) * static_cast<float>(k)};
                      });
            add_track(Channel::Rotation, na->mNumRotationKeys,
                      [&](unsigned k) -> std::pair<double, Vec3> {
                          const aiQuatKey& key = na->mRotationKeys[k];
                          return {key.mTime, quat_to_euler_deg(key.mValue)};
                      });
            add_track(Channel::Scale, na->mNumScalingKeys,
                      [&](unsigned k) -> std::pair<double, Vec3> {
                          const aiVectorKey& key = na->mScalingKeys[k];
                          return {key.mTime, to_vec3(key.mValue)};
                      });
        }
        // Mesh and morph channels have no kiln clip form; name
        // them instead of dropping them silently (v4.5).
        if (anim->mNumMeshChannels > 0)
            dropped.push_back("animation mesh channels (" +
                              std::to_string(anim->mNumMeshChannels) +
                              " in '" + clip.name + "')");
        if (anim->mNumMorphMeshChannels > 0)
            dropped.push_back("animation morph channels (" +
                              std::to_string(anim->mNumMorphMeshChannels) +
                              " in '" + clip.name + "')");
        if (clip.tracks.empty()) continue;
        clip.sort_keys();
        stats.tracks += clip.track_count();
        stats.keys += clip.key_count();
        stats.fps = fps;
        scene.clips.push_back(std::move(clip));
        ++stats.clips;
    }
    std::sort(stats.unmatched.begin(), stats.unmatched.end());
    stats.unmatched.erase(std::unique(stats.unmatched.begin(), stats.unmatched.end()),
                          stats.unmatched.end());
    if (scene.active_clip < 0 && !scene.clips.empty())
        scene.active_clip = static_cast<int>(scene.clips.size()) - 1;
}

}  // namespace

FbxImportStats import_fbx(Scene& scene, const std::string& path, std::string& err) {
    FbxImportStats stats;
    Assimp::Importer importer;
    // Triangulate so every face is a triangle, and join identical vertices so the
    // weld map in add_mesh has something to work with. GenSmoothNormals is
    // deliberately NOT requested: a file with no normals should be reported as
    // having none rather than being given invented ones.
    const unsigned flags = aiProcess_Triangulate | aiProcess_JoinIdenticalVertices |
                           aiProcess_SortByPType | aiProcess_FlipUVs;
    const aiScene* ai = importer.ReadFile(path, flags);
    if (!ai) {
        err = "fbx import failed: " + std::string(importer.GetErrorString());
        return stats;
    }
    if (!ai->mRootNode) {
        err = "fbx import failed: the file has no root node";
        return stats;
    }
    if (!(ai->mFlags & AI_SCENE_FLAGS_INCOMPLETE)) {
        stats.notice = std::string("assimp: ") + ai->mName.C_Str();
    }
    // Bone names first: a node is a bone only because a mesh's bone list
    // names it, and the mesh nodes are imported before their bones in
    // tree order, so the set has to exist before the walk starts.
    std::set<std::string> bone_names;
    for (unsigned mi = 0; mi < ai->mNumMeshes; ++mi) {
        const aiMesh* am = ai->mMeshes[mi];
        if (!am) continue;
        for (unsigned b = 0; b < am->mNumBones; ++b)
            if (am->mBones[b]) bone_names.insert(am->mBones[b]->mName.C_Str());
    }
    // Units (v4.5): convert file units to metres by the declared
    // UnitScaleFactor. Blender centimetre files land at real size;
    // kiln files declare metres and convert by exactly 1.
    const double k = fbx_metres_per_unit(ai, path, stats.unit_scale_factor);
    stats.metres_per_unit = k;
    if (k != 1.0) {
        std::ostringstream unit_note;
        unit_note << "units: declared UnitScaleFactor "
                  << stats.unit_scale_factor << " (cm per unit); positions, "
                  << "translations and animation position keys converted "
                  << "to metres x" << k;
        stats.notice = stats.notice.empty() ? unit_note.str()
                                            : stats.notice + "; " + unit_note.str();
    }
    std::vector<SkinSource> skin_sources;
    stats.root = import_node(scene, ai, ai->mRootNode, stats, -1, bone_names,
                             &skin_sources, k);
    apply_skins(scene, skin_sources, stats, k);
    if (stats.meshes == 0) {
        if (ai->mNumAnimations > 0) {
            err = "fbx import produced no mesh geometry, but the file has " +
                  std::to_string(ai->mNumAnimations) +
                  " animation(s): use mocap_import for animation-only files";
        } else {
            err = "fbx import produced no mesh geometry";
        }
        return stats;
    }
    // Animation rides with the geometry (v4.5): clips in the file
    // import as kiln clips through the same core mocap_import
    // uses, instead of being dropped because the caller asked for
    // a mesh. Unmatched track nodes and mesh/morph channels are
    // named in dropped_attributes.
    if (ai->mNumAnimations > 0) {
        MocapImportStats anim_stats;
        import_animations(scene, ai, path, k, anim_stats,
                          stats.dropped_attributes);
        stats.clips = anim_stats.clips;
        stats.tracks = anim_stats.tracks;
        stats.keys = anim_stats.keys;
        for (const std::string& node : anim_stats.unmatched)
            stats.dropped_attributes.push_back(
                "animation track for node '" + node +
                "' (node not in scene; track kept for retargeting)");
    }
    return stats;
}

bool import_mocap(Scene& scene, const std::string& path,
                  MocapImportStats& stats, std::string& err) {
    Assimp::Importer importer;
    // No postprocessing: triangulating or joining vertices is geometry work
    // and this import reads animations only; a postprocess step that drops
    // a node would silently lose a track.
    const aiScene* ai = importer.ReadFile(path, 0);
    if (!ai) {
        err = "mocap import failed: " + std::string(importer.GetErrorString());
        return false;
    }
    if (ai->mNumAnimations == 0) {
        err = "mocap import failed: the file has no animations";
        return false;
    }
    double unit_scale_factor = -1.0;
    const double k = fbx_metres_per_unit(ai, path, unit_scale_factor);
    std::vector<std::string> dropped;
    import_animations(scene, ai, path, k, stats, dropped);
    if (stats.clips == 0) {
        err = "mocap import failed: the file's animations have no channels with keys";
        return false;
    }
    stats.notice = std::string("assimp: ") + ai->mName.C_Str();
    for (const std::string& d : dropped)
        stats.notice += "; dropped " + d;
    return true;
}

const char* const* assimp_extension_list() {
    static const char* const kExts[] = {
        ".fbx", ".blend", ".obj", ".gltf", ".glb", ".dae", ".stl", ".ply",
        ".3ds",  ".x",    ".x3d", ".ms3d", ".lwo", ".lws", ".dxf", ".off",
        ".ifc", ".abc",  ".step", ".stp", ".iges", ".igs", ".bvh", nullptr};
    return kExts;
}

std::vector<std::string> fbx_supported_extensions() {
    Assimp::Importer importer;
    std::vector<std::string> out;
    for (const char* const* ext = assimp_extension_list(); *ext != nullptr; ++ext) {
        if (importer.IsExtensionSupported(*ext)) out.emplace_back(*ext);
    }
    return out;
}

bool fbx_can_read(const std::string& path) {
    // assimp 6.0.5 exposes CanRead only on BaseImporter, not on Importer, so
    // this is an extension check. It is a precheck, not a parse: it says the
    // linked library recognises the format, not that the file is valid.
    const std::string p = path;
    const std::size_t dot = p.rfind('.');
    if (dot == std::string::npos) return false;
    const std::string ext = lower_ascii(p.substr(dot));
    Assimp::Importer importer;
    for (const char* const* e = assimp_extension_list(); *e != nullptr; ++e) {
        if (ext == lower_ascii(*e)) return importer.IsExtensionSupported(*e);
    }
    return false;
}

}  // namespace kiln
