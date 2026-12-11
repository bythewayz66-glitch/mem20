// FBX export, via assimp.
//
// Route decision (Stage 1, recorded in DESIGN-1.5.md §4 and
// SPEC-STAGES-GATES-OBJECTIVES.md Stage 1): assimp-based export first,
// because it was measured before it was chosen. A probe built a textured,
// rigged, animated aiScene by hand and exported it with assimp 5.3's FBX
// exporter, then read the file back two independent ways — assimp's own
// re-import, and a direct parse of the FBX 7.5 binary. Measured:
// geometry, UVs, normals, skinning (Skin deformer + Cluster
// sub-deformers, LimbNode bones), diffuse colour, the embedded PNG
// texture, and animation curves (both keys, 0s -> 0 and 30s -> 2.0)
// are all in the file. What is not: metallic and roughness have no
// FBX/Phong slot, so metallic is dropped and named, and roughness is
// mapped to Phong shininess by shininess = 100 * (1 - roughness)^2,
// which round-trips exactly through assimp's own importer; the
// exporter writes an Emissive colour but no EmissiveFactor, so an
// assimp re-import reads emissive 0 even though the colour is in the
// file; and the exporter invents an Ambient of (0.2, 0.2, 0.2) and a
// CreationTimeStamp at second resolution, so two exports a second
// apart are not byte-identical. A cleanroom FBX writer that carries
// full PBR (metallic/roughness as Blender-style custom properties,
// EmissiveFactor) is scoped in TODO.md as the follow-on; it is not
// built here, and this file does not pretend otherwise.
//
// The scene is converted to assimp's model rather than written by hand:
// the node hierarchy, the render mesh (the same vertices/indices the
// GLB exporter writes), the skin weights, the materials and the clips
// are all translated, and assimp serialises the format. FBX is a
// proprietary binary format; hand-rolling a writer for it is the
// cleanroom follow-on, not this slice.

#include "assimp_io.hpp"

#include <assimp/Exporter.hpp>
#include <assimp/material.h>
#include <assimp/scene.h>

#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <sstream>

namespace kiln {

namespace {

// Euler degrees, XYZ order, to a unit quaternion — the same convention
// gltf.cpp uses, so a rotation means the same thing in both exporters.
aiQuaternion euler_deg_to_quat(Vec3 d) {
    const float hx = deg2rad(d.x) * 0.5f, hy = deg2rad(d.y) * 0.5f,
                hz = deg2rad(d.z) * 0.5f;
    const float sx = std::sin(hx), cx = std::cos(hx);
    const float sy = std::sin(hy), cy = std::cos(hy);
    const float sz = std::sin(hz), cz = std::cos(hz);
    return aiQuaternion(cx * cy * cz + sx * sy * sz, sx * cy * cz - cx * sy * sz,
                        cx * sy * cz + sx * cy * sz, cx * cy * sz - sx * sy * cz);
}

// kiln's Mat4 is column-major (m[c * 4 + r]); aiMatrix4x4 takes its
// constructor arguments row by row.
aiMatrix4x4 to_ai_mat(const Mat4& k) {
    return aiMatrix4x4(k.at(0, 0), k.at(0, 1), k.at(0, 2), k.at(0, 3),
                       k.at(1, 0), k.at(1, 1), k.at(1, 2), k.at(1, 3),
                       k.at(2, 0), k.at(2, 1), k.at(2, 2), k.at(2, 3),
                       k.at(3, 0), k.at(3, 1), k.at(3, 2), k.at(3, 3));
}

// FBX diffuse colours are linear, like glTF baseColorFactor. A
// DSL-authored material stores sRGB and is converted; an imported
// material already stores linear and is written as-is.
Vec3 albedo_linear(const Material& mat) {
    return mat.albedo_space == ColorSpace::Linear ? mat.albedo
                                                  : srgb_to_linear(mat.albedo);
}

// Phong shininess from PBR roughness, invertible through assimp's own
// importer, which reads roughness = 1 - sqrt(shininess / 100). The
// inverse is shininess = 100 * (1 - roughness)^2, so a roughness of
// 0.35 comes back as 0.35 through assimp. Blender applies its own
// shininess conversion on import, which this mapping does not control.
float roughness_to_shininess(float roughness) {
    const float r = roughness < 0.0f ? 0.0f : (roughness > 1.0f ? 1.0f : roughness);
    const float s = 100.0f * (1.0f - r) * (1.0f - r);
    return s < 1.0f ? 1.0f : s;
}

aiNode* make_node(const std::string& name) {
    aiNode* n = new aiNode(name.empty() ? "Node" : name);
    n->mTransformation = aiMatrix4x4();
    return n;
}

void set_trs(aiNode* n, const Node& src) {
    aiVector3D t(src.translation.x, src.translation.y, src.translation.z);
    aiVector3D s(src.scale.x, src.scale.y, src.scale.z);
    aiMatrix4x4 tm, rm, sm;
    aiMatrix4x4::Translation(t, tm);
    // assimp 5.3 has no quaternion-to-matrix constructor, so the rotation
    // matrix is built from the quaternion by the standard formula.
    const aiQuaternion q = euler_deg_to_quat(src.rotation_deg);
    const float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
    const float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
    const float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
    rm = aiMatrix4x4(1 - 2 * (yy + zz), 2 * (xy - wz), 2 * (xz + wy), 0,
                     2 * (xy + wz), 1 - 2 * (xx + zz), 2 * (yz - wx), 0,
                     2 * (xz - wy), 2 * (yz + wx), 1 - 2 * (xx + yy), 0,
                     0, 0, 0, 1);
    aiMatrix4x4::Scaling(s, sm);
    n->mTransformation = tm * rm * sm;
}

}  // namespace

bool export_fbx(const Scene& scene_in, const std::string& path,
                FbxExportStats& stats, std::string& err) {
    stats = FbxExportStats();
    // Evaluated modifier stacks (v4.5), as in the GLB exporter.
    Scene eval_scene;
    ExportModifierReport mod_report;
    if (!scene_evaluated_for_export(scene_in, eval_scene, mod_report, err))
        return false;
    const Scene& scene = eval_scene;
    stats.applied_modifiers = mod_report.applied;
    for (const std::string& d : mod_report.dropped) stats.dropped.push_back(d);
    aiScene* out = new aiScene();
    try {
        out->mRootNode = make_node(scene.name.empty() ? "Scene" : scene.name);
        // Units (v4.5): kiln works in metres and writes metre
        // values, so declare them: FBX UnitScaleFactor is cm per
        // unit, and 100 declares 1 unit = 1 m. The exporter used
        // to leave assimp's default 1.0 (centimetres) on metre
        // values, which made kiln files indistinguishable from
        // Blender's centimetre files on re-import.
        out->mMetaData = new aiMetadata();
        out->mMetaData->Add("UnitScaleFactor", 100.0);
        out->mMetaData->Add("OriginalUnitScaleFactor", 100.0);

        // -- materials -----------------------------------------------------
        // One assimp material per scene material, in scene order. A scene
        // with meshes but no materials at all still needs one, because
        // every assimp mesh carries a material index: the default is the
        // same grey the scene uses when it creates a material itself.
        std::vector<Material> materials = scene.materials;
        if (materials.empty()) {
            Material def;
            materials.push_back(def);
        }
        out->mNumMaterials = static_cast<unsigned>(materials.size());
        out->mMaterials = new aiMaterial*[out->mNumMaterials];
        bool metallic_dropped = false;
        bool emissive_present = false;
        for (size_t mi = 0; mi < materials.size(); ++mi) {
            const Material& mat = materials[mi];
            aiMaterial* am = new aiMaterial();
            const Vec3 lin = albedo_linear(mat);
            aiColor3D diff(lin.x, lin.y, lin.z);
            am->AddProperty(&diff, 1, AI_MATKEY_COLOR_DIFFUSE);
            if (mat.metallic > 0.0f) metallic_dropped = true;
            const float shine = roughness_to_shininess(mat.roughness);
            am->AddProperty(&shine, 1, AI_MATKEY_SHININESS);
            float shine_strength = 1.0f;
            am->AddProperty(&shine_strength, 1, AI_MATKEY_SHININESS_STRENGTH);
            if (mat.emission > 0.0f) {
                emissive_present = true;
                aiColor3D emis(lin.x * mat.emission, lin.y * mat.emission,
                               lin.z * mat.emission);
                am->AddProperty(&emis, 1, AI_MATKEY_COLOR_EMISSIVE);
            }
            aiString name(mat.name);
            am->AddProperty(&name, AI_MATKEY_NAME);
            out->mMaterials[mi] = am;
        }
        stats.materials = static_cast<int>(scene.materials.size());

        // -- embedded textures ---------------------------------------------
        // Only textures a material actually references are embedded, so an
        // unused texture does not bloat the file. The embedded bytes are
        // the scene's encoded PNG/JPEG bytes, as-is.
        std::map<int, int> texture_ai;  // scene texture index -> aiTexture index
        auto embed_texture = [&](int scene_index) -> int {
            if (scene_index < 0 || scene_index >= static_cast<int>(scene.textures.size()))
                return -1;
            auto it = texture_ai.find(scene_index);
            if (it != texture_ai.end()) return it->second;
            const Texture& tex = scene.textures[static_cast<size_t>(scene_index)];
            if (tex.bytes.empty()) return -1;
            const int idx = static_cast<int>(texture_ai.size());
            texture_ai[scene_index] = idx;
            return idx;
        };
        for (const auto& mat : materials) {
            embed_texture(mat.tex_base_color);
            embed_texture(mat.tex_normal);
        }
        out->mNumTextures = static_cast<unsigned>(texture_ai.size());
        out->mTextures = new aiTexture*[out->mNumTextures];
        for (const auto& kv : texture_ai) {
            const Texture& tex = scene.textures[static_cast<size_t>(kv.first)];
            aiTexture* at = new aiTexture();
            at->mFilename = aiString(tex.name);
            at->mWidth = static_cast<unsigned>(tex.bytes.size());
            at->mHeight = 0;  // compressed data, not raw texels
            const size_t ntex = (tex.bytes.size() + sizeof(aiTexel) - 1) / sizeof(aiTexel);
            at->pcData = new aiTexel[ntex];
            std::memcpy(at->pcData, tex.bytes.data(), tex.bytes.size());
            const std::string hint = tex.mime_type == "image/jpeg" ? "jpg" : "png";
            at->achFormatHint[0] = hint[0];
            at->achFormatHint[1] = hint[1];
            at->achFormatHint[2] = hint[2];
            out->mTextures[kv.second] = at;
        }
        stats.textures = static_cast<int>(texture_ai.size());
        // Link the embedded textures to their materials. The reference is
        // "*N", assimp's marker for embedded texture N.
        for (size_t mi = 0; mi < materials.size(); ++mi) {
            const Material& mat = materials[mi];
            aiMaterial* am = out->mMaterials[mi];
            auto it = texture_ai.find(mat.tex_base_color);
            if (it != texture_ai.end()) {
                aiString ref("*" + std::to_string(it->second));
                am->AddProperty(&ref, AI_MATKEY_TEXTURE(aiTextureType_DIFFUSE, 0));
            }
            it = texture_ai.find(mat.tex_normal);
            if (it != texture_ai.end()) {
                aiString ref("*" + std::to_string(it->second));
                am->AddProperty(&ref, AI_MATKEY_TEXTURE(aiTextureType_NORMALS, 0));
            }
        }

        // -- meshes --------------------------------------------------------
        // One assimp mesh per (kiln mesh, material) pair a node uses, so a
        // mesh shared by two nodes with different materials does not have
        // to pick one. The render mesh (vertices/indices) is the source,
        // exactly as in the GLB exporter, so all three formats export the
        // same geometry. The current pose is applied the same way the GLB
        // exporter applies it.
        struct MeshUse {
            int mesh;
            int material;
            int node;
        };
        std::vector<MeshUse> uses;
        for (size_t ni = 0; ni < scene.nodes.size(); ++ni) {
            const Node& n = scene.nodes[ni];
            if (n.type == NodeType::Camera || n.type == NodeType::Light) continue;
            if (n.type != NodeType::Mesh || n.mesh < 0 ||
                n.mesh >= static_cast<int>(scene.meshes.size()))
                continue;
            uses.push_back({n.mesh, n.material, static_cast<int>(ni)});
        }
        // Meshes with no render geometry are skipped here, not written as
        // empty slots: assimp's exporter does not accept a null mesh.
        std::vector<MeshUse> live_uses;
        std::vector<Mesh> prepared;
        for (const MeshUse& use : uses) {
            Mesh mesh = scene.meshes[static_cast<size_t>(use.mesh)];
            std::vector<Vec3> def;
            deform_positions(scene, use.node, def);
            if (def.size() == mesh.positions.size()) {
                mesh.positions = std::move(def);
                mesh_sync_render(mesh);
            }
            if (mesh.indices.empty() || mesh.vertices.empty()) continue;
            live_uses.push_back(use);
            prepared.push_back(std::move(mesh));
        }
        out->mNumMeshes = static_cast<unsigned>(live_uses.size());
        out->mMeshes = new aiMesh*[out->mNumMeshes];
        std::map<std::pair<int, int>, unsigned> mesh_ai;  // (mesh, node) -> aiMesh
        for (size_t ui = 0; ui < live_uses.size(); ++ui) {
            Mesh mesh = prepared[ui];
            const int node_index = live_uses[ui].node;
            aiMesh* am = new aiMesh();
            am->mName = aiString(mesh.name);
            am->mNumVertices = static_cast<unsigned>(mesh.vertices.size());
            am->mVertices = new aiVector3D[am->mNumVertices];
            am->mNormals = new aiVector3D[am->mNumVertices];
            for (size_t vi = 0; vi < mesh.vertices.size(); ++vi) {
                const Vertex& v = mesh.vertices[vi];
                am->mVertices[vi] = aiVector3D(v.p.x, v.p.y, v.p.z);
                am->mNormals[vi] = aiVector3D(v.n.x, v.n.y, v.n.z);
            }
            if (mesh.has_uv) {
                am->mTextureCoords[0] = new aiVector3D[am->mNumVertices];
                am->mNumUVComponents[0] = 2;
                for (size_t vi = 0; vi < mesh.vertices.size(); ++vi)
                    am->mTextureCoords[0][vi] =
                        aiVector3D(mesh.vertices[vi].uv.x, mesh.vertices[vi].uv.y, 0.0f);
            }
            const size_t ntri = mesh.indices.size() / 3;
            am->mNumFaces = static_cast<unsigned>(ntri);
            am->mFaces = new aiFace[am->mNumFaces];
            for (size_t fi = 0; fi < ntri; ++fi) {
                am->mFaces[fi].mNumIndices = 3;
                am->mFaces[fi].mIndices = new unsigned[3]{
                    mesh.indices[fi * 3], mesh.indices[fi * 3 + 1],
                    mesh.indices[fi * 3 + 2]};
            }
            am->mMaterialIndex = live_uses[ui].material >= 0
                                     ? static_cast<unsigned>(live_uses[ui].material)
                                     : 0;
            // Skinning: one aiBone per joint, weights grouped per joint,
            // offset matrix from the mesh's inverse bind matrices. The
            // exporter turns referenced bone nodes into LimbNode models.
            // `mesh.skin` is indexed by source position, not by render
            // vertex: reading it with a render-vertex index reads past the
            // array on a flat-shaded or UV-seamed mesh (a textured cube has
            // 8 positions and 24 render vertices), which wrote corrupt bone
            // weights into the FBX and crashed assimp's own importer on
            // re-import. It is expanded to render vertices first.
            const std::vector<SkinVert> skin_exp = expand_skin_to_render(mesh);
            const bool skinned = !skin_exp.empty() &&
                                 mesh.inv_bind.size() == mesh.joints.size();
            if (skinned) {
                am->mNumBones = static_cast<unsigned>(mesh.joints.size());
                am->mBones = new aiBone*[am->mNumBones];
                for (size_t b = 0; b < mesh.joints.size(); ++b) {
                    aiBone* bone = new aiBone();
                    const int joint_node = mesh.joints[b];
                    bone->mName = aiString(joint_node >= 0 &&
                                                   joint_node < static_cast<int>(scene.nodes.size())
                                               ? scene.nodes[static_cast<size_t>(joint_node)].name
                                               : "Bone");
                    std::vector<aiVertexWeight> weights;
                    for (size_t vi = 0; vi < skin_exp.size(); ++vi) {
                        const SkinVert& sv = skin_exp[vi];
                        for (int k = 0; k < 4; ++k) {
                            if (sv.j[k] == static_cast<uint16_t>(b) && sv.w[k] > 0.0001f)
                                weights.push_back(
                                    aiVertexWeight(static_cast<unsigned>(vi), sv.w[k]));
                        }
                    }
                    bone->mNumWeights = static_cast<unsigned>(weights.size());
                    bone->mWeights = new aiVertexWeight[bone->mNumWeights];
                    for (size_t wi = 0; wi < weights.size(); ++wi)
                        bone->mWeights[wi] = weights[wi];
                    bone->mOffsetMatrix = to_ai_mat(mesh.inv_bind[b]);
                    am->mBones[b] = bone;
                    stats.bones += 1;
                }
            }
            out->mMeshes[ui] = am;
            mesh_ai[{live_uses[ui].mesh, node_index}] = static_cast<unsigned>(ui);
        }
        stats.meshes = static_cast<int>(live_uses.size());

        // -- lights (v1.5 Pillar 4) ----------------------------------------
        // One aiLight per scene Light node, matched to its aiNode by name
        // — that is how assimp's FBX exporter links a light to a node,
        // and how kiln's own FBX importer finds it again. Colour is
        // linear (sRGB in the scene, converted here, like materials) and
        // multiplied by the intensity: assimp's aiLight has no separate
        // intensity field, so the file carries the effective colour
        // (linear colour x intensity) as one value. Colour/intensity
        // separation is not recoverable through assimp and is named in
        // the report below, not hidden. Ambient and specular are written
        // as 0, explicitly, so the exporter invents nothing (it invented
        // Ambient/Specular 0.2 for materials; lights get no such gift).
        // Spot cone: outer half-angle = angle/2, inner = 0.75x outer.
        // No range: assimp 5.3's aiLight has no range/distance field at
        // all (verified against /usr/include/assimp/light.h), so a
        // light's range cannot be written to FBX. It is named in the
        // report below, and a re-imported light comes back with range 0
        // (unlimited) — the value is lost, not silently changed.
        std::vector<aiLight*> ai_lights;
        for (size_t ni = 0; ni < scene.nodes.size(); ++ni) {
            const Node& n = scene.nodes[ni];
            if (n.type != NodeType::Light) continue;
            aiLight* al = new aiLight();
            al->mName = aiString(n.name);
            al->mType = n.light == LightType::Point   ? aiLightSource_POINT
                        : n.light == LightType::Spot ? aiLightSource_SPOT
                                                     : aiLightSource_DIRECTIONAL;
            al->mPosition = aiVector3D(n.translation.x, n.translation.y, n.translation.z);
            const Mat4 lr = euler_xyz(n.rotation_deg);
            const Vec3 dir = normalize(transform_dir(lr, {0, 0, -1}));
            al->mDirection = aiVector3D(dir.x, dir.y, dir.z);
            al->mUp = aiVector3D(0, 1, 0);
            // Measured assimp 5.3 behaviour (Dec 8, 2026): its FBX
            // exporter writes Color = mColorDiffuse and a CONSTANT
            // Intensity of 1000.0 for every light, while its FBX
            // importer reads the effective colour as Colour x Intensity
            // / 100 — a x10 multiplier on the round trip (verified:
            // intensities 0.5 / 1.0 / 2.0 all came back x10 through
            // assimp's own pair, and the file's Intensity property was
            // 1000.0 in all three). The file's effective colour is
            // therefore only correct for a spec reader if the written
            // Colour is pre-divided by 10: (eff / 10) x (1000 / 100) =
            // eff. A genuine Blender FBX (Intensity ~100) is unaffected
            // — the compensation lives in what kiln writes, not in what
            // it reads — and the importer needs no matching division.
            const Vec3 eff = srgb_to_linear(n.light_color) * n.light_intensity / 10.0f;
            al->mColorDiffuse = aiColor3D(eff.x, eff.y, eff.z);
            al->mColorAmbient = aiColor3D(0, 0, 0);
            al->mColorSpecular = aiColor3D(0, 0, 0);
            al->mAngleInnerCone = static_cast<float>(deg2rad(n.light_angle_deg * 0.375f));
            al->mAngleOuterCone = static_cast<float>(deg2rad(n.light_angle_deg * 0.5f));
            al->mAttenuationConstant = 1.0f;
            al->mAttenuationLinear = 0.0f;
            al->mAttenuationQuadratic = 0.0f;
            ai_lights.push_back(al);
        }
        out->mNumLights = static_cast<unsigned>(ai_lights.size());
        out->mLights = new aiLight*[ai_lights.size()];
        for (size_t i = 0; i < ai_lights.size(); ++i) out->mLights[i] = ai_lights[i];
        stats.lights = static_cast<int>(ai_lights.size());

        // -- nodes ---------------------------------------------------------
        // Every non-camera node, in scene order, with the same parentage.
        // Camera nodes are skipped the same way the GLB exporter skips
        // them: a default Camera must never leak into an export. Light
        // nodes are NOT skipped (v1.5 Pillar 4): they carry the aiLights
        // above, matched by name.
        std::vector<aiNode*> ai_nodes(scene.nodes.size(), nullptr);
        std::vector<aiNode*> roots;
        for (size_t ni = 0; ni < scene.nodes.size(); ++ni) {
            const Node& n = scene.nodes[ni];
            if (n.type == NodeType::Camera) continue;
            aiNode* an = make_node(n.name);
            set_trs(an, n);
            if (n.type == NodeType::Mesh) {
                auto it = mesh_ai.find({n.mesh, static_cast<int>(ni)});
                if (it != mesh_ai.end()) {
                    an->mNumMeshes = 1;
                    an->mMeshes = new unsigned[1]{it->second};
                }
            }
            ai_nodes[ni] = an;
            ++stats.nodes;
        }
        for (size_t ni = 0; ni < scene.nodes.size(); ++ni) {
            aiNode* an = ai_nodes[ni];
            if (!an) continue;
            const int p = scene.nodes[ni].parent;
            if (p >= 0 && p < static_cast<int>(scene.nodes.size()) && ai_nodes[static_cast<size_t>(p)]) {
                aiNode* parent = ai_nodes[static_cast<size_t>(p)];
                unsigned count = parent->mNumChildren;
                aiNode** next = new aiNode*[count + 1];
                for (unsigned c = 0; c < count; ++c) next[c] = parent->mChildren[c];
                next[count] = an;
                delete[] parent->mChildren;
                parent->mChildren = next;
                parent->mNumChildren = count + 1;
                an->mParent = parent;
            } else {
                roots.push_back(an);
                an->mParent = out->mRootNode;
            }
        }
        out->mRootNode->mNumChildren = static_cast<unsigned>(roots.size());
        out->mRootNode->mChildren = new aiNode*[roots.size()];
        for (size_t i = 0; i < roots.size(); ++i) out->mRootNode->mChildren[i] = roots[i];

        // -- animations ----------------------------------------------------
        // One aiAnimation per clip, one channel per node the clip drives.
        // Key times are seconds (frame / fps), as in the GLB exporter.
        // Tracks with fewer than two keys are kept: the probe showed the
        // exporter writes single-key curves, and a held pose is still a
        // real channel.
        out->mNumAnimations = 0;
        std::vector<aiAnimation*> anims;
        for (const Clip& clip : scene.clips) {
            const float fps = clip.fps > 0.0f ? clip.fps : 24.0f;
            std::map<std::string, aiNodeAnim*> channels;
            for (const Track& t : clip.tracks) {
                if (t.keys.empty()) continue;
                // FBX node animation has no morph-weight curve here;
                // a Weights track must not fall into the scaling
                // branch and corrupt the node transform.
                if (t.channel == Channel::Weights) continue;
                int ni = -1;
                for (size_t q = 0; q < scene.nodes.size(); ++q) {
                    if (scene.nodes[q].name == t.node) {
                        ni = static_cast<int>(q);
                        break;
                    }
                }
                if (ni < 0 || !ai_nodes[static_cast<size_t>(ni)]) continue;
                aiNodeAnim* ch = nullptr;
                auto it = channels.find(t.node);
                if (it == channels.end()) {
                    ch = new aiNodeAnim();
                    ch->mNodeName = aiString(t.node);
                    channels[t.node] = ch;
                } else {
                    ch = it->second;
                }
                const size_t nk = t.keys.size();
                if (t.channel == Channel::Location) {
                    ch->mNumPositionKeys = static_cast<unsigned>(nk);
                    ch->mPositionKeys = new aiVectorKey[nk];
                    for (size_t k = 0; k < nk; ++k)
                        ch->mPositionKeys[k] = aiVectorKey(
                            static_cast<double>(t.keys[k].frame) / fps,
                            aiVector3D(t.keys[k].value.x, t.keys[k].value.y,
                                       t.keys[k].value.z));
                } else if (t.channel == Channel::Rotation) {
                    ch->mNumRotationKeys = static_cast<unsigned>(nk);
                    ch->mRotationKeys = new aiQuatKey[nk];
                    for (size_t k = 0; k < nk; ++k)
                        ch->mRotationKeys[k] = aiQuatKey(
                            static_cast<double>(t.keys[k].frame) / fps,
                            euler_deg_to_quat(t.keys[k].value));
                } else {
                    ch->mNumScalingKeys = static_cast<unsigned>(nk);
                    ch->mScalingKeys = new aiVectorKey[nk];
                    for (size_t k = 0; k < nk; ++k)
                        ch->mScalingKeys[k] = aiVectorKey(
                            static_cast<double>(t.keys[k].frame) / fps,
                            aiVector3D(t.keys[k].value.x, t.keys[k].value.y,
                                       t.keys[k].value.z));
                }
            }
            if (channels.empty()) continue;
            // A channel with a keyless component crashes assimp's own FBX
            // importer: the exporter still writes the T/R/S curve nodes,
            // and the importer segfaults reading the empty curves (measured
            // with a standalone probe: a channel with rotation and scaling
            // keys re-imports, the same channel with only position keys
            // segfaults). A component the clip never drives is constant at
            // the node's current transform, so it is written as a single
            // key at the channel's first key time — the same value the
            // scene already holds, not an invented pose.
            for (auto& kv : channels) {
                aiNodeAnim* ch = kv.second;
                int ni = -1;
                for (size_t q = 0; q < scene.nodes.size(); ++q)
                    if (scene.nodes[q].name == kv.first) {
                        ni = static_cast<int>(q);
                        break;
                    }
                if (ni < 0) continue;
                const Node& n = scene.nodes[static_cast<size_t>(ni)];
                double t0 = 0.0;
                if (ch->mNumPositionKeys > 0) t0 = ch->mPositionKeys[0].mTime;
                else if (ch->mNumRotationKeys > 0) t0 = ch->mRotationKeys[0].mTime;
                else if (ch->mNumScalingKeys > 0) t0 = ch->mScalingKeys[0].mTime;
                if (ch->mNumPositionKeys == 0) {
                    ch->mNumPositionKeys = 1;
                    ch->mPositionKeys = new aiVectorKey[1];
                    ch->mPositionKeys[0] = aiVectorKey(
                        t0, aiVector3D(n.translation.x, n.translation.y,
                                       n.translation.z));
                }
                if (ch->mNumRotationKeys == 0) {
                    ch->mNumRotationKeys = 1;
                    ch->mRotationKeys = new aiQuatKey[1];
                    ch->mRotationKeys[0] = aiQuatKey(t0, euler_deg_to_quat(n.rotation_deg));
                }
                if (ch->mNumScalingKeys == 0) {
                    ch->mNumScalingKeys = 1;
                    ch->mScalingKeys = new aiVectorKey[1];
                    ch->mScalingKeys[0] = aiVectorKey(
                        t0, aiVector3D(n.scale.x, n.scale.y, n.scale.z));
                }
            }
            aiAnimation* anim = new aiAnimation();
            anim->mName = aiString(clip.name);
            anim->mTicksPerSecond = static_cast<double>(fps);
            double duration = 0.0;
            for (const Track& t : clip.tracks) {
                if (t.keys.empty()) continue;
                const double last = static_cast<double>(t.keys.back().frame) / fps;
                if (last > duration) duration = last;
            }
            anim->mDuration = duration;
            anim->mNumChannels = static_cast<unsigned>(channels.size());
            anim->mChannels = new aiNodeAnim*[anim->mNumChannels];
            size_t ci = 0;
            for (auto& kv : channels) anim->mChannels[ci++] = kv.second;
            anims.push_back(anim);
            ++stats.clips;
        }
        out->mNumAnimations = static_cast<unsigned>(anims.size());
        out->mAnimations = new aiAnimation*[anims.size()];
        for (size_t i = 0; i < anims.size(); ++i) out->mAnimations[i] = anims[i];
        stats.animations = static_cast<int>(anims.size());

        // -- report --------------------------------------------------------
        if (stats.lights > 0) {
            stats.dropped.push_back(
                "lights: FBX carries the effective colour (linear colour x "
                "intensity) as one value; colour/intensity separation is not "
                "recoverable through assimp, so a re-import recovers the "
                "intensity as the brightest channel and the colour from the "
                "remaining hue. The written colour is pre-divided by 10 "
                "because assimp's FBX exporter writes a constant Intensity "
                "of 1000.0 and its importer applies Colour x Intensity / "
                "100; without the division every re-imported light would "
                "be 10x too bright (measured Dec 8, 2026)");
            stats.dropped.push_back(
                "lights: a spot's inner cone is written as 0.75x the outer "
                "cone (kiln does not store an inner cone)");
            stats.dropped.push_back(
                "lights: range is not carried by FBX (assimp 5.3's aiLight "
                "has no range/distance field); a re-imported light has "
                "range 0 (unlimited)");
        }
        if (metallic_dropped)
            stats.dropped.push_back(
                "metallic: FBX has no metallic slot in the Phong model "
                "assimp writes; metallic values were not written");
        if (emissive_present)
            stats.dropped.push_back(
                "emissive factor: the emissive colour is in the file but "
                "assimp writes no EmissiveFactor, so an assimp re-import "
                "reads emissive 0");
        stats.dropped.push_back(
            "roughness: mapped to Phong shininess as "
            "shininess = 100 * (1 - roughness)^2 (invertible through "
            "assimp's importer; Blender applies its own conversion)");
        stats.dropped.push_back(
            "ambient: assimp's exporter adds Ambient (0.2, 0.2, 0.2), "
            "which was not authored");
        stats.dropped.push_back(
            "specular: assimp's exporter adds Specular (0.2, 0.2, 0.2) "
            "— kiln has no specular colour, so none was authored");
        stats.notice =
            "FBX export writes a CreationTimeStamp at second resolution, "
            "so two exports a second apart are not byte-identical; "
            "compare parsed content, not hashes. PBR parity (metallic, "
            "roughness, emissive factor) needs a cleanroom FBX writer; "
            "see TODO.md.";

        Assimp::Exporter exporter;
        const aiReturn rc = exporter.Export(out, "fbx", path);
        delete out;
        if (rc != aiReturn_SUCCESS) {
            err = std::string("assimp FBX export failed: ") + exporter.GetErrorString();
            return false;
        }
        return true;
    } catch (const std::exception& e) {
        delete out;
        err = std::string("FBX export failed: ") + e.what();
        return false;
    }
}

}  // namespace kiln
