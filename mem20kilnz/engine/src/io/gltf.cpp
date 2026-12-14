#include "gltf.hpp"

#include "../core/preview.hpp"
#include "../scene/prov.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <map>
#include <tuple>
#include <sstream>

namespace kiln {
namespace {

void append_f32(std::vector<uint8_t>& b, float v) {
    uint8_t tmp[4];
    std::memcpy(tmp, &v, 4);
    b.insert(b.end(), tmp, tmp + 4);
}
void append_u16(std::vector<uint8_t>& b, uint16_t v) {
    b.push_back(uint8_t(v));
    b.push_back(uint8_t(v >> 8));
}
void append_u32(std::vector<uint8_t>& b, uint32_t v) {
    b.push_back(uint8_t(v));
    b.push_back(uint8_t(v >> 8));
    b.push_back(uint8_t(v >> 16));
    b.push_back(uint8_t(v >> 24));
}

void pad4(std::vector<uint8_t>& b, uint8_t fill = 0x20) {
    while (b.size() % 4) b.push_back(fill);
}

bool ends_with(const std::string& s, const std::string& e) {
    return s.size() >= e.size() && s.compare(s.size() - e.size(), e.size(), e) == 0;
}

// glTF baseColorFactor and emissiveFactor are linear. A DSL-authored
// material stores sRGB display values, so the exporter converts on the
// way out — writing the raw numbers made every export come back washed
// out in Godot (DSL blue 0.15 read back as 0.42). A material imported
// from glTF already stores linear values and records that in
// Material::albedo_space, so it is written as-is: converting it again
// is the 0.477 -> 0.193 double conversion this tracking exists to stop.
// The conversion itself lives in core/math.hpp, shared by every exporter.
Vec3 albedo_linear(const Material& mat) {
    return mat.albedo_space == ColorSpace::Linear ? mat.albedo
                                                  : srgb_to_linear(mat.albedo);
}

// Append one preview PNG to a finished GLB buffer as the standard glTF image
// chain: bufferView -> image -> sampler + texture -> material.
//
// It is referenced through a second material rather than the mesh's own, so a
// viewer that ignores it renders exactly the model kiln wrote before, and a
// viewer that shows it has the thumbnail without needing a vendor extension.
void append_preview_image(nlohmann::json& g, std::vector<uint8_t>& bin, const GlbPreview& preview) {
    if (!g.contains("bufferViews")) g["bufferViews"] = nlohmann::json::array();
    if (!g.contains("images")) g["images"] = nlohmann::json::array();
    if (!g.contains("samplers")) g["samplers"] = nlohmann::json::array();
    if (!g.contains("textures")) g["textures"] = nlohmann::json::array();
    if (!g.contains("materials")) g["materials"] = nlohmann::json::array();

    pad4(bin, 0);
    uint32_t off = static_cast<uint32_t>(bin.size());
    bin.insert(bin.end(), preview.png.begin(), preview.png.end());
    pad4(bin, 0);

    nlohmann::json bv = nlohmann::json::object();
    bv["buffer"] = 0;
    bv["byteOffset"] = off;
    bv["byteLength"] = preview.png.size();  // the PNG only; padding is not part of it
    int bv_index = static_cast<int>(g["bufferViews"].size());
    g["bufferViews"].push_back(std::move(bv));

    nlohmann::json img = nlohmann::json::object();
    img["bufferView"] = bv_index;
    img["mimeType"] = "image/png";
    img["name"] = "kiln preview";
    int img_index = static_cast<int>(g["images"].size());
    g["images"].push_back(std::move(img));

    nlohmann::json smp = nlohmann::json::object();
    smp["magFilter"] = 9729;  // LINEAR
    smp["minFilter"] = 9987;  // LINEAR_MIPMAP_LINEAR
    smp["wrapS"] = 33071;     // CLAMP_TO_EDGE
    smp["wrapT"] = 33071;
    int smp_index = static_cast<int>(g["samplers"].size());
    g["samplers"].push_back(std::move(smp));

    nlohmann::json tex = nlohmann::json::object();
    tex["sampler"] = smp_index;
    tex["source"] = img_index;
    tex["name"] = "kiln preview";
    int tex_index = static_cast<int>(g["textures"].size());
    g["textures"].push_back(std::move(tex));

    nlohmann::json mat = nlohmann::json::object();
    mat["name"] = "kiln preview";
    nlohmann::json pbr = nlohmann::json::object();
    pbr["baseColorTexture"] = nlohmann::json::object({{"index", tex_index}});
    pbr["metallicFactor"] = 0.0;
    pbr["roughnessFactor"] = 1.0;
    mat["pbrMetallicRoughness"] = std::move(pbr);
    mat["doubleSided"] = true;

    // Non-standard but explicitly legal (glTF 2.0 permits extra properties) and
    // ignored by viewers that do not know them. Recorded here because kiln's own
    // exporter does not write the info.thumbnail extension.
    nlohmann::json ex = nlohmann::json::object();
    ex["kilnPreview"] = nlohmann::json::object({{"width", preview.w}, {"height", preview.h}});
    mat["extras"] = std::move(ex);

    g["materials"].push_back(std::move(mat));
}

}  // namespace

bool export_gltf(const Scene& scene_in, const std::string& path, const GlbPreview& preview,
                 const std::vector<nlohmann::json>* journal, std::string& err) {
  try {
    // Evaluated modifier stacks (v4.5): the file carries the
    // geometry the stack produces, not the base mesh. Provenance
    // below still describes the authored scene and its journal.
    Scene eval_scene;
    ExportModifierReport mod_report;
    if (!scene_evaluated_for_export(scene_in, eval_scene, mod_report, err))
        return false;
    const Scene& scene = eval_scene;
    nlohmann::json g;
    g["asset"] = nlohmann::json::object();
    g["asset"]["version"] = "2.0";
    g["asset"]["generator"] = "kiln";
    // glTF stores animation times in seconds and says nothing about the rate they
    // were authored at, so a 30fps clip reimported at the default 24fps came back
    // with its keys on the wrong frames. The rate is carried in asset extras, which
    // is the spec's designated place for tool-specific data.
    if (!scene.clips.empty()) {
        g["asset"]["extras"] = nlohmann::json::object();
        const float rate = scene.clips.front().fps > 0.0f ? scene.clips.front().fps : 24.0f;
        g["asset"]["extras"]["kiln_fps"] = rate;
    }
    // Provenance (v3.0 P13 slice 3, Family C): seed, stamp, recipe,
    // commit chain and manifest under asset.extras.kiln. Merged with
    // the fps extras above, never replacing them; null when there is
    // nothing to embed, so the no-provenance export stays
    // byte-identical.
    {
        nlohmann::json prov = provenance_export_json(scene_in, journal);
        if (!prov.is_null()) {
            if (!g["asset"].contains("extras"))
                g["asset"]["extras"] = nlohmann::json::object();
            g["asset"]["extras"]["kiln"] = std::move(prov);
        }
    }
    g["scene"] = 0;
    nlohmann::json sc = nlohmann::json::object();
    sc["name"] = scene.name;
    g["skins"] = nlohmann::json::array();
    sc["nodes"] = nlohmann::json::array();
    g["scenes"] = nlohmann::json::array({sc});

    std::vector<uint8_t> bin;
    g["buffers"] = nlohmann::json::array();
    g["bufferViews"] = nlohmann::json::array();
    g["accessors"] = nlohmann::json::array();
    g["meshes"] = nlohmann::json::array();
    g["materials"] = nlohmann::json::array();
    g["nodes"] = nlohmann::json::array();
    g["images"] = nlohmann::json::array();
    g["samplers"] = nlohmann::json::array();
    g["textures"] = nlohmann::json::array();

    // Scene textures, in scene order: image bytes go into the binary chunk
    // as-is, so an imported texture round-trips byte-identically and a
    // generated one is the PNG texture_create encoded. Colour textures are
    // sRGB and data textures are linear by the glTF definition of the slots
    // they land in; no conversion is applied to the bytes either way, which
    // is what keeps an imported texture from being double-converted.
    std::vector<int> texture_gltf(scene.textures.size(), -1);
    int shared_sampler = -1;
    for (size_t ti = 0; ti < scene.textures.size(); ++ti) {
        const Texture& tex = scene.textures[ti];
        if (tex.bytes.empty()) continue;
        if (shared_sampler < 0) {
            nlohmann::json smp = nlohmann::json::object();
            smp["magFilter"] = 9729;   // LINEAR
            smp["minFilter"] = 9987;   // LINEAR_MIPMAP_LINEAR
            smp["wrapS"] = 10497;      // REPEAT
            smp["wrapT"] = 10497;
            shared_sampler = static_cast<int>(g["samplers"].size());
            g["samplers"].push_back(std::move(smp));
        }
        pad4(bin, 0);
        const uint32_t off = static_cast<uint32_t>(bin.size());
        bin.insert(bin.end(), tex.bytes.begin(), tex.bytes.end());
        pad4(bin, 0);
        nlohmann::json bv = nlohmann::json::object();
        bv["buffer"] = 0;
        bv["byteOffset"] = off;
        bv["byteLength"] = tex.bytes.size();
        const int bv_index = static_cast<int>(g["bufferViews"].size());
        g["bufferViews"].push_back(std::move(bv));
        nlohmann::json img = nlohmann::json::object();
        img["bufferView"] = bv_index;
        img["mimeType"] = tex.mime_type;
        img["name"] = tex.name;
        const int img_index = static_cast<int>(g["images"].size());
        g["images"].push_back(std::move(img));
        nlohmann::json tx = nlohmann::json::object();
        tx["sampler"] = shared_sampler;
        tx["source"] = img_index;
        tx["name"] = tex.name;
        texture_gltf[ti] = static_cast<int>(g["textures"].size());
        g["textures"].push_back(std::move(tx));
    }

    auto texture_ref = [&](int scene_index, const Material& mat) {
        nlohmann::json ref = nlohmann::json::object();
        ref["index"] = texture_gltf[static_cast<size_t>(scene_index)];
        if (mat.texcoord != 0) ref["texCoord"] = mat.texcoord;
        return ref;
    };
    auto slot_valid = [&](int scene_index) {
        return scene_index >= 0 && scene_index < static_cast<int>(scene.textures.size()) &&
               texture_gltf[static_cast<size_t>(scene_index)] >= 0;
    };

    for (const auto& mat : scene.materials) {
        nlohmann::json pbr = nlohmann::json::object();
        // baseColorFactor is linear; convert only an sRGB-stored albedo.
        // Its alpha is the material opacity (1.0 for the old default, so
        // materials that never set it export byte-identically to before).
        const Vec3 lin = albedo_linear(mat);
        pbr["baseColorFactor"] = nlohmann::json::array({lin.x, lin.y, lin.z, mat.opacity});
        pbr["metallicFactor"] = mat.metallic;
        pbr["roughnessFactor"] = mat.roughness;
        if (slot_valid(mat.tex_base_color))
            pbr["baseColorTexture"] = texture_ref(mat.tex_base_color, mat);
        if (slot_valid(mat.tex_metallic_roughness))
            pbr["metallicRoughnessTexture"] =
                texture_ref(mat.tex_metallic_roughness, mat);
        nlohmann::json jm = nlohmann::json::object();
        jm["name"] = mat.name;
        jm["pbrMetallicRoughness"] = pbr;
        // glTF 2.0 core PBR (v4.0 P5): alphaMode only when it is not
        // OPAQUE, alphaCutoff only for MASK, doubleSided only when true,
        // normal scale and occlusion strength only when they differ from
        // 1 — so a material that never set them exports exactly as before.
        if (mat.alpha_mode == Material::AlphaMode::Mask) {
            jm["alphaMode"] = "MASK";
            jm["alphaCutoff"] = mat.alpha_cutoff;
        } else if (mat.alpha_mode == Material::AlphaMode::Blend) {
            jm["alphaMode"] = "BLEND";
        }
        if (mat.double_sided) jm["doubleSided"] = true;
        // emissiveFactor is linear too, and it is derived from the albedo.
        jm["emissiveFactor"] = nlohmann::json::array(
            {lin.x * mat.emission, lin.y * mat.emission, lin.z * mat.emission});
        if (slot_valid(mat.tex_normal)) {
            nlohmann::json nt = texture_ref(mat.tex_normal, mat);
            if (mat.normal_scale != 1.0f) nt["scale"] = mat.normal_scale;
            jm["normalTexture"] = std::move(nt);
        }
        if (slot_valid(mat.tex_occlusion)) {
            nlohmann::json ot = texture_ref(mat.tex_occlusion, mat);
            if (mat.occlusion_strength != 1.0f) ot["strength"] = mat.occlusion_strength;
            jm["occlusionTexture"] = std::move(ot);
        }
        if (slot_valid(mat.tex_emissive))
            jm["emissiveTexture"] = texture_ref(mat.tex_emissive, mat);
        // Transmission (v5 slice 6): KHR_materials_transmission /
        // _volume / _ior / _specular, written only when non-default
        // so an opaque material exports byte-identically to before.
        // attenuationDistance 0 in kiln means infinite; glTF omits
        // the field for infinity, so it is written only when > 0.
        nlohmann::json ext = nlohmann::json::object();
        if (mat.transmission > 0.0f) {
            ext["KHR_materials_transmission"] = nlohmann::json::object(
                {{"transmissionFactor", mat.transmission}});
            nlohmann::json vol = nlohmann::json::object();
            if (mat.thickness > 0.0f) vol["thicknessFactor"] = mat.thickness;
            if (mat.attenuation_distance > 0.0f) {
                vol["attenuationDistance"] = mat.attenuation_distance;
                vol["attenuationColor"] = nlohmann::json::array(
                    {mat.attenuation_color.x, mat.attenuation_color.y,
                     mat.attenuation_color.z});
            }
            if (!vol.empty()) ext["KHR_materials_volume"] = std::move(vol);
        }
        if (mat.ior != 1.5f)
            ext["KHR_materials_ior"] =
                nlohmann::json::object({{"ior", mat.ior}});
        if (mat.specular_factor != 1.0f ||
            mat.specular_color.x != 1.0f || mat.specular_color.y != 1.0f ||
            mat.specular_color.z != 1.0f) {
            nlohmann::json spec = nlohmann::json::object();
            if (mat.specular_factor != 1.0f)
                spec["specularFactor"] = mat.specular_factor;
            spec["specularColorFactor"] = nlohmann::json::array(
                {mat.specular_color.x, mat.specular_color.y,
                 mat.specular_color.z});
            ext["KHR_materials_specular"] = std::move(spec);
        }
        if (!ext.empty()) {
            jm["extensions"] = ext;
            if (!g.contains("extensionsUsed"))
                g["extensionsUsed"] = nlohmann::json::array();
            for (auto it = ext.begin(); it != ext.end(); ++it) {
                bool seen = false;
                for (const auto& e : g["extensionsUsed"])
                    if (e.is_string() && e.get<std::string>() == it.key())
                        seen = true;
                if (!seen) g["extensionsUsed"].push_back(it.key());
            }
        }
        g["materials"].push_back(std::move(jm));
    }

    std::vector<int> mesh_gltf(scene.meshes.size(), -1);

    // Hoisted out of the mesh loop so the animation pass can build samplers with
    // the same accessors, rather than duplicating the schema here.
    auto buffer_view = [](uint32_t off, size_t len, int target) {
        nlohmann::json bv = nlohmann::json::object();
        bv["buffer"] = 0;
        bv["byteOffset"] = off;
        bv["byteLength"] = len;
        bv["target"] = target;
        return bv;
    };
    auto accessor = [](int view, int ctype, size_t count, const char* type) {
        nlohmann::json ac = nlohmann::json::object();
        ac["bufferView"] = view;
        ac["componentType"] = ctype;
        ac["count"] = count;
        ac["type"] = type;
        return ac;
    };

    // glTF skin index per mesh, -1 when the mesh is not skinned.
    std::vector<int> mesh_skin_gltf(scene.meshes.size(), -1);
    for (size_t mi = 0; mi < scene.meshes.size(); ++mi) {
        Mesh mesh = scene.meshes[mi];
        int ni = -1;
        for (int i = 0; i < int(scene.nodes.size()); ++i)
            if (scene.nodes[i].mesh == int(mi)) {
                ni = i;
                break;
            }
        if (ni >= 0) {
            std::vector<Vec3> def;
            deform_positions(scene, ni, def);
            if (def.size() == mesh.positions.size()) {
                mesh.positions = std::move(def);
                mesh_sync_render(mesh);
            }
        }
        if (mesh.indices.empty() || mesh.vertices.empty()) continue;

        uint32_t pos_off = static_cast<uint32_t>(bin.size());
        Vec3 bmin = mesh.vertices[0].p, bmax = mesh.vertices[0].p;
        for (const auto& v : mesh.vertices) {
            append_f32(bin, v.p.x);
            append_f32(bin, v.p.y);
            append_f32(bin, v.p.z);
            bmin.x = std::min(bmin.x, v.p.x);
            bmin.y = std::min(bmin.y, v.p.y);
            bmin.z = std::min(bmin.z, v.p.z);
            bmax.x = std::max(bmax.x, v.p.x);
            bmax.y = std::max(bmax.y, v.p.y);
            bmax.z = std::max(bmax.z, v.p.z);
        }
        uint32_t nrm_off = static_cast<uint32_t>(bin.size());
        for (const auto& v : mesh.vertices) {
            append_f32(bin, v.n.x);
            append_f32(bin, v.n.y);
            append_f32(bin, v.n.z);
        }
        uint32_t uv_off = static_cast<uint32_t>(bin.size());
        if (mesh.has_uv) {
            for (const auto& v : mesh.vertices) {
                append_f32(bin, v.uv.x);
                append_f32(bin, v.uv.y);
            }
            pad4(bin, 0);
        }
        // Skinning attributes. Written only when the mesh is actually skinned.
        // `mesh.skin` is indexed by source position, not by render vertex,
        // so it is expanded here: a JOINTS_0 set of the wrong length makes
        // the file invalid rather than merely wrong, and reading
        // `skin[render_vertex]` directly reads past the array on a
        // flat-shaded or UV-seamed mesh (a textured cube has 8 positions
        // and 24 render vertices).
        const std::vector<SkinVert> skin_exp = expand_skin_to_render(mesh);
        const bool skinned = !skin_exp.empty();
        uint32_t joints_off = 0, weights_off = 0;
        if (skinned) {
            joints_off = static_cast<uint32_t>(bin.size());
            for (const SkinVert& sv : skin_exp) {
                for (int k = 0; k < 4; ++k) append_u16(bin, sv.j[k]);
            }
            pad4(bin, 0);
            weights_off = static_cast<uint32_t>(bin.size());
            for (const SkinVert& sv : skin_exp) {
                for (int k = 0; k < 4; ++k) append_f32(bin, sv.w[k]);
            }
            pad4(bin, 0);
        }
        uint32_t idx_off = static_cast<uint32_t>(bin.size());
        bool u32 = mesh.vertices.size() > 65535;
        for (uint32_t ix : mesh.indices) {
            if (u32) append_u32(bin, ix);
            else append_u16(bin, static_cast<uint16_t>(ix));
        }
        pad4(bin, 0);


        int bv_pos = static_cast<int>(g["bufferViews"].size());
        g["bufferViews"].push_back(buffer_view(pos_off, mesh.vertices.size() * 12, 34962));
        int bv_nrm = static_cast<int>(g["bufferViews"].size());
        g["bufferViews"].push_back(buffer_view(nrm_off, mesh.vertices.size() * 12, 34962));
        int bv_uv = -1;
        if (mesh.has_uv) {
            bv_uv = static_cast<int>(g["bufferViews"].size());
            g["bufferViews"].push_back(buffer_view(uv_off, mesh.vertices.size() * 8, 34962));
        }
        int bv_joints = -1, bv_weights = -1;
        if (skinned) {
            bv_joints = static_cast<int>(g["bufferViews"].size());
            g["bufferViews"].push_back(
                buffer_view(joints_off, skin_exp.size() * 8, 34962));
            bv_weights = static_cast<int>(g["bufferViews"].size());
            g["bufferViews"].push_back(
                buffer_view(weights_off, skin_exp.size() * 16, 34962));
        }
        int bv_idx = static_cast<int>(g["bufferViews"].size());
        g["bufferViews"].push_back(buffer_view(idx_off, mesh.indices.size() * (u32 ? 4 : 2), 34963));

        int ac_pos = static_cast<int>(g["accessors"].size());
        auto acp = accessor(bv_pos, 5126, mesh.vertices.size(), "VEC3");
        acp["min"] = nlohmann::json::array({bmin.x, bmin.y, bmin.z});
        acp["max"] = nlohmann::json::array({bmax.x, bmax.y, bmax.z});
        g["accessors"].push_back(std::move(acp));
        int ac_nrm = static_cast<int>(g["accessors"].size());
        g["accessors"].push_back(accessor(bv_nrm, 5126, mesh.vertices.size(), "VEC3"));
        int ac_uv = -1;
        if (mesh.has_uv) {
            ac_uv = static_cast<int>(g["accessors"].size());
            g["accessors"].push_back(accessor(bv_uv, 5126, mesh.vertices.size(), "VEC2"));
        }
        int ac_joints = -1, ac_weights = -1;
        if (skinned) {
            ac_joints = static_cast<int>(g["accessors"].size());
            g["accessors"].push_back(accessor(bv_joints, 5123, skin_exp.size(), "VEC4"));
            ac_weights = static_cast<int>(g["accessors"].size());
            g["accessors"].push_back(accessor(bv_weights, 5126, skin_exp.size(), "VEC4"));
        }
        int ac_idx = static_cast<int>(g["accessors"].size());
        g["accessors"].push_back(accessor(bv_idx, u32 ? 5125 : 5123, mesh.indices.size(), "SCALAR"));

        nlohmann::json attrs = nlohmann::json::object();
        attrs["POSITION"] = ac_pos;
        attrs["NORMAL"] = ac_nrm;
        // Only advertise a UV set when the mesh really has one. Writing a
        // placeholder attribute here is how files ended up claiming uvs=y while
        // carrying the per-triangle ramp from mesh_sync_render.
        if (ac_uv >= 0) attrs["TEXCOORD_0"] = ac_uv;
        if (ac_joints >= 0) {
            attrs["JOINTS_0"] = ac_joints;
            attrs["WEIGHTS_0"] = ac_weights;
        }
        nlohmann::json prim = nlohmann::json::object();
        prim["attributes"] = attrs;
        prim["indices"] = ac_idx;
        if (ac_joints >= 0) {
            // inverseBindMatrices, one mat4 per joint, in mesh joint order.
            const size_t nj = mesh.inv_bind.size();
            const size_t ibm_off = static_cast<size_t>(bin.size());
            for (size_t b = 0; b < nj; ++b) {
                const Mat4& m = mesh.inv_bind[b];
                for (int c = 0; c < 16; ++c) append_f32(bin, m.m[c]);
            }
            pad4(bin, 0);
            const int bv_ibm = static_cast<int>(g["bufferViews"].size());
            g["bufferViews"].push_back(buffer_view(
                static_cast<uint32_t>(ibm_off), nj * 64, 34962));
            const int ac_ibm = static_cast<int>(g["accessors"].size());
            g["accessors"].push_back(accessor(bv_ibm, 5126, nj, "MAT4"));
            mesh_skin_gltf[mi] = static_cast<int>(g["skins"].size());
            nlohmann::json sk = nlohmann::json::object();
            sk["name"] = mesh.name + "_skin";
            sk["inverseBindMatrices"] = ac_ibm;
            sk["joints"] = nlohmann::json::array();
            g["skins"].push_back(std::move(sk));
        }

        // Morph targets (v4.0 P12 physics bake): shape keys become
        // glTF targets when every shape value is 0 (the baked case:
        // base positions are frame zero, deltas carry the motion)
        // and every delta covers the position list. A shape with a
        // non-zero value is already folded into the exported base
        // positions by deform_positions, so writing it again as a
        // target would double it. Render vertices are mapped back
        // to source positions by quantized position, the same
        // expansion skinning uses; duplicate source positions make
        // that mapping ambiguous, so morphs are skipped then rather
        // than written wrong.
        std::vector<float> morph_weights;
        std::vector<std::string> morph_names;
        {
            bool morph_ok = !mesh.shapes.empty();
            for (const auto& sh : mesh.shapes)
                morph_ok = morph_ok && sh.value == 0.0f &&
                           sh.delta.size() == mesh.positions.size();
            auto quant = [](float x) {
                return static_cast<int>(std::lround(x * 10000.0f));
            };
            std::map<std::tuple<int, int, int>, size_t> by_pos;
            if (morph_ok) {
                for (size_t i = 0; i < mesh.positions.size(); ++i) {
                    const Vec3& mp = mesh.positions[i];
                    auto key = std::make_tuple(quant(mp.x), quant(mp.y),
                                               quant(mp.z));
                    if (!by_pos.emplace(key, i).second) morph_ok = false;
                }
            }
            if (morph_ok) {
                prim["targets"] = nlohmann::json::array();
                for (const auto& sh : mesh.shapes) {
                    const uint32_t off =
                        static_cast<uint32_t>(bin.size());
                    Vec3 dmin{0, 0, 0}, dmax{0, 0, 0};
                    bool first = true;
                    for (const Vertex& v : mesh.vertices) {
                        auto it = by_pos.find(std::make_tuple(
                            quant(v.p.x), quant(v.p.y), quant(v.p.z)));
                        const Vec3 d = it == by_pos.end()
                                           ? Vec3{0, 0, 0}
                                           : sh.delta[it->second];
                        append_f32(bin, d.x);
                        append_f32(bin, d.y);
                        append_f32(bin, d.z);
                        if (first) { dmin = d; dmax = d; first = false; }
                        dmin = {std::min(dmin.x, d.x),
                                std::min(dmin.y, d.y),
                                std::min(dmin.z, d.z)};
                        dmax = {std::max(dmax.x, d.x),
                                std::max(dmax.y, d.y),
                                std::max(dmax.z, d.z)};
                    }
                    pad4(bin, 0);
                    const int bv = static_cast<int>(g["bufferViews"].size());
                    g["bufferViews"].push_back(buffer_view(
                        off, mesh.vertices.size() * 12, 34962));
                    const int ac = static_cast<int>(g["accessors"].size());
                    auto acc = accessor(bv, 5126, mesh.vertices.size(),
                                        "VEC3");
                    acc["min"] = nlohmann::json::array({dmin.x, dmin.y, dmin.z});
                    acc["max"] = nlohmann::json::array({dmax.x, dmax.y, dmax.z});
                    g["accessors"].push_back(std::move(acc));
                    nlohmann::json target = nlohmann::json::object();
                    target["POSITION"] = ac;
                    prim["targets"].push_back(std::move(target));
                    morph_weights.push_back(0.0f);
                    morph_names.push_back(sh.name);
                }
            }
        }
        mesh_gltf[mi] = static_cast<int>(g["meshes"].size());
        nlohmann::json jm = nlohmann::json::object();
        jm["name"] = mesh.name;
        jm["primitives"] = nlohmann::json::array({prim});
        if (!morph_weights.empty()) {
            jm["weights"] = morph_weights;
            jm["extras"] = nlohmann::json::object();
            jm["extras"]["targetNames"] = morph_names;
        }
        g["meshes"].push_back(std::move(jm));
    }

    // -- lights (v1.5 Pillar 4): KHR_lights_punctual ----------------------
    //
    // Before this pillar the exporter skipped Light nodes entirely, so
    // lighting never exported at all. A light now exports as a node with
    // a KHR_lights_punctual extension pointing at a top-level light
    // entry. Cameras are still skipped (PR #525): a default Camera must
    // never leak into an export, and a light exists only if an agent or
    // an import put it in the scene — there is no default Sun anywhere
    // in this path. Colour is sRGB in the scene and linear in the file,
    // the same discipline as Material::albedo. glTF intensity is in lux
    // for a directional light and candela for point/spot; kiln's
    // intensity is written as-is and documented as the glTF value, so
    // a round trip through kiln's own importer is exact.
    std::vector<int> light_index(scene.nodes.size(), -1);
    nlohmann::json punctual = nlohmann::json::array();
    for (size_t i = 0; i < scene.nodes.size(); ++i) {
        const Node& n = scene.nodes[i];
        if (n.type != NodeType::Light) continue;
        nlohmann::json jl = nlohmann::json::object();
        jl["name"] = n.name;
        jl["type"] = n.light == LightType::Point   ? "point"
                     : n.light == LightType::Spot ? "spot"
                                                  : "directional";
        const Vec3 lin = srgb_to_linear(n.light_color);
        jl["color"] = nlohmann::json::array({lin.x, lin.y, lin.z});
        jl["intensity"] = n.light_intensity;
        if (n.light != LightType::Sun && n.light_range > 0) jl["range"] = n.light_range;
        if (n.light == LightType::Spot) {
            const float outer = deg2rad(n.light_angle_deg * 0.5f);
            nlohmann::json spot = nlohmann::json::object();
            spot["innerConeAngle"] = outer * 0.75f;
            spot["outerConeAngle"] = outer;
            jl["spot"] = std::move(spot);
        }
        light_index[i] = static_cast<int>(punctual.size());
        punctual.push_back(std::move(jl));
    }
    if (!punctual.empty()) {
        if (!g.contains("extensionsUsed")) g["extensionsUsed"] = nlohmann::json::array();
        g["extensionsUsed"].push_back("KHR_lights_punctual");
        if (!g.contains("extensions")) g["extensions"] = nlohmann::json::object();
        g["extensions"]["KHR_lights_punctual"] =
            nlohmann::json::object({{"lights", std::move(punctual)}});
    }

    std::vector<int> node_index(scene.nodes.size(), -1);
    for (size_t i = 0; i < scene.nodes.size(); ++i) {
        const Node& n = scene.nodes[i];
        // Cameras are view/authoring aids, not modeled geometry: a GLB
        // carries only meshes and their materials. The default Camera
        // used to be injected at startup and ended up in every export,
        // so Godot scenes arrived with a stray camera. Skipped nodes
        // keep node_index -1, which the animation, skin and parenting
        // passes below already treat as "not in the file". Lights are
        // NOT skipped: they export as KHR_lights_punctual nodes above.
        if (n.type == NodeType::Camera) continue;
        nlohmann::json jn = nlohmann::json::object();
        jn["name"] = n.name;
        jn["translation"] = nlohmann::json::array({n.translation.x, n.translation.y, n.translation.z});
        jn["scale"] = nlohmann::json::array({n.scale.x, n.scale.y, n.scale.z});
        // glTF rotation is quaternion; convert XYZ euler
        float sx = std::sin(deg2rad(n.rotation_deg.x) * 0.5f);
        float cx = std::cos(deg2rad(n.rotation_deg.x) * 0.5f);
        float sy = std::sin(deg2rad(n.rotation_deg.y) * 0.5f);
        float cy = std::cos(deg2rad(n.rotation_deg.y) * 0.5f);
        float sz = std::sin(deg2rad(n.rotation_deg.z) * 0.5f);
        float cz = std::cos(deg2rad(n.rotation_deg.z) * 0.5f);
        float qx = sx * cy * cz - cx * sy * sz;
        float qy = cx * sy * cz + sx * cy * sz;
        float qz = cx * cy * sz - sx * sy * cz;
        float qw = cx * cy * cz + sx * sy * sz;
        jn["rotation"] = nlohmann::json::array({qx, qy, qz, qw});
        if (n.type == NodeType::Light && light_index[i] >= 0) {
            jn["extensions"] = nlohmann::json::object();
            jn["extensions"]["KHR_lights_punctual"] =
                nlohmann::json::object({{"light", light_index[i]}});
        }
        if (n.type == NodeType::Mesh && n.mesh >= 0 && n.mesh < static_cast<int>(mesh_gltf.size()) &&
            mesh_gltf[n.mesh] >= 0) {
            jn["mesh"] = mesh_gltf[n.mesh];
            if (n.material >= 0 && n.material < static_cast<int>(scene.materials.size())) {
                int gi = mesh_gltf[n.mesh];
                g["meshes"].at(gi)["primitives"].at(0)["material"] = n.material;
            }
            if (mesh_skin_gltf[n.mesh] >= 0) {
                jn["skin"] = mesh_skin_gltf[n.mesh];
            }
        }
        node_index[i] = static_cast<int>(g["nodes"].size());
        g["nodes"].push_back(std::move(jn));
        g["scenes"][0]["nodes"].push_back(node_index[i]);
    }

    // -- procedural graphs --------------------------------------------------
    //
    // The graph itself goes into the file, not only the mesh it evaluates to.
    // Without this a procedural model is just a mesh: the recipe is lost, the file
    // cannot be re-parameterised, and two files that look identical are
    // indistinguishable. Graphs are named on the node that evaluated them, so the
    // link between a graph and its result survives.
    //
    // Carried under a vendor extension rather than bare extras, with
    // extensionsUsed naming it, so a reader that does not know the extension can
    // tell the recipe apart from anything it invented.
    if (!scene.graphs.empty()) {
        // Append, do not overwrite: KHR_lights_punctual may already be
        // in extensionsUsed from the lights pass above.
        if (!g.contains("extensionsUsed")) g["extensionsUsed"] = nlohmann::json::array();
        g["extensionsUsed"].push_back("KHR_kiln_procedural");
        if (!g.contains("extensions")) g["extensions"] = nlohmann::json::object();
        nlohmann::json jk = nlohmann::json::object();
        jk["graphs"] = graphs_to_json(scene.graphs);
        jk["version"] = 1;
        g["extensions"]["KHR_kiln_procedural"] = std::move(jk);

        // Name the graph that produced each result node.
        for (size_t i = 0; i < scene.nodes.size(); ++i) {
            const Node& n = scene.nodes[i];
            if (n.type != NodeType::Mesh) continue;
            // The result node is named <graph>_result, which is how graph_evaluate
            // names it, so the association is read back off the name.
            const std::string suffix = "_result";
            if (n.name.size() <= suffix.size()) continue;
            const std::string base = n.name.substr(0, n.name.size() - suffix.size());
            bool is_graph_result = false;
            for (const NodeGraph& gr : scene.graphs) {
                if (gr.name == base) is_graph_result = true;
            }
            if (!is_graph_result) continue;
            if (i >= node_index.size() || node_index[i] < 0) continue;
            g["nodes"][static_cast<size_t>(node_index[i])]["extensions"] =
                nlohmann::json::object();
            g["nodes"][static_cast<size_t>(node_index[i])]["extensions"]
                 ["KHR_kiln_procedural"] = nlohmann::json::object({{"graph", base}});
        }
    }

    // -- animations ---------------------------------------------------------
    //
    // Written as glTF animation channels, one sampler per track. Times go in
    // seconds (frame / fps) because that is what glTF specifies, and rotation
    // tracks become quaternions because that is the only rotation form glTF
    // accepts. CUBICSPLINE is used for bezier tracks, whose tangents are stored
    // here as value-per-frame and have to be scaled by the time delta.
    if (!scene.clips.empty()) {
        g["animations"] = nlohmann::json::array();
        auto euler_deg_to_quat = [](Vec3 d, float out[4]) {
            const float hx = deg2rad(d.x) * 0.5f, hy = deg2rad(d.y) * 0.5f,
                        hz = deg2rad(d.z) * 0.5f;
            const float sx = std::sin(hx), cx = std::cos(hx);
            const float sy = std::sin(hy), cy = std::cos(hy);
            const float sz = std::sin(hz), cz = std::cos(hz);
            out[0] = sx * cy * cz - cx * sy * sz;
            out[1] = cx * sy * cz + sx * cy * sz;
            out[2] = cx * sy * sz - sx * cy * cz;
            out[3] = cx * cy * cz + sx * sy * sz;
        };
        for (const Clip& clip : scene.clips) {
            const float fps = clip.fps > 0.0f ? clip.fps : 24.0f;
            nlohmann::json janim = nlohmann::json::object();
            janim["name"] = clip.name;
            // Per-animation rate, so a file with clips at different rates survives.
            janim["extras"] = nlohmann::json::object();
            janim["extras"]["kiln_fps"] = fps;
            janim["samplers"] = nlohmann::json::array();
            janim["channels"] = nlohmann::json::array();
            int written = 0;
            for (const Track& t : clip.tracks) {
                if (t.keys.size() < 2) continue;  // glTF needs at least two keys
                // Track names are node names; resolve to a scene node index.
                int ni = -1;
                for (size_t q = 0; q < scene.nodes.size(); ++q) {
                    if (scene.nodes[q].name == t.node) {
                        ni = static_cast<int>(q);
                        break;
                    }
                }
                if (ni < 0 || node_index[static_cast<size_t>(ni)] < 0) continue;
                const bool is_weights = t.channel == Channel::Weights;
                if (is_weights &&
                    (t.keys.front().weights.empty() ||
                     t.keys.back().weights.size() !=
                         t.keys.front().weights.size()))
                    continue;  // no morph weights to write
                const bool cubic =
                    !is_weights &&
                    (t.keys.front().interp == Interp::Bezier ||
                     t.keys.back().interp == Interp::Bezier);
                const bool is_rot = t.channel == Channel::Rotation;
                const int comps =
                    is_weights
                        ? static_cast<int>(t.keys.front().weights.size())
                        : (is_rot ? 4 : 3);

                // input: key times in seconds, required to be strictly increasing
                const uint32_t t_off = static_cast<uint32_t>(bin.size());
                for (const Keyframe& k : t.keys) append_f32(bin, float(k.frame) / fps);
                pad4(bin, 0);
                const int bv_t = static_cast<int>(g["bufferViews"].size());
                g["bufferViews"].push_back(buffer_view(
                    t_off, t.keys.size() * 4, 34962));
                const int ac_t = static_cast<int>(g["accessors"].size());
                nlohmann::json acc_t = nlohmann::json::object();
                acc_t["bufferView"] = bv_t;
                acc_t["componentType"] = 5126;
                acc_t["count"] = t.keys.size();
                acc_t["type"] = "SCALAR";
                // glTF requires min/max on animation input samplers.
                acc_t["min"] = nlohmann::json::array({float(t.keys.front().frame) / fps});
                acc_t["max"] = nlohmann::json::array({float(t.keys.back().frame) / fps});
                g["accessors"].push_back(std::move(acc_t));

                // output: value, or in/value/out for CUBICSPLINE
                const uint32_t o_off = static_cast<uint32_t>(bin.size());
                for (std::size_t i = 0; i < t.keys.size(); ++i) {
                    const Keyframe& k = t.keys[i];
                    auto push = [&](Vec3 v, const Vec3& tan) {
                        if (is_rot) {
                            float q[4];
                            euler_deg_to_quat(v, q);
                            for (int c = 0; c < 4; ++c) append_f32(bin, q[c]);
                        } else {
                            append_f32(bin, v.x);
                            append_f32(bin, v.y);
                            append_f32(bin, v.z);
                        }
                        if (cubic) {
                            const float dt = float(i + 1 < t.keys.size()
                                                       ? t.keys[i + 1].frame - k.frame
                                                       : k.frame - t.keys[i - 1].frame);
                            if (is_rot) {
                                float qt[4];
                                euler_deg_to_quat(tan * dt, qt);
                                for (int c = 0; c < 4; ++c) append_f32(bin, qt[c]);
                            } else {
                                append_f32(bin, tan.x * dt);
                                append_f32(bin, tan.y * dt);
                                append_f32(bin, tan.z * dt);
                            }
                        }
                    };
                    if (is_weights) {
                        for (float w : k.weights) append_f32(bin, w);
                    } else if (cubic) {
                        const Vec3 in_t = k.in_tan;
                        const Vec3 out_t = k.out_tan;
                        push(in_t, Vec3{0, 0, 0});
                        push(k.value, Vec3{0, 0, 0});
                        push(out_t, Vec3{0, 0, 0});
                    } else {
                        push(k.value, Vec3{0, 0, 0});
                    }
                }
                pad4(bin, 0);
                const size_t olen = t.keys.size() * (cubic ? 3u : 1u) * comps * 4u;
                const int bv_o = static_cast<int>(g["bufferViews"].size());
                g["bufferViews"].push_back(buffer_view(o_off, olen, 34962));
                const int ac_o = static_cast<int>(g["accessors"].size());
                g["accessors"].push_back(accessor(
                    bv_o, 5126,
                    t.keys.size() * (cubic ? 3u : 1u) *
                        (is_weights ? static_cast<size_t>(comps) : 1u),
                    is_weights ? "SCALAR" : (is_rot ? "VEC4" : "VEC3")));

                nlohmann::json smp = nlohmann::json::object();
                smp["input"] = ac_t;
                smp["output"] = ac_o;
                smp["interpolation"] = cubic ? "CUBICSPLINE" : (t.keys.front().interp ==
                                                               Interp::Step ? "STEP"
                                                                            : "LINEAR");
                const int si = static_cast<int>(janim["samplers"].size());
                janim["samplers"].push_back(std::move(smp));
                nlohmann::json ch = nlohmann::json::object();
                ch["sampler"] = si;
                ch["target"] = nlohmann::json::object();
                ch["target"]["node"] = node_index[static_cast<size_t>(ni)];
                ch["target"]["path"] =
                    is_weights ? "weights"
                               : (is_rot ? "rotation"
                                         : (t.channel == Channel::Scale
                                                ? "scale"
                                                : "translation"));
                janim["channels"].push_back(std::move(ch));
                ++written;
            }
            if (written == 0) continue;  // do not emit an animation with no channels
            g["animations"].push_back(std::move(janim));
        }
        if (g["animations"].empty()) g["animations"] = nlohmann::json::array();
    }

    // Joints can only be resolved once every node has an index, so the skin
    // joint lists are filled here rather than during the mesh pass.
    for (size_t i = 0; i < scene.meshes.size(); ++i) {
        const int si = mesh_skin_gltf[i];
        if (si < 0) continue;
        const Mesh& m = scene.meshes[i];
        nlohmann::json joints = nlohmann::json::array();
        for (const int j : m.joints) {
            if (j >= 0 && j < static_cast<int>(scene.nodes.size()) &&
                node_index[j] >= 0) {
                joints.push_back(node_index[j]);
            }
        }
        g["skins"][si]["joints"] = std::move(joints);
    }

    // The scene itself carries the supersampling factor the run rendered with,
    // so a file found later says how its preview was drawn. Absent unless a
    // preview was asked for, which keeps the no-preview path byte-identical.
    if (preview.enabled) {
        nlohmann::json sx = nlohmann::json::object();
        sx["samples"] = preview.samples;
        g["scenes"][0]["extras"] = std::move(sx);
    }

    for (size_t i = 0; i < scene.nodes.size(); ++i) {
        int p = scene.nodes[i].parent;
        // Either end may have been skipped above (camera/light), in which case
        // the child becomes a root node instead of dangling off a missing one.
        if (node_index[i] < 0) continue;
        if (p >= 0 && p < static_cast<int>(scene.nodes.size()) && node_index[p] >= 0) {
            if (!g["nodes"][node_index[p]].contains("children"))
                g["nodes"][node_index[p]]["children"] = nlohmann::json::array();
            g["nodes"][node_index[p]]["children"].push_back(node_index[i]);
        }
    }

    // Only a GLB has a binary chunk a plain bufferView image can live in; the
    // separate .gltf + .bin pair the branch below writes is left untouched.
    bool glb_target = ends_with(path, ".glb") || ends_with(path, ".GLB");
    if (preview.enabled && glb_target) append_preview_image(g, bin, preview);

    nlohmann::json buf = nlohmann::json::object();
    buf["byteLength"] = bin.size();
    g["buffers"] = nlohmann::json::array({buf});

    bool glb = glb_target;
    if (!glb) {
        std::string bin_path = path;
        auto dot = bin_path.find_last_of('.');
        if (dot != std::string::npos) bin_path = bin_path.substr(0, dot);
        bin_path += ".bin";
        auto slash = bin_path.find_last_of('/');
        std::string uri = slash == std::string::npos ? bin_path : bin_path.substr(slash + 1);
        g["buffers"][0]["uri"] = uri;
        std::ofstream bf(bin_path, std::ios::binary);
        if (!bf) {
            err = "cannot write " + bin_path;
            return false;
        }
        bf.write(reinterpret_cast<const char*>(bin.data()), static_cast<std::streamsize>(bin.size()));
        std::ofstream jf(path);
        if (!jf) {
            err = "cannot write " + path;
            return false;
        }
        jf << g.dump(2);
        return true;
    }

    std::string json = g.dump();
    std::vector<uint8_t> json_bytes(json.begin(), json.end());
    pad4(json_bytes, 0x20);
    pad4(bin, 0);

    std::vector<uint8_t> out;
    uint32_t total = 12 + 8 + static_cast<uint32_t>(json_bytes.size()) + 8 + static_cast<uint32_t>(bin.size());
    append_u32(out, 0x46546C67);
    append_u32(out, 2);
    append_u32(out, total);
    append_u32(out, static_cast<uint32_t>(json_bytes.size()));
    append_u32(out, 0x4E4F534A);
    out.insert(out.end(), json_bytes.begin(), json_bytes.end());
    append_u32(out, static_cast<uint32_t>(bin.size()));
    append_u32(out, 0x004E4942);
    out.insert(out.end(), bin.begin(), bin.end());

    std::ofstream f(path, std::ios::binary);
    if (!f) {
        err = "cannot write " + path;
        return false;
    }
    f.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
    return true;
  } catch (const std::exception& e) {
    err = std::string("gltf: ") + e.what();
    return false;
  }
}

bool export_gltf(const Scene& scene, const std::string& path, const GlbPreview& preview,
                 std::string& err) {
    // No journal available: the recipe is omitted, the rest still embeds.
    return export_gltf(scene, path, preview, nullptr, err);
}

bool export_gltf(const Scene& scene, const std::string& path, std::string& err) {
    // The historical call, kept so every existing caller keeps its behaviour.
    return export_gltf(scene, path, GlbPreview{}, err);
}

bool save_scene(const Scene& scene, const std::string& path, std::string& err) {
    std::ofstream f(path);
    if (!f) {
        err = "cannot write " + path;
        return false;
    }
    f << scene_to_json(scene).dump(2);
    return true;
}

bool load_scene(Scene& scene, const std::string& path, std::string& err) {
    std::ifstream f(path);
    if (!f) {
        err = "cannot read " + path;
        return false;
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    try {
        auto j = nlohmann::json::parse(ss.str());
        return scene_from_json(j, scene);
    } catch (const std::exception& e) {
        err = e.what();
        return false;
    }
}

}  // namespace kiln
