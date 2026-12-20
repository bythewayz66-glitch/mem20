#include "ops.hpp"

#include "../io/assimp_io.hpp"
#include "../io/gltf.hpp"
#include "../render/pathtrace.hpp"
#include "../render/software.hpp"
#include "../render/post.hpp"
#include "../scene/intent.hpp"
#include "../scene/p13_registry.hpp"
#include "../scene/proto.hpp"
#include "../scene/prov.hpp"
#include "../scene/gen.hpp"
#include "../scene/gate.hpp"
#include "../scene/geo.hpp"
#include "../scene/interop.hpp"
#include "../scene/rigi.hpp"
#include "../scene/mem.hpp"
#include "../scene/ux.hpp"
#include "../scene/genpipe.hpp"
#include "../scene/neural.hpp"
#include "../scene/beauty.hpp"
#include "../scene/reflib.hpp"
#include "../scene/lens.hpp"
#include "../scene/refine.hpp"
#include "../scene/uvflow.hpp"
#include "../scene/transmission.hpp"
#include "../scene/detail.hpp"
#include "../scene/declared.hpp"
#include "../scene/lineage.hpp"
#include "../scene/deform.hpp"
#include "../scene/cam.hpp"
#include "../scene/stage.hpp"
#include "../scene/neuraldepth.hpp"
#include "../scene/groom.hpp"
#include "../scene/cloth.hpp"
#include "../scene/motion.hpp"
#include "../scene/rigdomain.hpp"
#include "../scene/simcache.hpp"
#include "../scene/meshdomain.hpp"
#include "../scene/curvedomain.hpp"
#include "../scene/loft.hpp"
#include "../scene/objectdomain.hpp"
#include "../scene/nodedomain.hpp"
#include "../scene/animdomain.hpp"
#include "../scene/trackingdomain.hpp"
#include "../scene/materialdomain.hpp"
#include "../scene/seqdomain.hpp"
#include "../scene/finaldomain.hpp"
#include "../scene/world.hpp"
#include "../scene/audio.hpp"
#include "../scene/destruction.hpp"
#include "../scene/vegetation.hpp"
#include "../scene/architecture.hpp"
#include "../scene/water.hpp"
#include "../scene/teamwork.hpp"
#include "../scene/capstone.hpp"
#include "../scene/delivery.hpp"
#include "../scene/agentops.hpp"
#include "../scene/factory.hpp"
#include "../scene/verify.hpp"
#include "../scene/retopo.hpp"
#include "../scene/sculpt.hpp"
#include "../scene/texture.hpp"
#include "../scene/unwrap.hpp"
#include "../scene/p8.hpp"
#include "../scene/physics.hpp"
#include "../scene/seq.hpp"
#include "../scene/p15.hpp"
#include "../scene/collab.hpp"
#include "../scene/market.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <unistd.h>
#include <zlib.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif

namespace kiln {
namespace {

std::string require_str(const nlohmann::json& j, const char* k, const std::string& d = {}) {
    if (j.contains(k) && j[k].is_string()) return j[k].get<std::string>();
    return d;
}

Vec3 require_vec3(const nlohmann::json& j, const char* k, Vec3 d = {}) {
    if (!j.contains(k)) return d;
    const auto& v = j[k];
    if (v.is_array() && v.size() >= 3) return {v[0].get<float>(), v[1].get<float>(), v[2].get<float>()};
    return d;
}

bool finite(float x) { return x == x && x > -3.0e38f && x < 3.0e38f; }

float require_f(const nlohmann::json& j, const char* k, float d = 0) {
    if (!j.contains(k)) return d;
    if (j[k].is_number()) return j[k].get<float>();
    return d;
}

/// One material as JSON, in the same shape scene_to_json writes, so an op
/// result and a saved scene describe the same material the same way.
nlohmann::json material_to_json(const Scene& s, const Material& m) {
    auto tex_name = [&](int idx) -> nlohmann::json {
        if (idx < 0 || idx >= static_cast<int>(s.textures.size())) return nullptr;
        return s.textures[static_cast<size_t>(idx)].name;
    };
    return {{"name", m.name},
            {"albedo", nlohmann::json::array({m.albedo.x, m.albedo.y, m.albedo.z})},
            {"albedo_space", m.albedo_space == ColorSpace::Linear ? "linear" : "srgb"},
            {"roughness", m.roughness},
            {"metallic", m.metallic},
            {"emission", m.emission},
            {"sss", m.sss},
            {"sss_scale", m.sss_scale},
            {"opacity", m.opacity},
            {"alpha_mode",
             m.alpha_mode == Material::AlphaMode::Mask
                 ? "mask"
                 : (m.alpha_mode == Material::AlphaMode::Blend ? "blend" : "opaque")},
            {"alpha_cutoff", m.alpha_cutoff},
            {"double_sided", m.double_sided},
            {"normal_scale", m.normal_scale},
            {"occlusion_strength", m.occlusion_strength},
            {"transmission", m.transmission},
            {"thickness", m.thickness},
            {"attenuation_color", nlohmann::json::array(
                                      {m.attenuation_color.x,
                                       m.attenuation_color.y,
                                       m.attenuation_color.z})},
            {"attenuation_distance", m.attenuation_distance},
            {"ior", m.ior},
            {"specular_factor", m.specular_factor},
            {"specular_color", nlohmann::json::array({m.specular_color.x,
                                                     m.specular_color.y,
                                                     m.specular_color.z})},
            {"tex_base_color", tex_name(m.tex_base_color)},
            {"tex_metallic_roughness", tex_name(m.tex_metallic_roughness)},
            {"tex_normal", tex_name(m.tex_normal)},
            {"tex_occlusion", tex_name(m.tex_occlusion)},
            {"tex_emissive", tex_name(m.tex_emissive)},
            {"texcoord", m.texcoord}};
}

int resolve_node(Scene& s, const nlohmann::json& op) {
    if (op.contains("id") && op["id"].is_number_integer()) return s.find_node_id(op["id"].get<uint32_t>());
    if (op.contains("target") && op["target"].is_string()) return s.find_node(op["target"].get<std::string>());
    if (op.contains("name") && op["name"].is_string() && op.value("op", "") != "create")
        return s.find_node(op["name"].get<std::string>());
    return s.selection;
}

int add_material(Scene& s, Vec3 albedo) {
    Material m;
    m.name = "Material";
    m.albedo = albedo;
    s.materials.push_back(m);
    return static_cast<int>(s.materials.size()) - 1;
}

std::string lower_copy(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Animation channel/axis naming (v4.0 P6), shared by the curve,
// driver and NLA ops so every surface spells them the same way.
bool parse_channel(const std::string& s, Channel& out) {
    const std::string t = lower_copy(s);
    if (t == "location" || t == "translation") out = Channel::Location;
    else if (t == "rotation") out = Channel::Rotation;
    else if (t == "scale") out = Channel::Scale;
    else return false;
    return true;
}
const char* channel_name(Channel ch) {
    return ch == Channel::Location ? "location"
           : ch == Channel::Rotation ? "rotation"
           : ch == Channel::Weights ? "weights"
                                     : "scale";
}
bool parse_axis(const nlohmann::json& op, const char* key, int& out) {
    if (!op.contains(key)) return true;
    if (op[key].is_number()) {
        out = static_cast<int>(op[key].get<double>());
        return out >= 0 && out <= 2;
    }
    if (op[key].is_string()) {
        const std::string t = lower_copy(op[key].get<std::string>());
        if (t == "x") out = 0;
        else if (t == "y") out = 1;
        else if (t == "z") out = 2;
        else return false;
        return true;
    }
    return false;
}
const char* axis_name(int axis) { return axis == 0 ? "x" : (axis == 1 ? "y" : "z"); }
nlohmann::json vec3_arr(Vec3 v) { return nlohmann::json::array({v.x, v.y, v.z}); }
const char* interp_name(Interp i) {
    return i == Interp::Step ? "step" : (i == Interp::Bezier ? "bezier" : "linear");
}
bool parse_interp(const std::string& s, Interp& out) {
    const std::string t = lower_copy(s);
    if (t == "step") out = Interp::Step;
    else if (t == "linear") out = Interp::Linear;
    else if (t == "bezier" || t == "smooth") out = Interp::Bezier;
    else return false;
    return true;
}
nlohmann::json driver_json(const Driver& d) {
    return {{"name", d.name},
            {"source_node", d.source_node},
            {"source_channel", channel_name(d.source_channel)},
            {"source_axis", axis_name(d.source_axis)},
            {"target_node", d.target_node},
            {"target_channel", channel_name(d.target_channel)},
            {"target_axis", axis_name(d.target_axis)},
            {"mode", d.mode},
            {"scale", d.scale},
            {"offset", d.offset},
            {"clamp", d.clamp},
            {"min_value", d.min_value},
            {"max_value", d.max_value},
            {"enabled", d.enabled}};
}
nlohmann::json strip_json(const Scene& s, const NlaStrip& st) {
    return {{"name", st.name},
            {"clip", st.clip},
            {"start", st.start},
            {"end", nla_strip_end(s, st)},
            {"repeat", st.repeat},
            {"weight", st.weight},
            {"fade_in", st.fade_in},
            {"fade_out", st.fade_out},
            {"blend", st.additive ? "additive" : "replace"},
            {"enabled", st.enabled}};
}

OpResult fail(const std::string& m) { return {false, m}; }
OpResult ok(const std::string& m) { return {true, m}; }

/// Convert an intent op's result (Family A / P13 registry) into the
/// dispatcher's result shape. The intent module never touches the
/// dispatcher, so this is the one conversion point.
OpResult from_intent(const IntentResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_verify(const VerifyResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_reflib(const RefLibResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_beauty(const BeautyResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_lens(const LensResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_refine(const RefineResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_uvflow(const UvFlowResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_transmission(const TransmissionResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_detail(const DetailResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_declared(const DeclaredResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_deform(const DeformResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}
OpResult from_cam(const CamResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}
OpResult from_stage(const StageResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_groom(const GroomResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_cloth(const ClothResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_motion(const MotionResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}
OpResult from_rigdomain(const RigDomainResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_simcache(const SimCacheResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_meshdomain(const MeshDomainResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}
OpResult from_curvedomain(const CurveDomainResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_loft(const LoftResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_objectdomain(const ObjectDomainResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_nodedomain(const NodeDomainResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_animdomain(const AnimDomainResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_trackingdomain(const TrackingDomainResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_materialdomain(const MaterialDomainResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_seqdomain(const SeqDomainResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_finaldomain(const FinalDomainResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_world(const WorldResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_audio(const AudioResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_vegetation(const VegetationResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_architecture(const ArchitectureResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_delivery(const DeliveryResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}
OpResult from_capstone(const CapstoneResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_teamwork(const TeamworkResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_water(const WaterResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_destruction(const DestructionResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_neuraldepth(const NeuralDepthResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_lineage(const LineageResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_agent(const AgentResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_prov(const ProvResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_proto(const ProtoResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_gen(const GenResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_gate(const GateResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_geo(const GeoResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_interop(const InteropResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_rigi(const RigiResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_mem(const MemResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_ux(const UxResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_genpipe(const GenPipeResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_factory(const FactoryResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_seq(const SeqResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_p15(const P15Result& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_collab(const CollabResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

OpResult from_market(const MarketResult& r) {
    OpResult out;
    out.ok = r.ok;
    out.message = r.message;
    out.data = r.data;
    return out;
}

bool read_file_bytes(const std::string& path, std::vector<uint8_t>& out, std::string& err) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        err = "cannot read " + path;
        return false;
    }
    f.seekg(0, std::ios::end);
    std::streamoff n = f.tellg();
    if (n < 0) {
        err = "cannot size " + path;
        return false;
    }
    if (n > 64 * 1024 * 1024) {
        err = path + " is " + std::to_string(n) + " bytes, over the 64 MiB texture limit";
        return false;
    }
    f.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(n));
    if (n > 0) f.read(reinterpret_cast<char*>(out.data()), n);
    if (!f) {
        err = "read failed for " + path;
        return false;
    }
    return true;
}

/// The material a texture op addresses: "material" names a material (created
/// when it does not exist yet), otherwise the target node's material (created
/// when the node has none). -1 when there is no material to address and no
/// node to create one on.
int resolve_material_for_texture(Scene& s, const nlohmann::json& op) {
    if (op.contains("material") && op["material"].is_string()) {
        const std::string want = op["material"].get<std::string>();
        for (size_t i = 0; i < s.materials.size(); ++i)
            if (s.materials[i].name == want) return static_cast<int>(i);
        Material m;
        m.name = want;
        s.materials.push_back(m);
        return static_cast<int>(s.materials.size()) - 1;
    }
    int i = resolve_node(s, op);
    if (i < 0) return -1;
    Node& n = s.nodes[static_cast<size_t>(i)];
    if (n.material < 0) n.material = add_material(s, {0.72f, 0.73f, 0.76f});
    return n.material;
}

/// Warnings for a texture assignment that will not show as expected
/// (#584): meshes using the material with no UVs sample one texel
/// everywhere, and a near-black albedo multiplies a base-colour
/// texture to black. Named at assignment time, not discovered at
/// render time.
std::vector<std::string> texture_assignment_warnings(Scene& s, int mi,
                                                     const std::string& slot) {
    std::vector<std::string> warnings;
    if (mi < 0 || mi >= static_cast<int>(s.materials.size())) return warnings;
    const Material& mat = s.materials[static_cast<size_t>(mi)];
    std::vector<std::string> no_uv;
    for (const Node& n : s.nodes) {
        if (n.material != mi || n.type != NodeType::Mesh || n.mesh < 0 ||
            n.mesh >= static_cast<int>(s.meshes.size()))
            continue;
        Mesh& mesh = s.meshes[static_cast<size_t>(n.mesh)];
        mesh_sync_render(mesh);
        if (!mesh.has_uv) no_uv.push_back(n.name);
    }
    if (!no_uv.empty()) {
        std::string list;
        for (size_t k = 0; k < no_uv.size() && k < 8; ++k)
            list += (k ? ", " : "") + no_uv[k];
        if (no_uv.size() > 8)
            list += ", +" + std::to_string(no_uv.size() - 8) + " more";
        warnings.push_back("mesh(es) " + list +
                           " have no UVs; the texture will sample a single "
                           "texel everywhere — run uv_box/uv_unwrap first");
    }
    if (slot == "base_color") {
        const float lum =
            0.2126f * mat.albedo.x + 0.7152f * mat.albedo.y +
            0.0722f * mat.albedo.z;
        if (lum < 0.02f)
            warnings.push_back(
                "material '" + mat.name +
                "' albedo is near-black and multiplies the base_color "
                "texture, so it will render black — set albedo white to "
                "see the texture as-is");
    }
    return warnings;
}

/// A material by exact name, or -1. Unlike resolve_material_for_texture
/// this never creates one: the v4.5 kernel ops (normal_strength,
/// material_merge, slot_clear) repair what exists, and silently
/// inventing the material they were asked to repair would hide the
/// caller's mistake.
int find_material(const Scene& s, const std::string& name) {
    for (size_t i = 0; i < s.materials.size(); ++i)
        if (s.materials[i].name == name) return static_cast<int>(i);
    return -1;
}

/// The existing material an op addresses: "material" names one,
/// otherwise the target node's material. -1 with `err` naming what
/// was missing; nothing is created.
int resolve_existing_material(Scene& s, const nlohmann::json& op, std::string& err) {
    if (op.contains("material") && op["material"].is_string()) {
        const std::string want = op["material"].get<std::string>();
        const int mi = find_material(s, want);
        if (mi < 0) err = "no material named '" + want + "'";
        return mi;
    }
    const int i = resolve_node(s, op);
    if (i < 0) {
        err = "no target node or material";
        return -1;
    }
    const int mi = s.nodes[static_cast<size_t>(i)].material;
    if (mi < 0 || mi >= static_cast<int>(s.materials.size())) {
        err = "node '" + s.nodes[static_cast<size_t>(i)].name + "' has no material";
        return -1;
    }
    return mi;
}

/// Drop textures that no material slot references any more, restricted
/// to `candidates` (the indices an op just unreferenced), remapping
/// every material slot index. Returns the removed texture names.
/// slot_clear and material_merge are the releasing ops: a texture they
/// leave orphaned would inflate the texture budget forever with no op
/// able to remove it, so they drop it and report it. Undo restores it
/// (whole-scene snapshots). set_texture replacement deliberately does
/// not do this — the replaced texture may be reassigned next.
std::vector<std::string> drop_unreferenced_textures(Scene& s,
                                                    const std::set<int>& candidates) {
    std::vector<std::string> removed;
    if (candidates.empty()) return removed;
    std::set<int> referenced;
    for (const Material& m : s.materials) {
        for (int ti : {m.tex_base_color, m.tex_metallic_roughness, m.tex_normal,
                       m.tex_occlusion, m.tex_emissive})
            if (ti >= 0) referenced.insert(ti);
    }
    std::set<int> drop;
    for (int idx : candidates)
        if (idx >= 0 && idx < static_cast<int>(s.textures.size()) &&
            !referenced.count(idx))
            drop.insert(idx);
    if (drop.empty()) return removed;
    std::map<int, int> remap;
    std::vector<Texture> kept;
    for (size_t i = 0; i < s.textures.size(); ++i) {
        const int idx = static_cast<int>(i);
        if (drop.count(idx)) {
            removed.push_back(s.textures[i].name);
            continue;
        }
        remap[idx] = static_cast<int>(kept.size());
        kept.push_back(std::move(s.textures[i]));
    }
    s.textures = std::move(kept);
    auto fix = [&](int& field) {
        if (field < 0) return;
        const auto it = remap.find(field);
        field = it == remap.end() ? -1 : it->second;
    };
    for (Material& m : s.materials) {
        fix(m.tex_base_color);
        fix(m.tex_metallic_roughness);
        fix(m.tex_normal);
        fix(m.tex_occlusion);
        fix(m.tex_emissive);
    }
    return removed;
}

std::string unique_texture_name(const Scene& s, std::string base) {
    if (base.empty()) base = "Texture";
    bool taken = false;
    for (const auto& t : s.textures)
        if (t.name == base) taken = true;
    if (!taken) return base;
    for (int k = 2;; ++k) {
        const std::string cand = base + "_" + std::to_string(k);
        taken = false;
        for (const auto& t : s.textures)
            if (t.name == cand) taken = true;
        if (!taken) return cand;
    }
}

Vec3 colour_from_op(const nlohmann::json& op, const char* key, Vec3 dflt) {
    if (op.contains(key) && op[key].is_array() && op[key].size() >= 3)
        return {op[key][0].get<float>(), op[key][1].get<float>(), op[key][2].get<float>()};
    return require_vec3(op, key, dflt);
}

bool parse_axis(const std::string& s, Vec3& out) {
    std::string k = s;
    for (char& c : k) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (k == "x" || k == "+x") out = {1, 0, 0};
    else if (k == "y" || k == "+y" || k == "vertical") out = {0, 1, 0};
    else if (k == "z" || k == "+z") out = {0, 0, 1};
    else if (k == "horizontal") out = {1, 0, 0};
    else return false;
    return true;
}

Edge edge_from_json(const nlohmann::json& j) {
    if (j.is_array() && j.size() >= 2 && j[0].is_number() && j[1].is_number())
        return make_edge(j[0].get<uint32_t>(), j[1].get<uint32_t>());
    return {};
}

std::vector<uint32_t> current_verts(const Scene& s, const Mesh& mesh) {
    // A selection can outlive an edit that shrank the mesh. Never hand a stale
    // index to a vertex op.
    auto live = [&](std::vector<uint32_t> v) {
        v.erase(std::remove_if(v.begin(), v.end(), [&](uint32_t i) { return i >= mesh.positions.size(); }), v.end());
        return v;
    };
    if (s.edit_mode == EditMode::Vert && !s.vert_sel.empty()) return live(s.vert_sel);
    if (!s.face_sel.empty()) return live(verts_of_faces(mesh, s.face_sel));
    if (!s.edge_sel.empty()) {
        std::set<uint32_t> u;
        for (Edge e : s.edge_sel) {
            u.insert(e.a);
            u.insert(e.b);
        }
        return live({u.begin(), u.end()});
    }
    std::vector<uint32_t> all(mesh.positions.size());
    for (size_t i = 0; i < all.size(); ++i) all[i] = uint32_t(i);
    return all;
}

}  // namespace

// ---------------------------------------------------------------------------
// SnapshotStack (#581): compressed snapshots, disk spill over budget.
// ---------------------------------------------------------------------------

namespace {

uint64_t snapshot_ram_budget() {
    static const uint64_t budget = [] {
        const char* env = std::getenv("KILNZ_SNAPSHOT_RAM_MB");
        long mb = env ? std::atol(env) : 256;
        if (mb < 1) mb = 1;
        return static_cast<uint64_t>(mb) * 1024 * 1024;
    }();
    return budget;
}

std::string zlib_compress(const std::vector<uint8_t>& in) {
    uLongf bound = compressBound(static_cast<uLong>(in.size()));
    std::string out(bound, '\0');
    if (compress2(reinterpret_cast<Bytef*>(out.data()), &bound, in.data(),
                  static_cast<uLong>(in.size()), Z_BEST_SPEED) != Z_OK)
        return {};
    out.resize(bound);
    return out;
}

std::vector<uint8_t> zlib_decompress(const std::string& in, size_t hint) {
    std::vector<uint8_t> out(hint ? hint : in.size() * 8 + 1024);
    for (;;) {
        uLongf len = static_cast<uLongf>(out.size());
        int rc = uncompress(out.data(), &len,
                            reinterpret_cast<const Bytef*>(in.data()),
                            static_cast<uLong>(in.size()));
        if (rc == Z_OK) {
            out.resize(len);
            return out;
        }
        if (rc != Z_BUF_ERROR) return {};
        out.resize(out.size() * 2);
    }
}

std::string pack_json(const nlohmann::json& j) {
    return zlib_compress(nlohmann::json::to_cbor(j));
}

nlohmann::json unpack_json(const std::string& packed) {
    std::vector<uint8_t> cbor = zlib_decompress(packed, 0);
    if (cbor.empty()) return nlohmann::json::object();
    return nlohmann::json::from_cbor(cbor);
}

/// Structural JSON diff (#581). Patch forms:
///   {"=": v}          replace whole value
///   {"o": {k: sub}, "d": [keys]}   object edits + deletions
///   {"a": {"i": sub}} array same-length element edits
///   {"p": [v...]}     array append (old is an exact prefix)
///   {"t": n}          array truncate to n (new is exact prefix)
///   {}                unchanged
/// Fast structural hash: nlohmann operator== over geometry arrays
/// is the diff bottleneck (#581 soak went quadratic in time).
/// Two independent 64-bit mixes; equality by hash pair.
struct JsonHash {
    uint64_t h1 = 1469598103934665603ull;
    uint64_t h2 = 1099511628211ull;
    void mix(uint64_t v) {
        h1 = (h1 ^ v) * 1099511628211ull;
        h2 = (h2 + v) * 14029467366897019727ull;
        h2 ^= h2 >> 29;
    }
    void bytes(const char* p, size_t n) {
        for (size_t i = 0; i < n; ++i) mix(static_cast<unsigned char>(p[i]));
    }
};

void json_hash_into(const nlohmann::json& j, JsonHash& h) {
    h.mix(static_cast<uint64_t>(j.type()) + 0x9e3779b97f4a7c15ull);
    switch (j.type()) {
        case nlohmann::json::value_t::null:
        case nlohmann::json::value_t::discarded:
            break;
        case nlohmann::json::value_t::boolean:
            h.mix(j.get<bool>() ? 1 : 0);
            break;
        case nlohmann::json::value_t::number_integer:
            h.mix(static_cast<uint64_t>(j.get<int64_t>()));
            break;
        case nlohmann::json::value_t::number_unsigned:
            h.mix(j.get<uint64_t>());
            break;
        case nlohmann::json::value_t::number_float: {
            double d = j.get<double>();
            uint64_t bits;
            std::memcpy(&bits, &d, 8);
            h.mix(bits);
            break;
        }
        case nlohmann::json::value_t::string: {
            const std::string& s = j.get_ref<const std::string&>();
            h.mix(s.size());
            h.bytes(s.data(), s.size());
            break;
        }
        case nlohmann::json::value_t::array:
            h.mix(j.size());
            for (const auto& e : j) json_hash_into(e, h);
            break;
        case nlohmann::json::value_t::object:
            h.mix(j.size());
            for (auto it = j.begin(); it != j.end(); ++it) {
                h.bytes(it.key().data(), it.key().size());
                json_hash_into(it.value(), h);
            }
            break;
        case nlohmann::json::value_t::binary: {
            const auto& b = j.get_binary();
            h.mix(b.size());
            h.bytes(reinterpret_cast<const char*>(b.data()), b.size());
            break;
        }
    }
}

SnapshotStack::HashPair json_hash_of(const nlohmann::json& j) {
    JsonHash h;
    json_hash_into(j, h);
    return {h.h1, h.h2};
}

/// Hashes of a snapshot's top-level values and array elements.
void snapshot_hashes(const nlohmann::json& snap,
                     std::map<std::string, SnapshotStack::HashPair>& keys,
                     std::map<std::string, std::vector<SnapshotStack::HashPair>>& arrays) {
    keys.clear();
    arrays.clear();
    for (auto it = snap.begin(); it != snap.end(); ++it) {
        keys[it.key()] = json_hash_of(it.value());
        if (it.value().is_array()) {
            auto& elems = arrays[it.key()];
            elems.reserve(it.value().size());
            for (const auto& e : it.value()) elems.push_back(json_hash_of(e));
        }
    }
}

/// Delta patch from the previous snapshot (known only by hashes)
/// to `snap`. Changed top-level values are stored whole, except
/// arrays, where only changed/appended elements are stored. One
/// hash traversal of the new snapshot per push; the previous
/// scene is never re-traversed (#581 time bound).
nlohmann::json snapshot_delta(
    const std::map<std::string, SnapshotStack::HashPair>& prev_keys,
    const std::map<std::string, std::vector<SnapshotStack::HashPair>>& prev_arrays,
    const nlohmann::json& snap,
    std::map<std::string, SnapshotStack::HashPair>& new_keys,
    std::map<std::string, std::vector<SnapshotStack::HashPair>>& new_arrays) {
    snapshot_hashes(snap, new_keys, new_arrays);
    nlohmann::json patch = nlohmann::json::object();
    nlohmann::json edits = nlohmann::json::object();
    for (auto it = snap.begin(); it != snap.end(); ++it) {
        const std::string& key = it.key();
        auto pit = prev_keys.find(key);
        if (pit != prev_keys.end() && pit->second == new_keys[key]) continue;
        const nlohmann::json& v = it.value();
        auto pait = prev_arrays.find(key);
        if (v.is_array() && pait != prev_arrays.end()) {
            const auto& prev_elems = pait->second;
            const auto& new_elems = new_arrays[key];
            size_t common = std::min(prev_elems.size(), new_elems.size());
            bool prefix = true;
            for (size_t i = 0; i < common && prefix; ++i)
                prefix = (prev_elems[i] == new_elems[i]);
            if (prefix && v.size() > prev_elems.size()) {
                nlohmann::json appended = nlohmann::json::array();
                for (size_t i = prev_elems.size(); i < v.size(); ++i)
                    appended.push_back(v[i]);
                edits[key] = {{"p", std::move(appended)}};
                continue;
            }
            if (prefix && v.size() < prev_elems.size()) {
                edits[key] = {{"t", v.size()}};
                continue;
            }
            if (v.size() == prev_elems.size()) {
                nlohmann::json elem_edits = nlohmann::json::object();
                for (size_t i = 0; i < v.size(); ++i)
                    if (!(prev_elems[i] == new_elems[i]))
                        elem_edits[std::to_string(i)] = {{"=", v[i]}};
                if (!elem_edits.empty()) {
                    edits[key] = {{"a", std::move(elem_edits)}};
                    continue;
                }
            }
        }
        edits[key] = {{"=", v}};
    }
    nlohmann::json deleted = nlohmann::json::array();
    for (const auto& kv : prev_keys)
        if (!snap.contains(kv.first)) deleted.push_back(kv.first);
    if (!edits.empty()) patch["o"] = std::move(edits);
    if (!deleted.empty()) patch["d"] = std::move(deleted);
    return patch;
}

void json_patch(nlohmann::json& a, const nlohmann::json& patch) {
    if (patch.empty()) return;
    if (patch.contains("=")) {
        a = patch["="];
        return;
    }
    if (patch.contains("o")) {
        for (auto it = patch["o"].begin(); it != patch["o"].end(); ++it) {
            if (!a.contains(it.key())) a[it.key()] = nlohmann::json();
            json_patch(a[it.key()], it.value());
        }
    }
    if (patch.contains("d"))
        for (const auto& k : patch["d"]) a.erase(k.get<std::string>());
    if (patch.contains("a"))
        for (auto it = patch["a"].begin(); it != patch["a"].end(); ++it)
            json_patch(a[static_cast<size_t>(std::stoul(it.key()))], it.value());
    if (patch.contains("p"))
        for (const auto& v : patch["p"]) a.push_back(v);
    if (patch.contains("t")) {
        size_t n = patch["t"].get<size_t>();
        while (a.size() > n) a.erase(a.end() - 1);
    }
}

}  // namespace

SnapshotStack::SnapshotStack(SnapshotStack&& other) noexcept
    : entries(std::move(other.entries)),
      spill_path(std::move(other.spill_path)),
      ram_bytes(other.ram_bytes),
      last_key_hashes(std::move(other.last_key_hashes)),
      last_array_hashes(std::move(other.last_array_hashes)),
      last_hashes_valid(other.last_hashes_valid) {
    other.ram_bytes = 0;
    other.last_hashes_valid = false;
}

SnapshotStack& SnapshotStack::operator=(SnapshotStack&& other) noexcept {
    if (this != &other) {
        drop_spill_file();
        entries = std::move(other.entries);
        spill_path = std::move(other.spill_path);
        ram_bytes = other.ram_bytes;
        last_key_hashes = std::move(other.last_key_hashes);
        last_array_hashes = std::move(other.last_array_hashes);
        last_hashes_valid = other.last_hashes_valid;
        other.ram_bytes = 0;
        other.last_hashes_valid = false;
    }
    return *this;
}

SnapshotStack::~SnapshotStack() { drop_spill_file(); }

void SnapshotStack::drop_spill_file() {
    if (!spill_path.empty()) {
        std::remove(spill_path.c_str());
        spill_path.clear();
    }
}

void SnapshotStack::push_back(const nlohmann::json& snapshot) {
    // Full checkpoint every 64 entries; structural delta otherwise.
    size_t since_full = 0;
    for (size_t i = entries.size(); i-- > 0;) {
        if (!entries[i].delta) break;
        ++since_full;
    }
    Entry e;
    if (entries.empty() || since_full >= 63) {
        e.bytes = pack_json(snapshot);
        e.delta = false;
        snapshot_hashes(snapshot, last_key_hashes, last_array_hashes);
    } else {
        if (!last_hashes_valid) {
            snapshot_hashes(at(entries.size() - 1), last_key_hashes,
                            last_array_hashes);
        }
        std::map<std::string, HashPair> new_keys;
        std::map<std::string, std::vector<HashPair>> new_arrays;
        nlohmann::json patch = snapshot_delta(last_key_hashes, last_array_hashes,
                                              snapshot, new_keys, new_arrays);
        e.bytes = pack_json(patch);
        e.delta = true;
        last_key_hashes = std::move(new_keys);
        last_array_hashes = std::move(new_arrays);
    }
    last_hashes_valid = true;
    ram_bytes += e.bytes.size();
    entries.push_back(std::move(e));
    maybe_spill();
#ifdef __GLIBC__
    // Building the snapshot DOM transiently allocates scene-sized
    // memory; glibc arenas retain that high-water mark as RSS even
    // though it is freed. Return it, or RSS still reads as OOM
    // growth over a long session (#581).
    malloc_trim(0);
#endif
}

std::string SnapshotStack::read_entry(const Entry& e) const {
    if (!e.spilled) return e.bytes;
    std::string out(static_cast<size_t>(e.spill_len), '\0');
    std::FILE* f = std::fopen(spill_path.c_str(), "rb");
    if (!f) return {};
    std::fseek(f, static_cast<long>(e.spill_off), SEEK_SET);
    size_t got = std::fread(out.data(), 1, out.size(), f);
    std::fclose(f);
    out.resize(got);
    return out;
}

nlohmann::json SnapshotStack::at(size_t i) const {
    size_t base = i;
    while (entries[base].delta) --base;
    nlohmann::json state = unpack_json(read_entry(entries[base]));
    for (size_t k = base + 1; k <= i; ++k)
        json_patch(state, unpack_json(read_entry(entries[k])));
    return state;
}

nlohmann::json SnapshotStack::back() const { return at(entries.size() - 1); }

void SnapshotStack::pop_back() {
    if (entries.empty()) return;
    if (!entries.back().spilled) ram_bytes -= entries.back().bytes.size();
    entries.pop_back();
    last_hashes_valid = false;
}

void SnapshotStack::clear() {
    entries.clear();
    ram_bytes = 0;
    last_key_hashes.clear();
    last_array_hashes.clear();
    last_hashes_valid = false;
    drop_spill_file();
}

void SnapshotStack::resize(size_t n) {
    while (entries.size() > n) pop_back();
}

void SnapshotStack::erase_front() {
    if (entries.empty()) return;
    // The next entry may be a delta against the one being erased:
    // materialise it as a full checkpoint first, or the chain breaks.
    if (entries.size() > 1 && entries[1].delta) {
        nlohmann::json state = at(1);
        Entry& next = entries[1];
        if (!next.spilled) ram_bytes -= next.bytes.size();
        next.bytes = pack_json(state);
        next.spilled = false;
        next.delta = false;
        ram_bytes += next.bytes.size();
    }
    if (!entries.front().spilled) ram_bytes -= entries.front().bytes.size();
    entries.erase(entries.begin());
    maybe_spill();
}

size_t SnapshotStack::spilled_count() const {
    size_t n = 0;
    for (const Entry& e : entries)
        if (e.spilled) ++n;
    return n;
}

bool SnapshotStack::spill_entry(Entry& e) {
    if (spill_path.empty()) {
        const char* tmp = std::getenv("TMPDIR");
        std::string pattern = std::string(tmp && *tmp ? tmp : "/tmp") +
                              "/kilnz-snapshots-" + std::string(6, 'X');
        std::vector<char> buf(pattern.begin(), pattern.end());
        buf.push_back('\0');
        int fd = mkstemp(buf.data());
        if (fd < 0) return false;
        close(fd);
        spill_path = buf.data();
    }
    std::FILE* f = std::fopen(spill_path.c_str(), "ab");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    long off = std::ftell(f);
    size_t wrote = std::fwrite(e.bytes.data(), 1, e.bytes.size(), f);
    std::fclose(f);
    if (off < 0 || wrote != e.bytes.size()) return false;
    e.spill_off = static_cast<uint64_t>(off);
    e.spill_len = e.bytes.size();
    e.spilled = true;
    ram_bytes -= e.bytes.size();
    std::string().swap(e.bytes);
    return true;
}

void SnapshotStack::maybe_spill() {
    const uint64_t budget = snapshot_ram_budget();
    for (Entry& e : entries) {
        if (ram_bytes <= budget) return;
        if (e.spilled) continue;
        if (!spill_entry(e)) {
            std::cerr << "kiln: snapshot spill to disk failed; keeping "
                         "undo snapshots in RAM ("
                      << ram_bytes / (1024 * 1024) << " MB)\n";
            return;
        }
    }
}

void Document::push_undo() {
    undo.push_back(scene_to_json(scene));
    if (max_undo > 0 && static_cast<int>(undo.size()) > max_undo)
        undo.erase_front();
    redo.clear();
    ++undo_seq;
}

bool Document::undo_once() {
    if (undo.empty()) return false;
    redo.push_back(scene_to_json(scene));
    scene_from_json(undo.back(), scene);
    undo.pop_back();
    return true;
}

bool Document::redo_once() {
    if (redo.empty()) return false;
    undo.push_back(scene_to_json(scene));
    scene_from_json(redo.back(), scene);
    redo.pop_back();
    return true;
}

void Document::reset() {
    scene = Scene{};
    undo.clear();
    redo.clear();
    journal.clear();
}

void Document::record(const nlohmann::json& op, const OpResult& r, bool mutated) {
    nlohmann::json entry = nlohmann::json::object();
    entry["op"] = op;
    entry["ok"] = r.ok;
    entry["message"] = r.message;
    entry["mutated"] = mutated;
    if (op.is_object() && op.contains("actor") && op["actor"].is_string() &&
        !op["actor"].get<std::string>().empty())
        entry["actor"] = op["actor"];
    if (!r.data.is_null() && !(r.data.is_object() && r.data.empty())) {
        // The journal is the provenance record and is kept whole
        // (P16), but an op's result payload can be megabytes
        // (critique records, mesh dumps). Replay needs the op, not
        // the payload: oversized data is replaced by a named
        // truncation record with its size, never silently dropped
        // and never retained whole (#581).
        std::string dumped = r.data.dump();
        if (dumped.size() > 65536) {
            entry["data"] = {{"truncated", true},
                             {"bytes", dumped.size()},
                             {"reason", "journal payload cap 64KB (#581); "
                                        "op and verdict retained whole"}};
        } else {
            entry["data"] = r.data;
        }
    }
    journal.push_back(std::move(entry));
    if (max_journal > 0 && static_cast<int>(journal.size()) > max_journal) {
        journal.erase(journal.begin(),
                     journal.begin() + (static_cast<int>(journal.size()) - max_journal));
    }
}

nlohmann::json Document::session_to_json() const {
    nlohmann::json j = scene_to_json(scene);
    // Snapshots are stored compressed (#581); the session file keeps
    // the plain-JSON form it always had, so old and new engines read
    // each other's handoffs.
    nlohmann::json undo_json = nlohmann::json::array();
    for (size_t i = 0; i < undo.size(); ++i) undo_json.push_back(undo.at(i));
    nlohmann::json redo_json = nlohmann::json::array();
    for (size_t i = 0; i < redo.size(); ++i) redo_json.push_back(redo.at(i));
    j["_session"] = {{"version", 1},
                     {"undo", std::move(undo_json)},
                     {"redo", std::move(redo_json)},
                     {"journal", journal},
                     {"undo_seq", undo_seq}};
    return j;
}

bool Document::restore_session_json(const nlohmann::json& j, std::string& err) {
    if (!j.is_object() || !j.contains("_session") || !j["_session"].is_object()) {
        err = "session document has no _session record";
        return false;
    }
    const nlohmann::json& s = j["_session"];
    if (s.value("version", 0) != 1) {
        err = "unsupported _session version";
        return false;
    }
    for (const char* key : {"undo", "redo", "journal"}) {
        if (!s.contains(key) || !s[key].is_array()) {
            err = std::string("_session.") + key + " must be an array";
            return false;
        }
    }
    if (!s.contains("undo_seq") || !s["undo_seq"].is_number_unsigned()) {
        err = "_session.undo_seq must be an unsigned integer";
        return false;
    }
    Document next;
    next.max_undo = max_undo;
    next.max_journal = max_journal;
    if (!scene_from_json(j, next.scene)) {
        err = "session document scene did not parse";
        return false;
    }
    for (const char* key : {"undo", "redo"}) {
        SnapshotStack& stack = key[0] == 'u' ? next.undo : next.redo;
        for (const auto& snapshot : s[key]) {
            Scene trial;
            if (!snapshot.is_object() || !scene_from_json(snapshot, trial)) {
                err = std::string("_session.") + key +
                      " holds a snapshot that did not parse";
                return false;
            }
            stack.push_back(snapshot);
        }
    }
    for (const auto& entry : s["journal"]) {
        if (!entry.is_object()) {
            err = "_session.journal holds a non-object entry";
            return false;
        }
        next.journal.push_back(entry);
    }
    next.undo_seq = s["undo_seq"].get<uint64_t>();
    *this = std::move(next);
    return true;
}

bool save_document(const Document& doc, const std::string& path, std::string& err) {
    std::ofstream f(path);
    if (!f) {
        err = "cannot write " + path;
        return false;
    }
    // Streamed (#581): building the whole session as one DOM and
    // dumping it OOM-killed the engine on long sessions. The file
    // format is unchanged — scene JSON with a _session record —
    // written piece by piece, one snapshot at a time.
    std::string scene_dump = scene_to_json(doc.scene).dump();
    if (!scene_dump.empty() && scene_dump.back() == '}') scene_dump.pop_back();
    f << scene_dump << ",\"_session\":{\"version\":1,\"undo\":[";
    for (size_t i = 0; i < doc.undo.size(); ++i) {
        if (i) f << ',';
        f << doc.undo.at(i).dump();
    }
    f << "],\"redo\":[";
    for (size_t i = 0; i < doc.redo.size(); ++i) {
        if (i) f << ',';
        f << doc.redo.at(i).dump();
    }
    f << "],\"journal\":[";
    for (size_t i = 0; i < doc.journal.size(); ++i) {
        if (i) f << ',';
        f << doc.journal[i].dump();
    }
    f << "],\"undo_seq\":" << doc.undo_seq << "}}";
    if (!f) {
        err = "cannot write " + path;
        return false;
    }
    return true;
}

bool load_document(Document& doc, const std::string& path, std::string& err,
                   bool* session_restored) {
    if (session_restored) *session_restored = false;
    std::ifstream f(path);
    if (!f) {
        err = "cannot read " + path;
        return false;
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    nlohmann::json j;
    try {
        j = nlohmann::json::parse(ss.str());
    } catch (const std::exception& e) {
        err = e.what();
        return false;
    }
    if (j.is_object() && j.contains("_session")) {
        if (!doc.restore_session_json(j, err)) return false;
        if (session_restored) *session_restored = true;
        return true;
    }
    // A plain scene JSON (no session record) loads undoably into the
    // live session, as `open` always has — but validate first, so a
    // wrong file leaves the live scene and stacks exactly as they were.
    Scene trial;
    if (!scene_from_json(j, trial)) {
        err = "scene document did not parse";
        return false;
    }
    doc.push_undo();
    doc.scene = std::move(trial);
    return true;
}

/// Single funnel for every applied op, so early returns are journaled too.
/// One exception, beyond v3.0: the three collab read ops
/// (collab_presence, collab_log, collab_replay) read the journal
/// itself, so journaling them would move the journal head under
/// every actor who checks it and grow the log by being read. They
/// are not journaled; every other op is, read-only or not.
/// The logical tick (Family D) advances here: a mutating op pushes
/// exactly once (undo_seq), a read-only op never pushes, and a failed
/// op's entry is popped by the dispatch block — so a failed op never
/// advances the tick. The sequence (not the stack size) is the signal
/// because wrappers trim inner undo entries back to one; an
/// op that reports mutated=false in its data (a duplicate
/// idempotency key, an empty transaction) had its entry popped too,
/// so that flag is honoured as well. Branch bookkeeping records the
/// op on the checked-out branch for later merges.
OpResult apply_op(Document& doc, const nlohmann::json& op) {
    const uint64_t seq_before = doc.undo_seq;
    OpResult r = apply_op_impl(doc, op);
    const bool mutated =
        r.ok && doc.undo_seq > seq_before && r.data.value("mutated", true);
    if (mutated) doc.scene.protocol.tick += 1;
    protocol_note_applied(doc, op, mutated);
    const std::string kind =
        op.is_object() && op.contains("op") && op["op"].is_string()
            ? op["op"].get<std::string>()
            : std::string("");
    const bool journal_read = kind == "collab_presence" ||
                              kind == "collab_log" || kind == "collab_replay";
    if (doc.journal_suppress == 0 && !journal_read)
        doc.record(op, r, mutated);
    return r;
}

int ensure_default_camera(Scene& s) {
    if (s.active_camera >= 0 && s.active_camera < static_cast<int>(s.nodes.size())) return s.active_camera;
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i) {
        if (s.nodes[i].type == NodeType::Camera) {
            s.active_camera = i;
            return i;
        }
    }
    Node cam;
    cam.type = NodeType::Camera;
    cam.name = "Camera";
    cam.translation = {4.2f, 2.8f, 5.4f};
    cam.rotation_deg = {-22.0f, 38.0f, 0};
    cam.fov_deg = 50;
    s.active_camera = s.add_node(cam);
    return s.active_camera;
}

namespace {

/// Resolve a node reference, which may be an index or a name.
///
/// Accepting both matters for a non-visual agent: a name survives a graph edit
/// that renumbers everything, and an index is convenient for generated graphs. The
/// JSON type decides which is meant, so there is no ambiguity to explain.
int resolve_graph_node(const NodeGraph& g, const nlohmann::json& op) {
    if (!op.contains("node")) return -1;
    const auto& jn = op["node"];
    if (jn.is_number_integer()) {
        const int i = jn.get<int>();
        if (i < 0 || i >= static_cast<int>(g.nodes.size())) return -1;
        return i;
    }
    if (jn.is_string()) return g.find_node(jn.get<std::string>());
    return -1;
}

int resolve_shader_node(const ShaderGraph& g, const nlohmann::json& op) {
    if (!op.contains("node")) return -1;
    const auto& jn = op["node"];
    if (jn.is_number_integer()) {
        const int i = jn.get<int>();
        if (i < 0 || i >= static_cast<int>(g.nodes.size())) return -1;
        return i;
    }
    if (jn.is_string()) return g.find_node(jn.get<std::string>());
    return -1;
}

std::string shader_node_error(const ShaderGraph& g, const nlohmann::json& op) {
    if (!op.contains("node")) {
        return "no 'node' given. Pass an index or a node name.";
    }
    const auto& jn = op["node"];
    std::string names;
    for (const ShaderNode& n : g.nodes) {
        if (!names.empty()) names += ", ";
        names += n.name;
    }
    if (jn.is_number_integer()) {
        return "node index " + std::to_string(jn.get<int>()) + " is out of range. Nodes: " +
               names;
    }
    return "no node named '" + jn.get<std::string>() + "'. Nodes: " + names;
}

std::string graph_node_error(const NodeGraph& g, const nlohmann::json& op) {
    if (!op.contains("node")) {
        return "no 'node' given. Pass an index or a node name.";
    }
    const auto& jn = op["node"];
    std::string names;
    for (const GraphNode& n : g.nodes) {
        if (!names.empty()) names += ", ";
        names += n.name;
    }
    if (jn.is_number_integer()) {
        return "node index " + std::to_string(jn.get<int>()) + " is out of range. Nodes: " +
               names;
    }
    return "no node named '" + jn.get<std::string>() + "'. Nodes: " + names;
}

/// Declared type of one input socket of a node, from the node's static
/// signature — the registry for plain types, the op table for `op` nodes
/// (read from the node's `op` literal), the target graph's parameters for
/// `group` nodes. This is the declared type, not the type of the literal
/// currently stored there: graph_set stores whatever JSON type it is given,
/// so a mis-set socket's literal can be the wrong type, and a parameter
/// bound to it must follow the declaration, not the mistake. False when
/// the socket does not exist.
bool graph_declared_socket_type(const Scene& s, const GraphNode& n,
                                const std::string& socket, SockValue::Type& type) {
    if (n.type == "op") {
        if (socket == "op") {
            type = SockValue::Type::String;
            return true;
        }
        if (socket == "mesh") {
            type = SockValue::Type::Mesh;
            return true;
        }
        for (const SockIn& sk : n.inputs) {
            if (sk.name == "op" && sk.literal_set &&
                sk.literal.type == SockValue::Type::String) {
                for (const auto& sp : graph_op_inputs(sk.literal.s)) {
                    if (sp.first == socket) {
                        type = sp.second;
                        return true;
                    }
                }
            }
        }
        return false;
    }
    if (n.type == "group") {
        for (const auto& sp : graph_group_inputs(s.graphs, n.target_graph)) {
            if (sp.first == socket) {
                type = sp.second;
                return true;
            }
        }
        return false;
    }
    for (const auto& sp : graph_node_inputs(n.type)) {
        if (sp.first == socket) {
            type = sp.second;
            return true;
        }
    }
    return false;
}

const char* sock_type_name(SockValue::Type t) {
    switch (t) {
        case SockValue::Type::Float: return "float";
        case SockValue::Type::Int: return "int";
        case SockValue::Type::Vec3: return "vec3";
        case SockValue::Type::String: return "string";
        case SockValue::Type::Mesh: return "mesh";
    }
    return "value";
}

// --- NURBS ops (v2.0 P7 slice 2) -----------------------------------------
// A mesh node from a mesh: the solid_tessellate pattern (mesh +
// grey material + Mesh node, selected).
int add_mesh_node(Scene& s, Mesh mesh, const std::string& node_name) {
    mesh.name = node_name;
    s.meshes.push_back(std::move(mesh));
    const int mi = static_cast<int>(s.meshes.size()) - 1;
    const int mati = add_material(s, {0.72f, 0.73f, 0.76f});
    Node n;
    n.type = NodeType::Mesh;
    n.name = node_name;
    if (!n.name.empty()) n.name[0] = static_cast<char>(std::toupper(n.name[0]));
    n.mesh = mi;
    n.material = mati;
    const int ni = s.add_node(n);
    s.selection = ni;
    return ni;
}

/// Parse an array of [x, y, z] points. False with the reason when
/// the shape is wrong; a non-array or a short point is refused, not
/// padded.
bool parse_vec3_array(const nlohmann::json& j, std::vector<Vec3>& out, std::string& err) {
    if (!j.is_array()) {
        err = "expected an array of [x, y, z] points";
        return false;
    }
    for (const auto& p : j) {
        if (!p.is_array() || p.size() < 3 || !p[0].is_number() || !p[1].is_number() ||
            !p[2].is_number()) {
            err = "each control point must be [x, y, z] numbers";
            return false;
        }
        out.push_back({p[0].get<float>(), p[1].get<float>(), p[2].get<float>()});
    }
    return true;
}

/// Tessellate a NURBS surface into a solid (when the caps close it)
/// and a mesh node. The surface itself is already stored by the
/// caller, so a failed solid never loses the surface; false with
/// the reason when the solid build fails.
bool nurbs_surface_to_solid_and_node(Scene& s, const NurbsSurface& surf, bool cap_v0,
                                     Vec3 cap_v0_center, bool cap_v1, Vec3 cap_v1_center,
                                     bool cap_u0, Vec3 cap_u0_center, bool cap_u1,
                                     Vec3 cap_u1_center, const std::string& solid_name,
                                     const std::string& node_name, int nu, int nv,
                                     double& volume_out, int& triangles_out,
                                     std::string& err) {
    Solid solid;
    Mesh capped;
    if (!nurbs_surface_to_solid(surf, nu, nv, cap_v0, cap_v0_center, cap_v1, cap_v1_center,
                                cap_u0, cap_u0_center, cap_u1, cap_u1_center, solid, capped,
                                err))
        return false;
    solid.name = solid_name;
    const SolidStats st = solid_stats(solid);
    s.solids.push_back(std::move(solid));
    const int ni = add_mesh_node(s, capped, node_name);
    volume_out = st.volume;
    triangles_out = static_cast<int>(mesh_stats(s.meshes[s.nodes[ni].mesh]).faces);
    return true;
}

std::string fmt_vec3(Vec3 v) {
    return "(" + std::to_string(v.x) + ", " + std::to_string(v.y) + ", " +
           std::to_string(v.z) + ")";
}

/// Full sketch report: geometry with solved parameters,
/// constraints with their current residual, and the last solve's
/// status. Shared by sketch_solve and sketch_report.
nlohmann::json sketch_report_json(const Sketch& sk) {
    nlohmann::json j = nlohmann::json::object();
    j["name"] = sk.name;
    j["status"] = sk.status;
    j["max_residual"] = sk.max_residual;
    j["dof"] = sk.dof;
    j["free_vars"] = sk.free_vars;
    j["worst_constraint"] = sk.worst_constraint;
    j["solve_iterations"] = sk.solve_iterations;
    j["geoms"] = nlohmann::json::array();
    for (size_t i = 0; i < sk.geoms.size(); ++i) {
        const SketchGeom& g = sk.geoms[i];
        j["geoms"].push_back({{"index", static_cast<int>(i)},
                              {"kind", sketch_geom_kind_name(g.kind)},
                              {"params", g.p}});
    }
    std::vector<double> r;
    std::vector<std::pair<int, int>> spans;
    std::string rerr;
    const std::vector<double> x = sketch_params(sk);
    const bool have_r = sketch_residuals(sk, x, r, spans, rerr);
    j["constraints"] = nlohmann::json::array();
    for (size_t i = 0; i < sk.constraints.size(); ++i) {
        const SketchConstraint& c = sk.constraints[i];
        double residual = -1;
        if (have_r) {
            residual = 0;
            for (int k = spans[i].first; k < spans[i].second; ++k)
                residual = std::max(residual, std::fabs(r[static_cast<size_t>(k)]));
        }
        j["constraints"].push_back(
            {{"index", static_cast<int>(i)},
             {"type", sketch_constraint_kind_name(c.kind)},
             {"a", {c.a.geom, c.a.part}},
             {"b", {c.b.geom, c.b.part}},
             {"value", c.value},
             {"at", {c.at.x, c.at.y}},
             {"residual", residual}});
    }
    return j;
}

/// The mesh a modifier op addresses. `target` names a node, `mesh` names
/// a mesh directly, otherwise the selected mesh. `name` is deliberately
/// NOT read here: in modifier ops it names the modifier, not the node,
/// and resolve_node would misread it.
Mesh* resolve_modifier_mesh(Scene& s, const nlohmann::json& op, std::string& err) {
    if (op.contains("target") && op["target"].is_string()) {
        std::string want = op["target"].get<std::string>();
        int i = s.find_node(want);
        if (i < 0) { err = "modifier: no node '" + want + "'"; return nullptr; }
        int mi = s.nodes[static_cast<size_t>(i)].mesh;
        if (mi < 0 || mi >= int(s.meshes.size())) {
            err = "modifier: node '" + want + "' has no mesh";
            return nullptr;
        }
        return &s.meshes[static_cast<size_t>(mi)];
    }
    if (op.contains("mesh") && op["mesh"].is_string()) {
        std::string want = op["mesh"].get<std::string>();
        for (auto& m : s.meshes)
            if (m.name == want) return &m;
        err = "modifier: no mesh '" + want + "'";
        return nullptr;
    }
    Mesh* mesh = s.selected_mesh();
    if (!mesh) err = "modifier: no mesh selected (pass 'target' to name a node)";
    return mesh;
}

/// UV quality as a JSON object, shared by uv_unwrap and uv_report so the
/// two ops can never disagree about what a chart measured.
nlohmann::json uv_chart_json(const UvChartMetrics& cm) {
    return {{"chart", cm.chart},
            {"triangles", cm.triangles},
            {"verts", cm.verts},
            {"rms_log_stretch", cm.rms_log_stretch},
            {"max_log_stretch", cm.max_log_stretch},
            {"mean_conformal", cm.mean_conformal},
            {"max_conformal", cm.max_conformal},
            {"flipped", cm.flipped},
            {"degenerate_uv", cm.degenerate_uv},
            {"overlap_fraction", cm.overlap_fraction},
            {"uv_area", cm.uv_area}};
}

nlohmann::json uv_quality_json(const UvQuality& q) {
    nlohmann::json charts = nlohmann::json::array();
    for (const UvChartMetrics& cm : q.charts) charts.push_back(uv_chart_json(cm));
    return {{"charts", charts},
            {"triangles", q.triangles},
            {"flipped", q.flipped},
            {"degenerate_uv", q.degenerate_uv},
            {"mean_rms_log_stretch", q.mean_rms_log_stretch},
            {"mean_conformal", q.mean_conformal},
            {"overlap_fraction", q.overlap_fraction}};
}

/// Index of the modifier `name` (or `index`) names in the stack. -1 with
/// the reason when it is not there, so a typo fails instead of moving,
/// removing or applying the wrong modifier.
int find_modifier_index(const Mesh& m, const nlohmann::json& op, std::string& err) {
    if (op.contains("name") && op["name"].is_string()) {
        std::string want = op["name"].get<std::string>();
        for (size_t i = 0; i < m.modifiers.size(); ++i)
            if (m.modifiers[i].name == want) return int(i);
        err = "no modifier '" + want + "' on mesh '" + m.name + "'";
        return -1;
    }
    if (op.contains("index") && op["index"].is_number()) {
        int i = int(op["index"].get<float>());
        if (i < 0 || i >= int(m.modifiers.size())) {
            err = "modifier index " + std::to_string(i) + " out of range (stack has " +
                  std::to_string(m.modifiers.size()) + ")";
            return -1;
        }
        return i;
    }
    err = "supply the modifier as 'name' or 'index'";
    return -1;
}

/// Stack state for an op result, so a caller can check what the stack
/// holds without a separate describe call.
nlohmann::json modifier_stack_data(const Mesh& m) {
    nlohmann::json d = nlohmann::json::object();
    d["mesh"] = m.name;
    d["modifiers"] = modifiers_to_json(m.modifiers);
    return d;
}

/// A fresh stack name for a modifier of `type` on `m`: "Mirror",
/// "Mirror_2", ... — unique within the stack, so find-by-name stays
/// unambiguous.
std::string unique_modifier_name(const Mesh& m, ModifierType type) {
    std::string base;
    switch (type) {
        case ModifierType::Mirror: base = "Mirror"; break;
        case ModifierType::Array: base = "Array"; break;
        case ModifierType::Bevel: base = "Bevel"; break;
    }
    auto taken = [&](const std::string& n) {
        for (const auto& mod : m.modifiers)
            if (mod.name == n) return true;
        return false;
    };
    if (!taken(base)) return base;
    for (int k = 2;; ++k) {
        std::string cand = base + "_" + std::to_string(k);
        if (!taken(cand)) return cand;
    }
}


// --- Physics ops (v4.0 P12) ----------------------------------------------
// Spec parsing shared by the five physics ops. Every field is
// type-checked: a wrong-typed value is a named refusal, never a
// silent default, because a simulation run on guessed parameters
// produces confident wrong motion.

bool phys_num(const nlohmann::json& j, const char* k, double d, double& out,
              std::string& err) {
    out = d;
    if (!j.contains(k)) return true;
    if (!j[k].is_number()) {
        err = std::string("'") + k + "' must be a number";
        return false;
    }
    out = j[k].get<double>();
    return std::isfinite(out);
}

bool phys_vec3(const nlohmann::json& j, const char* k, DVec3 d, DVec3& out,
               std::string& err) {
    out = d;
    if (!j.contains(k)) return true;
    const auto& v = j[k];
    if (!v.is_array() || v.size() != 3 || !v[0].is_number() ||
        !v[1].is_number() || !v[2].is_number()) {
        err = std::string("'") + k + "' must be [x, y, z] numbers";
        return false;
    }
    out = {v[0].get<double>(), v[1].get<double>(), v[2].get<double>()};
    return true;
}

bool phys_bool(const nlohmann::json& j, const char* k, bool d, bool& out,
               std::string& err) {
    out = d;
    if (!j.contains(k)) return true;
    if (!j[k].is_boolean()) {
        err = std::string("'") + k + "' must be true or false";
        return false;
    }
    out = j[k].get<bool>();
    return true;
}

nlohmann::json dvec3_arr(DVec3 v) {
    return nlohmann::json::array({v.x, v.y, v.z});
}

bool parse_force_fields(const nlohmann::json& op,
                        std::vector<ForceField>& out, std::string& err) {
    if (!op.contains("fields")) return true;
    if (!op["fields"].is_array()) {
        err = "'fields' must be an array of force field objects";
        return false;
    }
    for (const auto& jf : op["fields"]) {
        if (!jf.is_object()) {
            err = "every force field must be an object";
            return false;
        }
        ForceField f;
        f.kind = lower_copy(require_str(jf, "kind", "gravity"));
        if (!phys_vec3(jf, "vector", f.vector, f.vector, err) ||
            !phys_vec3(jf, "center", f.center, f.center, err) ||
            !phys_vec3(jf, "axis", f.axis, f.axis, err) ||
            !phys_num(jf, "strength", f.strength, f.strength, err) ||
            !phys_num(jf, "radius", f.radius, f.radius, err))
            return false;
        if (!force_field_validate(f, err)) return false;
        out.push_back(f);
    }
    return true;
}

bool parse_phys_planes(const nlohmann::json& op,
                       std::vector<PhysPlane>& out, std::string& err) {
    if (!op.contains("planes")) return true;
    if (!op["planes"].is_array()) {
        err = "'planes' must be an array of plane objects";
        return false;
    }
    for (const auto& jp : op["planes"]) {
        if (!jp.is_object()) {
            err = "every plane must be an object";
            return false;
        }
        PhysPlane p;
        if (!phys_vec3(jp, "normal", p.normal, p.normal, err) ||
            !phys_num(jp, "offset", p.offset, p.offset, err) ||
            !phys_num(jp, "restitution", p.restitution, p.restitution,
                      err) ||
            !phys_num(jp, "friction", p.friction, p.friction, err))
            return false;
        out.push_back(p);
    }
    return true;
}

bool parse_colliders(const nlohmann::json& op,
                     std::vector<PhysCollider>& out, std::string& err) {
    if (!op.contains("colliders")) return true;
    if (!op["colliders"].is_array()) {
        err = "'colliders' must be an array of collider objects";
        return false;
    }
    for (const auto& jc : op["colliders"]) {
        if (!jc.is_object()) {
            err = "every collider must be an object";
            return false;
        }
        PhysCollider c;
        c.kind = lower_copy(require_str(jc, "kind", "plane"));
        if (!phys_vec3(jc, "normal", c.normal, c.normal, err) ||
            !phys_vec3(jc, "center", c.center, c.center, err) ||
            !phys_num(jc, "offset", c.offset, c.offset, err) ||
            !phys_num(jc, "radius", c.radius, c.radius, err) ||
            !phys_num(jc, "friction", c.friction, c.friction, err))
            return false;
        out.push_back(c);
    }
    return true;
}

bool parse_pins(const nlohmann::json& op, std::vector<int>& out,
                std::string& err) {
    if (!op.contains("pins")) return true;
    if (!op["pins"].is_array()) {
        err = "'pins' must be an array of particle indices";
        return false;
    }
    for (const auto& jp : op["pins"]) {
        if (!jp.is_number_integer()) {
            err = "'pins' entries must be integer indices";
            return false;
        }
        out.push_back(jp.get<int>());
    }
    return true;
}

/// Bake sampled vertex positions into a mesh node: base positions
/// are the first sample, each later sample is a shape key, and a
/// Weights clip steps the weights so glTF plays the simulation as
/// morph targets. Returns false with the reason on a name clash.
bool bake_vertex_samples(Scene& s, const std::string& node_name,
                         const std::string& clip_name, double fps,
                         int sample_every, double dt,
                         const std::vector<std::vector<DVec3>>& samples,
                         const std::vector<int>& sample_steps,
                         const std::vector<std::vector<uint32_t>>& faces,
                         bool smooth, std::string& err) {
    if (samples.size() < 2) {
        err = "bake needs at least two samples (lower sample_every)";
        return false;
    }
    if (s.find_node(node_name) >= 0) {
        err = "a node named '" + node_name + "' exists";
        return false;
    }
    if (!clip_name.empty() && s.clip_named(clip_name)) {
        err = "a clip named '" + clip_name + "' exists";
        return false;
    }
    Mesh mesh;
    for (const DVec3& p : samples[0]) mesh.positions.push_back(p.to_vec3());
    for (const auto& f : faces) {
        Face face;
        face.v = f;
        mesh.faces.push_back(std::move(face));
    }
    mesh.smooth = smooth;
    for (size_t k = 1; k < samples.size(); ++k) {
        ShapeKey shape;
        shape.name = "frame_" + std::to_string(sample_steps[k]);
        shape.value = 0.0f;
        for (size_t i = 0; i < samples[k].size(); ++i)
            shape.delta.push_back((samples[k][i] - samples[0][i]).to_vec3());
        mesh.shapes.push_back(std::move(shape));
    }
    mesh_sync_render(mesh);
    const int ni = add_mesh_node(s, std::move(mesh), node_name);
    const std::string actual_node = s.nodes[static_cast<size_t>(ni)].name;
    if (!clip_name.empty()) {
        Clip clip;
        clip.name = clip_name;
        clip.fps = static_cast<float>(fps);
        Track track;
        track.node = actual_node;
        track.channel = Channel::Weights;
        const int shape_count = static_cast<int>(samples.size()) - 1;
        for (size_t k = 0; k < samples.size(); ++k) {
            Keyframe key;
            key.frame = 1 + static_cast<int>(std::llround(
                                sample_steps[k] * dt * fps));
            key.interp = Interp::Linear;
            key.weights.assign(static_cast<size_t>(shape_count), 0.0f);
            if (k > 0) key.weights[k - 1] = 1.0f;
            track.keys.push_back(std::move(key));
        }
        (void)sample_every;
        clip.tracks.push_back(std::move(track));
        clip.sort_keys();
        s.clips.push_back(std::move(clip));
    }
    return true;
}


}  // namespace

OpResult apply_op_impl(Document& doc, const nlohmann::json& op) {
    if (!op.is_object() || !op.contains("op") || !op["op"].is_string())
        return fail("op object requires 'op' (a string op name)");
    std::string kind = op["op"].get<std::string>();
    Scene& s = doc.scene;

    if (kind == "new") {
        doc.reset();
        return ok("new scene");
    }
    if (kind == "undo") return doc.undo_once() ? ok("undo") : fail("nothing to undo");
    if (kind == "redo") return doc.redo_once() ? ok("redo") : fail("nothing to redo");

    bool mutates = kind != "select" && kind != "select_faces" && kind != "select_edges" &&
                   kind != "select_edge_loop" && kind != "select_edge_ring" && kind != "select_verts" &&
                   kind != "grow" && kind != "invert" && kind != "linked" && kind != "select_more" &&
                   kind != "mode" && kind != "list" && kind != "info" && kind != "describe" &&
                   kind != "sketch_report" && kind != "modifier_eval" &&
                   kind != "uv_report" && kind != "render_pathtrace" &&
                   kind != "render_compose" && kind != "render_denoise" &&
                   // P13 slice 1 — Family A read-only intent ops. The
                   // four state-storing ops (intent_compile,
                   // intent_multimodal, intent_to_tests, intent_style_lock)
                   // are NOT listed here: they mutate Scene::intent.
                   kind != "intent_clarify" && kind != "intent_conformance" &&
                   kind != "intent_deviate" && kind != "intent_infer_params" &&
                   kind != "intent_negatives" && kind != "intent_spec_diff" &&
                   kind != "intent_from_doc" && kind != "intent_completeness" &&
                   kind != "intent_assumptions" && kind != "intent_decompose" &&
                   kind != "intent_expand_set" && kind != "intent_ambiguity_report" &&
                   kind != "p13_list" && kind != "p13_status";
    // P13 slice 2 — Family B read-only verify ops. verify_render_critique
    // is NOT listed here: it applies corrections to the live scene, so
    // it mutates and pushes undo like any other mutating op.
    // verify_evidence and verify_contact_sheet write files but change
    // nothing in the scene, so they are read-only here.
    mutates = mutates &&
              kind != "verify_silhouette" && kind != "verify_proportion" &&
              kind != "verify_conform" && kind != "verify_multi_view" &&
              kind != "verify_topology_health" && kind != "verify_repair_plan" &&
              kind != "verify_adversarial" && kind != "verify_confidence" &&
              kind != "verify_uncertainty" && kind != "verify_hallucination_guard" &&
              kind != "verify_convergence" && kind != "verify_contact_sheet" &&
              kind != "verify_material_critique" && kind != "verify_render_classify" &&
              kind != "verify_oracle_synth" && kind != "verify_evidence" &&
              kind != "verify_self_diff" && kind != "verify_regression_gate" &&
              kind != "verify_spec_oracle_run";
    // P13 slice 3 — Family C read-only prov ops. The seven
    // conditionally-mutating prov ops (prov_seed, prov_recipe,
    // prov_stamp, prov_change_journal, prov_tamper_detect,
    // prov_braid_commit, prov_honest_origin) are NOT listed here:
    // whether they mutate depends on the op's own parameters, which
    // the adjustment below reads.
    mutates = mutates &&
              kind != "prov_replay" && kind != "prov_environment" &&
              kind != "prov_rng_isolation" && kind != "prov_determinism_check" &&
              kind != "prov_cross_machine" && kind != "prov_vertex_lineage" &&
              kind != "prov_scene_graph_lineage" && kind != "prov_rebuild_verify" &&
              kind != "prov_lineage_through_edit" && kind != "prov_semantic_diff" &&
              kind != "prov_intent_diff" && kind != "prov_recipe_portable" &&
              kind != "prov_recipe_minimize";
    // P13 slice 4 — Family D read-only proto ops. The storing proto
    // ops (transaction, idempotency, readonly, fork, lock, lease,
    // checkpoint, job, namespace, plan_apply, partial_failure,
    // dep_resolve) are NOT listed here: whether they mutate depends
    // on the op's own action, which the adjustment below reads.
    mutates = mutates &&
              kind != "proto_schema" && kind != "proto_capabilities" &&
              kind != "proto_gap" && kind != "proto_dry_run" &&
              kind != "proto_preconditions" && kind != "proto_postconditions" &&
              kind != "proto_invariants" && kind != "proto_cost_estimate" &&
              kind != "proto_constraint_solve" && kind != "proto_parallel_partition" &&
              kind != "proto_stream" && kind != "proto_error_taxonomy" &&
              kind != "proto_self_describing_error" && kind != "proto_status" &&
              kind != "proto_opset_version" && kind != "proto_cost_benefit";
    // P13 slice 5 — Family E read-only gen ops. The always-storing
    // gen ops (population, family, style_transfer, set_coherence,
    // gap_drive, retry_strategy, learn_prompt, negative_prompt) are
    // NOT listed here, and neither are the conditional ones
    // (seed_search, budget_first, diversity, coverage, quarantine,
    // category_templates, weight_schedule, curriculum,
    // reference_lock): whether they mutate depends on the op's own
    // parameters, which the adjustment below reads.
    mutates = mutates &&
              kind != "gen_novelty" && kind != "gen_cluster_prompts" &&
              kind != "gen_batch_scoring";
    // P13 slice 6 — Family F gate ops. All twenty are read-only:
    // the gate measures and names the fix, it never applies one.
    mutates = mutates &&
              kind != "gate_validate" && kind != "gate_budget" &&
              kind != "gate_report" && kind != "gate_preflight" &&
              kind != "gate_import_sim" && kind != "gate_perf_predict" &&
              kind != "gate_texture_budget" && kind != "gate_shader_variants" &&
              kind != "gate_lod_chain" && kind != "gate_collision_proxy" &&
              kind != "gate_material_count" && kind != "gate_uv_overlap" &&
              kind != "gate_texel_density" && kind != "gate_normal_strength" &&
              kind != "gate_nonmanifold" && kind != "gate_degenerate" &&
              kind != "gate_scale_consistency" && kind != "gate_naming" &&
              kind != "gate_interpenetration" && kind != "gate_fixable";
    // P13 slice 7 — Family G read-only geo ops. The seven mutating
    // geo ops (canonicalize, silhouette_decimate, lod_autorepair,
    // symmetry_repair, pack_feedback, retopo_agent, and
    // budget_allocate with "apply") are NOT listed here: they change
    // the scene and push undo like any other mutating op.
    mutates = mutates &&
              kind != "geo_explain" && kind != "geo_defect_survey" &&
              kind != "geo_mesh_diff" && kind != "geo_curvature_budget" &&
              kind != "geo_poly_attribution" && kind != "geo_cost_per_pixel" &&
              kind != "geo_symmetry_detect" && kind != "geo_anomaly" &&
              kind != "geo_health_score" && kind != "geo_detail_allocate" &&
              kind != "geo_engine_breakage" && kind != "geo_rig_from_image" &&
              kind != "geo_complexity_map";
    // P13 slice 8 — Family H read-only interop ops. The mutating
    // interop ops (unit_normalize, retarget_foot, axis_convert,
    // bake_transforms, fbx_read) are NOT listed here. step and usd
    // are conditional: they mutate only when action is "read" (a
    // write touches no scene state, like verify_evidence).
    mutates = mutates &&
              kind != "interop_intent_preserving" && kind != "interop_lossy_predict" &&
              kind != "interop_auto_format" && kind != "interop_multi_target" &&
              kind != "interop_roundtrip_gate" && kind != "interop_extension_aware" &&
              kind != "interop_material_intent" && kind != "interop_rig_map_infer" &&
              kind != "interop_fbx_write" && kind != "interop_compat_report";
    // Family H conditional mutation: step/usd/alembic read appends to
    // the scene, step/usd/alembic write does not. P3 stl/ply are the
    // same: read appends, write touches no scene state.
    if (kind == "interop_step" || kind == "interop_usd" || kind == "interop_alembic" ||
        kind == "interop_stl" || kind == "interop_ply")
        mutates = op.value("action", std::string("write")) == "read";
    // P13 slice 9 — Family I read-only rigi ops. The mutating rigi
    // ops (from_proportions, family, digitigrade, facial, control_rig,
    // retarget, ground_align, fk_ik_blend, weight_norm, mocap_import,
    // motion_blend, procedural_gait, motion_plan) are NOT listed here.
    // foot_slide and pole_vector are conditional: they mutate only
    // with "apply": true.
    mutates = mutates &&
              kind != "rig_map_infer" && kind != "rig_validate" &&
              kind != "rig_solve_report";
    if (kind == "rig_foot_slide" || kind == "rig_pole_vector")
        mutates = op.contains("apply") && op["apply"].is_boolean() && op["apply"].get<bool>();
    // v4.0 P5 — shader graph and PBR compliance. shader_eval,
    // shader_report and pbr_check read only; shader_apply writes the
    // evaluated material onto the target node, so it mutates.
    mutates = mutates && kind != "shader_eval" && kind != "shader_report" &&
              kind != "pbr_check";
    // v4.0 P6 — animation reports read only; curve_edit, driver
    // add/remove/eval, NLA add/remove/set, anim_bake and motion_path
    // store or move nodes, so they mutate.
    mutates = mutates && kind != "ease_eval" && kind != "curve_report" &&
              kind != "driver_report" && kind != "nla_report";
    // v4.0 P8 — field/density/report/measure read only; text,
    // metaball create/add/polygonize, cloud create and curve_mesh
    // store scene state or add nodes, so they mutate.
    mutates = mutates && kind != "metaball_field" &&
              kind != "cloud_density" && kind != "cloud_report" &&
              kind != "curve_measure";
    // v4.0 P12 — physics_field reads only; the simulations are pure
    // functions of their spec and mutate only when they bake a clip
    // or write a node / apply a final state into the scene.
    if (kind == "physics_field") {
        mutates = false;
    } else if (kind == "physics_rigid" || kind == "physics_cloth" ||
               kind == "physics_soft" || kind == "physics_particles") {
        mutates = op.contains("bake_clip") || op.contains("node") ||
                  (op.contains("apply") && op["apply"].is_boolean() &&
                   op["apply"].get<bool>());
    }
    // P13 slice 10 — Family J mem20 substrate integration. A mem op
    // pushes undo only when it stores state in Scene::mem or writes
    // meshes to the live scene. The read-only actions are named per
    // op below; everything else stores or mutates. File exports
    // (failure log, release bundle) touch no scene state.
    if (kind == "mem_toolchest") {
        mutates = op.value("action", std::string("status")) == "register";
    } else if (kind == "mem_catalog") {
        const std::string action = op.value("action", std::string("list"));
        mutates = action == "add" || action == "remove";
    } else if (kind == "mem_braid") {
        mutates = op.value("action", std::string("list")) == "commit";
    } else if (kind == "mem_skill_capture") {
        const std::string action = op.value("action", std::string("list"));
        mutates = action == "capture" || action == "run";
    } else if (kind == "mem_crew_fanout") {
        mutates = op.value("action", std::string("run")) == "run";
    } else if (kind == "mem_task_split") {
        mutates = op.value("action", std::string("split")) == "split";
    } else if (kind == "mem_cross_tool") {
        mutates = true;
    } else if (kind == "mem_fallback_label") {
        mutates = op.value("action", std::string("list")) == "add";
    } else if (kind == "mem_roadmap_report") {
        mutates = false;
    } else if (kind == "mem_confidence_handoff") {
        mutates = op.value("action", std::string("list")) == "send";
    } else if (kind == "mem_capability_advertise") {
        mutates = true;
    } else if (kind == "mem_failure_log") {
        mutates = op.value("action", std::string("list")) == "log";
    } else if (kind == "mem_recipe_share") {
        const std::string action = op.value("action", std::string("list"));
        // fetch bumps the recipe's use count, which is scene state.
        mutates = action == "share" || action == "fetch";
    } else if (kind == "mem_dedup") {
        mutates = op.value("action", std::string("report")) == "mark";
    } else if (kind == "mem_request_queue") {
        const std::string action = op.value("action", std::string("list"));
        mutates = action == "submit" || action == "claim" || action == "fulfil" ||
                  action == "refuse";
    } else if (kind == "mem_request_protocol") {
        mutates = false;
    } else if (kind == "mem_quota") {
        const std::string action = op.value("action", std::string("get"));
        mutates = action == "set" || action == "consume";
    } else if (kind == "mem_lifecycle") {
        mutates = op.value("action", std::string("list")) == "transition";
    } else if (kind == "mem_release_bundle") {
        mutates = op.value("action", std::string("list")) == "create";
    } else if (kind == "mem_trump") {
        mutates = op.value("action", std::string("list")) == "decide";
    }
    // P13 slice 11 — Family K MSPaint floor. ux_prompt_to_asset
    // always mutates (it builds); ux_canvas_markers mutates except
    // on list; ux_explain_undo performs the undo itself and must
    // NOT push an undo entry first (like the `undo` op, it is
    // read-only here so the stack it reads is the real one); the
    // rest only read, measure, or set the selection like `select`.
    if (kind == "ux_single_canvas") {
        mutates = false;
    } else if (kind == "ux_plain_errors") {
        mutates = false;
    } else if (kind == "ux_prompt_to_asset") {
        mutates = true;
    } else if (kind == "ux_nl_select") {
        mutates = false;
    } else if (kind == "ux_progressive") {
        mutates = false;
    } else if (kind == "ux_assumption_prompt") {
        mutates = false;
    } else if (kind == "ux_explain_undo") {
        mutates = false;
    } else if (kind == "ux_canvas_markers") {
        mutates = op.value("action", std::string("list")) != "list";
    } else if (kind == "ux_plain_diff") {
        mutates = false;
    } else if (kind == "ux_plain_confidence") {
        mutates = false;
    }
    // P13 slice 12 — Family L generative pipeline layer. A genpipe
    // op pushes undo only when it stores state in Scene::genpipe or
    // writes meshes to the live scene. File exports (GP buffer,
    // video, keyframe sheet, review report) touch no scene state.
    // gen_video_to_4d adds the hull mesh, so it always mutates.
    if (kind == "gen_provider_registry") {
        const std::string action = op.value("action", std::string("list"));
        mutates = action == "register" || action == "remove";
    } else if (kind == "gen_hardware_preflight") {
        mutates = false;
    } else if (kind == "gen_licence_gate") {
        mutates = false;
    } else if (kind == "gen_checkout_provenance") {
        mutates = op.value("action", std::string("list")) == "record";
    } else if (kind == "gen_revision_pin") {
        mutates = op.value("action", std::string("list")) == "pin";
    } else if (kind == "gen_worker_dispatch") {
        const std::string action = op.value("action", std::string("list"));
        mutates = action != "list" && action != "get";
    } else if (kind == "gen_capability_route") {
        mutates = false;
    } else if (kind == "gen_cost_estimate") {
        mutates = false;
    } else if (kind == "gen_weight_prefetch") {
        mutates = true;
    } else if (kind == "gen_pipeline_graph") {
        mutates = op.value("action", std::string("list")) == "declare" ||
                  op.value("action", std::string("list")) == "run";
    } else if (kind == "gen_stage_lineage") {
        mutates = op.value("action", std::string("list")) == "record";
    } else if (kind == "gen_cross_modal_verify") {
        mutates = false;
    } else if (kind == "gen_degradation_report") {
        mutates = false;
    } else if (kind == "gen_fallback_chain") {
        mutates = false;
    } else if (kind == "gen_plan_dryrun") {
        mutates = false;
    } else if (kind == "gen_gpu_budget") {
        const std::string action = op.value("action", std::string("get"));
        mutates = action == "set" || action == "consume";
    } else if (kind == "gen_batch_shard") {
        mutates = op.value("action", std::string("split")) == "split";
    } else if (kind == "gen_quarantine_class") {
        mutates = op.value("action", std::string("list")) == "add";
    } else if (kind == "gen_cross_host_replay") {
        mutates = op.value("action", std::string("list")) == "record";
    } else if (kind == "gen_weight_verify") {
        mutates = false;
    } else if (kind == "gen_latent_roundtrip") {
        mutates = false;
    } else if (kind == "gen_seed_derive") {
        mutates = false;
    } else if (kind == "gen_negative_report") {
        mutates = false;
    } else if (kind == "gen_multiview_consistency") {
        mutates = false;
    } else if (kind == "gen_camera_path") {
        const std::string action = op.value("action", std::string("list"));
        mutates = action == "create" || action == "orbit";
    } else if (kind == "gen_gp_buffer") {
        mutates = false;
    } else if (kind == "gen_novelview_video") {
        mutates = false;
    } else if (kind == "gen_interp_validate") {
        mutates = false;
    } else if (kind == "gen_video_to_4d") {
        mutates = true;
    } else if (kind == "gen_unified_raster") {
        mutates = false;
    } else if (kind == "gen_keyframe_sheet") {
        mutates = false;
    } else if (kind == "gen_video_gate") {
        mutates = false;
    } else if (kind == "gen_av_sync_verify") {
        mutates = false;
    } else if (kind == "gen_temporal_score") {
        mutates = false;
    } else if (kind == "gen_flicker_detect") {
        mutates = false;
    } else if (kind == "gen_geometry_video_roundtrip") {
        mutates = false;
    } else if (kind == "gen_prompt_route") {
        mutates = false;
    } else if (kind == "gen_auto_escalate") {
        mutates = true;  // escalate is the only action; a failure pops the entry
    } else if (kind == "gen_confidence_propagate") {
        const std::string action = op.value("action", std::string("list"));
        mutates = action == "record" || action == "propagate";
    } else if (kind == "gen_prompt_cache") {
        mutates = op.value("action", std::string("list")) == "put" ||
                  op.value("action", std::string("list")) == "get";
    } else if (kind == "gen_review_report") {
        const std::string action = op.value("action", std::string("list"));
        mutates = action == "create";
    } else if (kind == "gen_stage_contract") {
        mutates = op.value("action", std::string("list")) == "declare";
    } else if (kind == "gen_repro_bundle") {
        mutates = op.value("action", std::string("list")) == "create";
    } else if (kind == "gen_neural_status") {
        mutates = false;
    } else if (kind == "gen_neural_generate") {
        mutates = true;  // stores job/provenance/lineage records
    }
    // P17 slice 1 — the brief-to-catalogue factory loop. A factory
    // op pushes undo only when it stores state in Scene::factory or
    // writes meshes to the live scene. factory_run, factory_video
    // and factory_neural apply inner ops; they trim the inner undo
    // entries themselves, so one factory op is one undo step.
    // P17 slice 2 — factory_retry and factory_batch run requests,
    // factory_gametest stores a game-test result and updates
    // kilnz_ground, factory_shot writes the shot-plan file and
    // stores the shot record: all four mutate.
    // P14 sequencer + motion tracking: seq_config/add/remove store
    // timeline state; seq_report/seq_render/track_validate read
    // (seq_render writes files only); track_points mutates only
    // with 'store', track_camera only with 'bake_clip'.
    if (kind == "seq_config" || kind == "seq_add" || kind == "seq_remove") {
        mutates = true;
    } else if (kind == "seq_report" || kind == "seq_render" ||
               kind == "track_validate") {
        mutates = false;
    } else if (kind == "track_points") {
        mutates = op.contains("store") && op["store"].is_string() &&
                  !op["store"].get<std::string>().empty();
    } else if (kind == "track_camera") {
        mutates = op.contains("bake_clip") && op["bake_clip"].is_string() &&
                  !op["bake_clip"].get<std::string>().empty();
    }
    // P15 FreeCAD tail: draft_create/add, robot_create and
    // bim_element store state (bim also writes a mesh node); the
    // rest read or write files only.
    if (kind == "draft_create" || kind == "draft_add" ||
        kind == "robot_create" || kind == "bim_element") {
        mutates = true;
    } else if (kind == "draft_report" || kind == "draft_export" ||
               kind == "cam_toolpath" || kind == "robot_fk" ||
               kind == "robot_ik" || kind == "bim_report" ||
               kind == "inspect_deviation" || kind == "measure_query") {
        mutates = false;
    }
    // Beyond v3.0 collaborative modelling: join/leave store
    // presence, submit/undo change the scene (a refused submit or
    // undo writes nothing, so the dispatch block pops its undo
    // entry); presence/log/replay read only.
    if (kind == "collab_join" || kind == "collab_leave" ||
        kind == "collab_submit" || kind == "collab_undo") {
        mutates = true;
    } else if (kind == "collab_presence" || kind == "collab_log" ||
               kind == "collab_replay") {
        mutates = false;
    }
    // Beyond v3.0 asset marketplace: list/acquire/delist change
    // marketplace state (a refused acquire or delist writes
    // nothing, so the dispatch block pops its undo entry);
    // search/listing/verify/ledger read only.
    if (kind == "market_list" || kind == "market_acquire" ||
        kind == "market_delist") {
        mutates = true;
    } else if (kind == "market_search" || kind == "market_listing" ||
               kind == "market_verify" || kind == "market_ledger") {
        mutates = false;
    }
    // Beyond v3.0 manufacture-grade solid kernel (v4.0 slice 12):
    // the manufacture check reads only.
    if (kind == "solid_manufacture_check") {
        mutates = false;
    }
    if (kind == "factory_submit" || kind == "factory_run" || kind == "factory_video" ||
        kind == "factory_neural" || kind == "factory_cancel" || kind == "factory_retry" ||
        kind == "factory_gametest" || kind == "factory_batch" || kind == "factory_shot") {
        mutates = true;
    } else if (kind == "factory_queue" || kind == "factory_status" || kind == "factory_ground" ||
               kind == "factory_cost" || kind == "factory_report") {
        mutates = false;
    }
    // Family E conditional mutation: a gen op pushes undo only when
    // it stores state or writes the scene. A storing op that fails
    // writes nothing, so the dispatch block pops its undo entry.
    if (kind == "gen_seed_search" || kind == "gen_budget_first") {
        mutates = (op.contains("apply") && op["apply"].is_boolean() && op["apply"].get<bool>()) ||
                  op.contains("quarantine_below");
    } else if (kind == "gen_diversity") {
        mutates = op.contains("cull") && op["cull"].is_boolean() && op["cull"].get<bool>() &&
                  op.contains("population");
    } else if (kind == "gen_coverage") {
        mutates = op.contains("name");
    } else if (kind == "gen_quarantine") {
        mutates = op.value("action", std::string("list")) != "list";
    } else if (kind == "gen_category_templates") {
        mutates = op.value("action", std::string("list")) == "add";
    } else if (kind == "gen_weight_schedule") {
        mutates = op.value("action", std::string("list")) == "create";
    } else if (kind == "gen_curriculum") {
        mutates = op.value("action", std::string("order")) == "order" && op.contains("name");
    } else if (kind == "gen_reference_lock") {
        const std::string action = op.value("action", std::string("status"));
        mutates = action == "lock" || action == "unlock";
    } else if (kind == "gen_negative_prompt") {
        mutates = op.value("action", std::string("add")) != "list";
    }
    // Family C conditional mutation: a prov op pushes undo only when
    // it actually stores state. A storing op that fails writes
    // nothing, so the dispatch block pops its undo entry.
    if (kind == "prov_seed") mutates = op.contains("seed");
    else if (kind == "prov_recipe") mutates = op.contains("embed");
    else if (kind == "prov_stamp")
        mutates = op.contains("store") && op["store"].is_boolean() && op["store"].get<bool>();
    else if (kind == "prov_change_journal") mutates = op.contains("annotate");
    else if (kind == "prov_tamper_detect")
        mutates = op.contains("store") && op["store"].is_boolean() && op["store"].get<bool>();
    else if (kind == "prov_braid_commit")
        mutates = !(op.contains("verify") && op["verify"].is_boolean() &&
                    op["verify"].get<bool>());
    else if (kind == "prov_honest_origin") mutates = op.contains("override");
    // Family D conditional mutation: a proto op pushes undo only when
    // its action stores state. A storing op that fails writes
    // nothing, so the dispatch block pops its undo entry.
    if (kind == "proto_readonly" || kind == "proto_fork" || kind == "proto_lock" ||
        kind == "proto_lease" || kind == "proto_namespace") {
        mutates = op.value("action", std::string("list")) != "list";
    } else if (kind == "proto_checkpoint" || kind == "proto_job" || kind == "proto_plan_apply") {
        const std::string action = op.value("action", std::string("list"));
        mutates = action != "list" && action != "status";
    }
    // v4.5 slice 8 — beauty. beauty_form reads only; beauty_wear and
    // beauty_finish_texture always store textures/records;
    // beauty_critique / beauty_present / beauty_compare mutate only
    // when they store their provenance record ("store": false makes
    // them read-only file/measurement ops).
    if (kind == "beauty_form") {
        mutates = false;
    } else if (kind == "beauty_wear" || kind == "beauty_finish_texture") {
        mutates = true;
    } else if (kind == "beauty_critique" || kind == "beauty_present" ||
               kind == "beauty_compare") {
        mutates = !(op.contains("store") && op["store"].is_boolean() &&
                    !op["store"].get<bool>());
    }
    // v5 slice 2 — reference library. Query/list/brief/verify and
    // OCR status read only; the add/set/remove/ingest ops store.
    if (kind == "ref_query" || kind == "ref_list" || kind == "ref_brief" ||
        kind == "ref_verify" || kind == "ref_ocr_status") {
        mutates = false;
    } else if (kind == "ref_subject_add" || kind == "ref_view_add" ||
               kind == "ref_measure_add" || kind == "ref_palette_set" ||
               kind == "ref_remove" || kind == "ref_ocr_ingest") {
        mutates = true;
    }
    // v5 slice 1 — lens viewport. Camera ops mutate viewport state
    // (view_state reads only); lenses mutate only when storing
    // their provenance record; pixel ops read only.
    if (kind == "view_state" || kind == "pixel_measure" || kind == "pixel_pick") {
        mutates = false;
    } else if (kind.rfind("view_", 0) == 0) {
        mutates = true;
    } else if (kind.rfind("lens_", 0) == 0) {
        mutates = !(op.contains("store") && op["store"].is_boolean() &&
                    !op["store"].get<bool>());
    }
    // v5 slice 4 — refinement. Seam report reads only; the rest
    // move geometry (bounded, measured).
    if (kind == "refine_seam_report") {
        mutates = false;
    } else if (kind.rfind("refine_", 0) == 0) {
        mutates = true;
    }
    // v5 slice 5 — UV flow + texture-space intelligence.
    // Measurement ops read only; field/repair ops write UVs.
    if (kind == "uv_flow_report" ||
        kind == "uv_flow_seams" ||
        kind == "uv_density_report" ||
        kind == "uv_direction_report" ||
        kind == "uv_seam_visibility" ||
        kind == "pattern_flow_check" ||
        kind == "texture_probe" ||
        kind == "texture_surface_report" ||
        kind == "uv_atlas_report" ||
        kind == "uv_worst_triangles" ||
        kind == "uv_mirror_check" ||
        kind == "uv_island_report" ||
        kind == "uv_texel_footprint" ||
        kind == "uv_seam_gate") {
        mutates = false;
    } else if (kind == "uv_unify_field" ||
        kind == "uv_stitch_field" ||
        kind == "uv_continuity_solve" ||
        kind == "uv_phase_align" ||
        kind == "uv_direction_align" ||
        kind == "uv_wrap_axis" ||
        kind == "uv_sphere_field" ||
        kind == "uv_density_equalize" ||
        kind == "uv_density_set" ||
        kind == "uv_relax_field" ||
        kind == "uv_seam_hide" ||
        kind == "uv_atlas_pack" ||
        kind == "pattern_texture_create" ||
        kind == "uv_repair_pass") {
        mutates = true;
    }
    // v5 slice 6 — material transmission. Measurement ops read
    // only; authoring/repair ops write material fields.
    if (        kind == "transmission_report" ||
        kind == "transmission_probe" ||
        kind == "translucency_score" ||
        kind == "see_through_check" ||
        kind == "attenuation_report" ||
        kind == "attenuation_curve" ||
        kind == "thickness_measure" ||
        kind == "fresnel_report" ||
        kind == "refraction_report" ||
        kind == "ior_sweep" ||
        kind == "membrane_report" ||
        kind == "light_through_report" ||
        kind == "transmission_render_check" ||
        kind == "transmission_compare" ||
        kind == "transmission_audit" ||
        kind == "transmission_gate" ||
        kind == "optics_trace_report" ||
        kind == "optics_deviation_report" ||
        kind == "optics_focus_report") {
        mutates = false;
    } else if (        kind == "transmission_set" ||
        kind == "transmission_preset" ||
        kind == "transmission_clear" ||
        kind == "transmission_copy" ||
        kind == "transmission_blend" ||
        kind == "transmission_tune" ||
        kind == "thickness_bake" ||
        kind == "attenuation_fit" ||
        kind == "transmission_repair" ||
        kind == "membrane_make" ||
        kind == "glass_make" ||
        kind == "transmission_pass") {
        mutates = true;
    }
    // v5 slice 7 — surface detail fields. Measurement reads only;
    // authoring/repair/bake write field or material state.
    if (        kind == "detail_field_list" ||
        kind == "detail_field_inspect" ||
        kind == "detail_density_report" ||
        kind == "detail_flow_report" ||
        kind == "pattern_scale_check" ||
        kind == "detail_coverage_report" ||
        kind == "detail_probe" ||
        kind == "surface_relief_measure" ||
        kind == "detail_wear_report" ||
        kind == "detail_seam_report" ||
        kind == "detail_kind_report" ||
        kind == "detail_compare" ||
        kind == "detail_audit" ||
        kind == "detail_gate") {
        mutates = false;
    } else if (        kind == "detail_field_create" ||
        kind == "detail_field_remove" ||
        kind == "detail_field_set" ||
        kind == "detail_target_set" ||
        kind == "detail_scale_set" ||
        kind == "detail_scale_equalize" ||
        kind == "detail_flow_align" ||
        kind == "detail_wear_blend" ||
        kind == "surface_relief_bake" ||
        kind == "detail_texture_bake" ||
        kind == "detail_preset_apply" ||
        kind == "detail_copy" ||
        kind == "detail_blend" ||
        kind == "detail_repair_pass") {
        mutates = true;
    }
    // v5 slice 8 — intent & planning. Grading/reports/fingerprint
    // read only; declare/amend/plan/repair write intent or model state.
    if (        kind == "intent_inspect" ||
        kind == "intent_list" ||
        kind == "intent_history" ||
        kind == "intent_validate" ||
        kind == "plan_inspect" ||
        kind == "plan_next" ||
        kind == "plan_coverage" ||
        kind == "intent_check" ||
        kind == "intent_diff" ||
        kind == "intent_gate" ||
        kind == "intent_score" ||
        kind == "building_proportion_report" ||
        kind == "style_fingerprint" ||
        kind == "style_compare" ||
        kind == "intent_material_report" ||
        kind == "intent_part_report" ||
        kind == "intent_quality_report" ||
        kind == "intent_audit") {
        mutates = false;
    } else if (        kind == "intent_declare" ||
        kind == "intent_remove" ||
        kind == "intent_amend" ||
        kind == "plan_build" ||
        kind == "proportion_target_set" ||
        kind == "proportion_correct" ||
        kind == "style_match" ||
        kind == "style_capture" ||
        kind == "intent_repair_pass" ||
        kind == "intent_preset_apply") {
        mutates = true;
    }
    // v5 slice 9 — provenance depth + collaboration merge.
    // Queries/diff/preview/replay/audit read only; snapshot, branch,
    // merge and annotate write state.
    if (        kind == "provenance_query" ||
        kind == "provenance_timeline" ||
        kind == "part_history" ||
        kind == "actor_report" ||
        kind == "provenance_why" ||
        kind == "provenance_chain" ||
        kind == "history_diff" ||
        kind == "scene_diff" ||
        kind == "snapshot_list" ||
        kind == "snapshot_inspect" ||
        kind == "snapshot_compare" ||
        kind == "branch_list" ||
        kind == "merge_preview" ||
        kind == "merge_history" ||
        kind == "replay_verify" ||
        kind == "audit_model") {
        mutates = false;
    } else if (        kind == "snapshot_create" ||
        kind == "snapshot_restore" ||
        kind == "snapshot_remove" ||
        kind == "snapshot_rename" ||
        kind == "branch_scene" ||
        kind == "branch_checkout" ||
        kind == "branch_delete" ||
        kind == "merge_scenes" ||
        kind == "merge_resolve" ||
        kind == "merge_abort" ||
        kind == "provenance_annotate" ||
        kind == "audit_record") {
        mutates = true;
    }
    // v5 slice 10 — verification round 2 + deformation quality.
    if (        kind == "verify_rig_deep" ||
        kind == "verify_anim_deep" ||
        kind == "verify_material_deep" ||
        kind == "verify_physics_deep" ||
        kind == "skin_weight_audit" ||
        kind == "weight_gradient_report" ||
        kind == "deform_quality_report" ||
        kind == "deform_volume_report" ||
        kind == "deform_stretch_map" ||
        kind == "deform_twist_report" ||
        kind == "deform_joint_report" ||
        kind == "pose_stress_test" ||
        kind == "deform_compare" ||
        kind == "corrective_list" ||
        kind == "deform_gate" ||
        kind == "deform_audit") {
        mutates = false;
    } else if (        kind == "skin_weight_repair" ||
        kind == "skin_weight_smooth" ||
        kind == "skin_weight_prune" ||
        kind == "skin_weight_transfer" ||
        kind == "weight_mirror" ||
        kind == "deform_correct" ||
        kind == "deform_volume_restore" ||
        kind == "deform_relax" ||
        kind == "corrective_apply" ||
        kind == "corrective_remove" ||
        kind == "pose_stress_repair" ||
        kind == "deform_repair_pass") {
        mutates = true;
    }
    // v5 slice 11 — manufacture / CAM.
    if (        kind == "printability_report" ||
        kind == "printability_gate" ||
        kind == "overhang_report" ||
        kind == "wall_thickness_report" ||
        kind == "void_report" ||
        kind == "min_feature_report" ||
        kind == "bed_fit_report" ||
        kind == "print_orient_search" ||
        kind == "support_plan" ||
        kind == "slice_layer_report" ||
        kind == "slice_preview" ||
        kind == "bridge_report" ||
        kind == "tolerance_fit" ||
        kind == "material_estimate" ||
        kind == "print_time_estimate" ||
        kind == "print_compare" ||
        kind == "cam_audit") {
        mutates = false;
    } else if (        kind == "print_orient_apply" ||
        kind == "print_lay_flat" ||
        kind == "support_generate" ||
        kind == "support_remove" ||
        kind == "wall_thicken" ||
        kind == "tolerance_repair" ||
        kind == "print_split" ||
        kind == "print_scale_to_fit" ||
        kind == "part_nest" ||
        kind == "void_drain_hole" ||
        kind == "cam_repair_pass") {
        mutates = true;
    }
    // v6 slice 10 — delivery & accessibility.
    if (        kind == "delivery_profile_list" ||
        kind == "delivery_profile_inspect" ||
        kind == "delivery_size_report" ||
        kind == "delivery_budget_report" ||
        kind == "delivery_platform_fit_report" ||
        kind == "delivery_manifest_report" ||
        kind == "delivery_dependency_report" ||
        kind == "delivery_license_report" ||
        kind == "delivery_attribution_report" ||
        kind == "delivery_checksum_report" ||
        kind == "delivery_readiness_report" ||
        kind == "delivery_audit" ||
        kind == "delivery_gate" ||
        kind == "accessibility_report" ||
        kind == "alt_text_coverage_report" ||
        kind == "alt_text_inspect" ||
        kind == "color_vision_report" ||
        kind == "material_contrast_report" ||
        kind == "motion_safety_report" ||
        kind == "naming_convention_report" ||
        kind == "name_charset_report" ||
        kind == "scale_plausibility_report" ||
        kind == "unit_consistency_report" ||
        kind == "accessibility_gate") {
        mutates = false;
    } else if (        kind == "delivery_profile_declare" ||
        kind == "delivery_profile_remove" ||
        kind == "delivery_profile_copy" ||
        kind == "delivery_budget_set" ||
        kind == "delivery_platform_set" ||
        kind == "license_declare" ||
        kind == "attribution_add" ||
        kind == "attribution_remove" ||
        kind == "alt_text_set" ||
        kind == "alt_text_clear" ||
        kind == "alt_text_generate" ||
        kind == "alt_text_generate_all" ||
        kind == "naming_repair" ||
        kind == "scale_normalize" ||
        kind == "color_vision_repair" ||
        kind == "material_contrast_repair" ||
        kind == "motion_safety_repair" ||
        kind == "delivery_manifest_pin" ||
        kind == "accessibility_repair_pass" ||
        kind == "delivery_repair_pass") {
        mutates = true;
    }
    // v6 slice 10 — delivery & accessibility.
    if (        kind == "delivery_profile_list" ||
        kind == "delivery_profile_inspect" ||
        kind == "delivery_size_report" ||
        kind == "delivery_budget_report" ||
        kind == "delivery_platform_fit_report" ||
        kind == "delivery_manifest_report" ||
        kind == "delivery_dependency_report" ||
        kind == "delivery_license_report" ||
        kind == "delivery_attribution_report" ||
        kind == "delivery_checksum_report" ||
        kind == "delivery_readiness_report" ||
        kind == "delivery_audit" ||
        kind == "delivery_gate" ||
        kind == "accessibility_report" ||
        kind == "alt_text_coverage_report" ||
        kind == "alt_text_inspect" ||
        kind == "color_vision_report" ||
        kind == "material_contrast_report" ||
        kind == "motion_safety_report" ||
        kind == "naming_convention_report" ||
        kind == "name_charset_report" ||
        kind == "scale_plausibility_report" ||
        kind == "unit_consistency_report" ||
        kind == "accessibility_gate" ||
        kind == "delivery_profile_declare" ||
        kind == "delivery_profile_remove" ||
        kind == "delivery_profile_copy" ||
        kind == "delivery_budget_set" ||
        kind == "delivery_platform_set" ||
        kind == "license_declare" ||
        kind == "attribution_add" ||
        kind == "attribution_remove" ||
        kind == "alt_text_set" ||
        kind == "alt_text_clear" ||
        kind == "alt_text_generate" ||
        kind == "alt_text_generate_all" ||
        kind == "naming_repair" ||
        kind == "scale_normalize" ||
        kind == "color_vision_repair" ||
        kind == "material_contrast_repair" ||
        kind == "motion_safety_repair" ||
        kind == "delivery_manifest_pin" ||
        kind == "accessibility_repair_pass" ||
        kind == "delivery_repair_pass") {
        DeliveryResult r;
        if (kind == "delivery_profile_list") r = delivery_profile_list_op(s, op);
        else if (kind == "delivery_profile_inspect") r = delivery_profile_inspect_op(s, op);
        else if (kind == "delivery_size_report") r = delivery_size_report_op(s, op);
        else if (kind == "delivery_budget_report") r = delivery_budget_report_op(s, op);
        else if (kind == "delivery_platform_fit_report") r = delivery_platform_fit_report_op(s, op);
        else if (kind == "delivery_manifest_report") r = delivery_manifest_report_op(s, op);
        else if (kind == "delivery_dependency_report") r = delivery_dependency_report_op(s, op);
        else if (kind == "delivery_license_report") r = delivery_license_report_op(s, op);
        else if (kind == "delivery_attribution_report") r = delivery_attribution_report_op(s, op);
        else if (kind == "delivery_checksum_report") r = delivery_checksum_report_op(s, op);
        else if (kind == "delivery_readiness_report") r = delivery_readiness_report_op(s, op);
        else if (kind == "delivery_audit") r = delivery_audit_op(s, op);
        else if (kind == "delivery_gate") r = delivery_gate_op(s, op);
        else if (kind == "accessibility_report") r = accessibility_report_op(s, op);
        else if (kind == "alt_text_coverage_report") r = alt_text_coverage_report_op(s, op);
        else if (kind == "alt_text_inspect") r = alt_text_inspect_op(s, op);
        else if (kind == "color_vision_report") r = color_vision_report_op(s, op);
        else if (kind == "material_contrast_report") r = material_contrast_report_op(s, op);
        else if (kind == "motion_safety_report") r = motion_safety_report_op(s, op);
        else if (kind == "naming_convention_report") r = naming_convention_report_op(s, op);
        else if (kind == "name_charset_report") r = name_charset_report_op(s, op);
        else if (kind == "scale_plausibility_report") r = scale_plausibility_report_op(s, op);
        else if (kind == "unit_consistency_report") r = unit_consistency_report_op(s, op);
        else if (kind == "accessibility_gate") r = accessibility_gate_op(s, op);
        else if (kind == "delivery_profile_declare") r = delivery_profile_declare_op(s, op);
        else if (kind == "delivery_profile_remove") r = delivery_profile_remove_op(s, op);
        else if (kind == "delivery_profile_copy") r = delivery_profile_copy_op(s, op);
        else if (kind == "delivery_budget_set") r = delivery_budget_set_op(s, op);
        else if (kind == "delivery_platform_set") r = delivery_platform_set_op(s, op);
        else if (kind == "license_declare") r = license_declare_op(s, op);
        else if (kind == "attribution_add") r = attribution_add_op(s, op);
        else if (kind == "attribution_remove") r = attribution_remove_op(s, op);
        else if (kind == "alt_text_set") r = alt_text_set_op(s, op);
        else if (kind == "alt_text_clear") r = alt_text_clear_op(s, op);
        else if (kind == "alt_text_generate") r = alt_text_generate_op(s, op);
        else if (kind == "alt_text_generate_all") r = alt_text_generate_all_op(s, op);
        else if (kind == "naming_repair") r = naming_repair_op(s, op);
        else if (kind == "scale_normalize") r = scale_normalize_op(s, op);
        else if (kind == "color_vision_repair") r = color_vision_repair_op(s, op);
        else if (kind == "material_contrast_repair") r = material_contrast_repair_op(s, op);
        else if (kind == "motion_safety_repair") r = motion_safety_repair_op(s, op);
        else if (kind == "delivery_manifest_pin") r = delivery_manifest_pin_op(s, op);
        else if (kind == "accessibility_repair_pass") r = accessibility_repair_pass_op(s, op);
        else if (kind == "delivery_repair_pass") r = delivery_repair_pass_op(s, op);
        return from_delivery(r);
    }
    // v6 slice 9 — quality capstone.
    if (        kind == "golden_list" ||
        kind == "golden_inspect" ||
        kind == "golden_compare_report" ||
        kind == "golden_drift_report" ||
        kind == "quality_score_report" ||
        kind == "quality_family_rollup_report" ||
        kind == "quality_trend_report" ||
        kind == "quality_regression_report" ||
        kind == "quality_budget_report" ||
        kind == "release_readiness_report" ||
        kind == "quality_coverage_report" ||
        kind == "golden_staleness_report" ||
        kind == "quality_waiver_report" ||
        kind == "quality_outlier_report" ||
        kind == "quality_consistency_report" ||
        kind == "quality_evidence_report" ||
        kind == "capstone_audit" ||
        kind == "capstone_gate") {
        mutates = false;
    } else if (        kind == "golden_declare" ||
        kind == "golden_declare_from_metrics" ||
        kind == "golden_remove" ||
        kind == "golden_copy" ||
        kind == "golden_repin" ||
        kind == "golden_accept_drift" ||
        kind == "golden_tolerance_set" ||
        kind == "quality_budget_set" ||
        kind == "quality_run_record" ||
        kind == "quality_waiver_grant" ||
        kind == "quality_waiver_revoke" ||
        kind == "release_candidate_declare" ||
        kind == "quality_name_repair" ||
        kind == "quality_orphan_prune" ||
        kind == "quality_material_repair" ||
        kind == "capstone_repair_pass") {
        mutates = true;
    }
    // v6 slice 9 — quality capstone.
    if (        kind == "golden_list" ||
        kind == "golden_inspect" ||
        kind == "golden_compare_report" ||
        kind == "golden_drift_report" ||
        kind == "quality_score_report" ||
        kind == "quality_family_rollup_report" ||
        kind == "quality_trend_report" ||
        kind == "quality_regression_report" ||
        kind == "quality_budget_report" ||
        kind == "release_readiness_report" ||
        kind == "quality_coverage_report" ||
        kind == "golden_staleness_report" ||
        kind == "quality_waiver_report" ||
        kind == "quality_outlier_report" ||
        kind == "quality_consistency_report" ||
        kind == "quality_evidence_report" ||
        kind == "capstone_audit" ||
        kind == "capstone_gate" ||
        kind == "golden_declare" ||
        kind == "golden_declare_from_metrics" ||
        kind == "golden_remove" ||
        kind == "golden_copy" ||
        kind == "golden_repin" ||
        kind == "golden_accept_drift" ||
        kind == "golden_tolerance_set" ||
        kind == "quality_budget_set" ||
        kind == "quality_run_record" ||
        kind == "quality_waiver_grant" ||
        kind == "quality_waiver_revoke" ||
        kind == "release_candidate_declare" ||
        kind == "quality_name_repair" ||
        kind == "quality_orphan_prune" ||
        kind == "quality_material_repair" ||
        kind == "capstone_repair_pass") {
        CapstoneResult r;
        if (kind == "golden_list") r = golden_list_op(s, op);
        else if (kind == "golden_inspect") r = golden_inspect_op(s, op);
        else if (kind == "golden_compare_report") r = golden_compare_report_op(s, op);
        else if (kind == "golden_drift_report") r = golden_drift_report_op(s, op);
        else if (kind == "quality_score_report") r = quality_score_report_op(s, op);
        else if (kind == "quality_family_rollup_report") r = quality_family_rollup_report_op(s, op);
        else if (kind == "quality_trend_report") r = quality_trend_report_op(s, op);
        else if (kind == "quality_regression_report") r = quality_regression_report_op(s, op);
        else if (kind == "quality_budget_report") r = quality_budget_report_op(s, op);
        else if (kind == "release_readiness_report") r = release_readiness_report_op(s, op);
        else if (kind == "quality_coverage_report") r = quality_coverage_report_op(s, op);
        else if (kind == "golden_staleness_report") r = golden_staleness_report_op(s, op);
        else if (kind == "quality_waiver_report") r = quality_waiver_report_op(s, op);
        else if (kind == "quality_outlier_report") r = quality_outlier_report_op(s, op);
        else if (kind == "quality_consistency_report") r = quality_consistency_report_op(s, op);
        else if (kind == "quality_evidence_report") r = quality_evidence_report_op(s, op);
        else if (kind == "capstone_audit") r = capstone_audit_op(s, op);
        else if (kind == "capstone_gate") r = capstone_gate_op(s, op);
        else if (kind == "golden_declare") r = golden_declare_op(s, op);
        else if (kind == "golden_declare_from_metrics") r = golden_declare_from_metrics_op(s, op);
        else if (kind == "golden_remove") r = golden_remove_op(s, op);
        else if (kind == "golden_copy") r = golden_copy_op(s, op);
        else if (kind == "golden_repin") r = golden_repin_op(s, op);
        else if (kind == "golden_accept_drift") r = golden_accept_drift_op(s, op);
        else if (kind == "golden_tolerance_set") r = golden_tolerance_set_op(s, op);
        else if (kind == "quality_budget_set") r = quality_budget_set_op(s, op);
        else if (kind == "quality_run_record") r = quality_run_record_op(s, op);
        else if (kind == "quality_waiver_grant") r = quality_waiver_grant_op(s, op);
        else if (kind == "quality_waiver_revoke") r = quality_waiver_revoke_op(s, op);
        else if (kind == "release_candidate_declare") r = release_candidate_declare_op(s, op);
        else if (kind == "quality_name_repair") r = quality_name_repair_op(s, op);
        else if (kind == "quality_orphan_prune") r = quality_orphan_prune_op(s, op);
        else if (kind == "quality_material_repair") r = quality_material_repair_op(s, op);
        else if (kind == "capstone_repair_pass") r = capstone_repair_pass_op(s, op);
        return from_capstone(r);
    }
    // v6 slice 8 — agent collaboration round 2.
    if (        kind == "crew_task_list" ||
        kind == "crew_task_inspect" ||
        kind == "crew_plan_report" ||
        kind == "crew_dependency_report" ||
        kind == "crew_claim_conflict_report" ||
        kind == "crew_lease_report" ||
        kind == "crew_workload_report" ||
        kind == "crew_review_report" ||
        kind == "crew_consensus_report" ||
        kind == "crew_handoff_report" ||
        kind == "crew_ownership_report" ||
        kind == "crew_blocked_report" ||
        kind == "crew_schedule_report" ||
        kind == "crew_coverage_report" ||
        kind == "crew_stale_report" ||
        kind == "crew_quality_report" ||
        kind == "crew_audit" ||
        kind == "crew_gate") {
        mutates = false;
    } else if (        kind == "crew_task_declare" ||
        kind == "crew_task_remove" ||
        kind == "crew_task_copy" ||
        kind == "crew_task_decompose" ||
        kind == "crew_task_claim" ||
        kind == "crew_task_release" ||
        kind == "crew_task_progress" ||
        kind == "crew_task_complete" ||
        kind == "crew_task_block" ||
        kind == "crew_review_submit" ||
        kind == "crew_handoff_offer" ||
        kind == "crew_handoff_accept" ||
        kind == "crew_consensus_vote" ||
        kind == "crew_lease_extend" ||
        kind == "crew_reassign" ||
        kind == "crew_repair_pass") {
        mutates = true;
    }
    // v6 slice 8 — agent collaboration round 2.
    if (        kind == "crew_task_list" ||
        kind == "crew_task_inspect" ||
        kind == "crew_plan_report" ||
        kind == "crew_dependency_report" ||
        kind == "crew_claim_conflict_report" ||
        kind == "crew_lease_report" ||
        kind == "crew_workload_report" ||
        kind == "crew_review_report" ||
        kind == "crew_consensus_report" ||
        kind == "crew_handoff_report" ||
        kind == "crew_ownership_report" ||
        kind == "crew_blocked_report" ||
        kind == "crew_schedule_report" ||
        kind == "crew_coverage_report" ||
        kind == "crew_stale_report" ||
        kind == "crew_quality_report" ||
        kind == "crew_audit" ||
        kind == "crew_gate" ||
        kind == "crew_task_declare" ||
        kind == "crew_task_remove" ||
        kind == "crew_task_copy" ||
        kind == "crew_task_decompose" ||
        kind == "crew_task_claim" ||
        kind == "crew_task_release" ||
        kind == "crew_task_progress" ||
        kind == "crew_task_complete" ||
        kind == "crew_task_block" ||
        kind == "crew_review_submit" ||
        kind == "crew_handoff_offer" ||
        kind == "crew_handoff_accept" ||
        kind == "crew_consensus_vote" ||
        kind == "crew_lease_extend" ||
        kind == "crew_reassign" ||
        kind == "crew_repair_pass") {
        TeamworkResult r;
        if (kind == "crew_task_list") r = crew_task_list_op(s, op);
        else if (kind == "crew_task_inspect") r = crew_task_inspect_op(s, op);
        else if (kind == "crew_plan_report") r = crew_plan_report_op(s, op);
        else if (kind == "crew_dependency_report") r = crew_dependency_report_op(s, op);
        else if (kind == "crew_claim_conflict_report") r = crew_claim_conflict_report_op(s, op);
        else if (kind == "crew_lease_report") r = crew_lease_report_op(s, op);
        else if (kind == "crew_workload_report") r = crew_workload_report_op(s, op);
        else if (kind == "crew_review_report") r = crew_review_report_op(s, op);
        else if (kind == "crew_consensus_report") r = crew_consensus_report_op(s, op);
        else if (kind == "crew_handoff_report") r = crew_handoff_report_op(s, op);
        else if (kind == "crew_ownership_report") r = crew_ownership_report_op(s, op);
        else if (kind == "crew_blocked_report") r = crew_blocked_report_op(s, op);
        else if (kind == "crew_schedule_report") r = crew_schedule_report_op(s, op);
        else if (kind == "crew_coverage_report") r = crew_coverage_report_op(s, op);
        else if (kind == "crew_stale_report") r = crew_stale_report_op(s, op);
        else if (kind == "crew_quality_report") r = crew_quality_report_op(s, op);
        else if (kind == "crew_audit") r = crew_audit_op(s, op);
        else if (kind == "crew_gate") r = crew_gate_op(s, op);
        else if (kind == "crew_task_declare") r = crew_task_declare_op(s, op);
        else if (kind == "crew_task_remove") r = crew_task_remove_op(s, op);
        else if (kind == "crew_task_copy") r = crew_task_copy_op(s, op);
        else if (kind == "crew_task_decompose") r = crew_task_decompose_op(s, op);
        else if (kind == "crew_task_claim") r = crew_task_claim_op(s, op);
        else if (kind == "crew_task_release") r = crew_task_release_op(s, op);
        else if (kind == "crew_task_progress") r = crew_task_progress_op(s, op);
        else if (kind == "crew_task_complete") r = crew_task_complete_op(s, op);
        else if (kind == "crew_task_block") r = crew_task_block_op(s, op);
        else if (kind == "crew_review_submit") r = crew_review_submit_op(s, op);
        else if (kind == "crew_handoff_offer") r = crew_handoff_offer_op(s, op);
        else if (kind == "crew_handoff_accept") r = crew_handoff_accept_op(s, op);
        else if (kind == "crew_consensus_vote") r = crew_consensus_vote_op(s, op);
        else if (kind == "crew_lease_extend") r = crew_lease_extend_op(s, op);
        else if (kind == "crew_reassign") r = crew_reassign_op(s, op);
        else if (kind == "crew_repair_pass") r = crew_repair_pass_op(s, op);
        return from_teamwork(r);
    }
    // v6 slice 7 — water & fluids surface.
    if (        kind == "water_body_list" ||
        kind == "water_body_inspect" ||
        kind == "waterline_report" ||
        kind == "water_surface_report" ||
        kind == "wave_spectrum_report" ||
        kind == "foam_coverage_report" ||
        kind == "flow_field_report" ||
        kind == "current_report" ||
        kind == "splash_report" ||
        kind == "buoyancy_report" ||
        kind == "waterline_contact_report" ||
        kind == "shoreline_report" ||
        kind == "water_clarity_report" ||
        kind == "tide_report" ||
        kind == "water_volume_report" ||
        kind == "ripple_report" ||
        kind == "water_sim_report" ||
        kind == "water_audit" ||
        kind == "water_gate") {
        mutates = false;
    } else if (        kind == "water_body_declare" ||
        kind == "water_body_remove" ||
        kind == "water_body_copy" ||
        kind == "water_surface_generate" ||
        kind == "water_level_set" ||
        kind == "wave_preset_apply" ||
        kind == "flow_field_set" ||
        kind == "foam_apply" ||
        kind == "splash_emit" ||
        kind == "ripple_emit" ||
        kind == "tide_set" ||
        kind == "waterline_repair" ||
        kind == "foam_repair" ||
        kind == "flow_repair" ||
        kind == "water_calm" ||
        kind == "water_sim_step" ||
        kind == "water_repair_pass") {
        mutates = true;
    }
    // v6 slice 6 — architecture & hard-surface.
    if (        kind == "building_list" ||
        kind == "building_inspect" ||
        kind == "building_intent_report" ||
        kind == "building_proportion_report" ||
        kind == "floor_plan_report" ||
        kind == "room_program_report" ||
        kind == "circulation_report" ||
        kind == "egress_report" ||
        kind == "opening_report" ||
        kind == "daylight_report" ||
        kind == "sky_visibility_report" ||
        kind == "sun_path_report" ||
        kind == "direct_sun_report" ||
        kind == "ventilation_proxy_report" ||
        kind == "structural_grid_report" ||
        kind == "facade_rhythm_report" ||
        kind == "interior_exterior_report" ||
        kind == "modular_kit_report" ||
        kind == "clearance_report" ||
        kind == "building_audit" ||
        kind == "building_gate") {
        mutates = false;
    } else if (        kind == "building_declare" ||
        kind == "building_remove" ||
        kind == "building_copy" ||
        kind == "building_generate" ||
        kind == "building_intent_set" ||
        kind == "room_add" ||
        kind == "room_remove" ||
        kind == "opening_add" ||
        kind == "opening_remove" ||
        kind == "modular_kit_apply" ||
        kind == "proportion_repair" ||
        kind == "circulation_repair" ||
        kind == "opening_repair" ||
        kind == "facade_rhythm_repair" ||
        kind == "building_rescale" ||
        kind == "building_repair_pass") {
        mutates = true;
    }
    // v6 slice 7 — water & fluids surface.
    if (        kind == "water_body_list" ||
        kind == "water_body_inspect" ||
        kind == "waterline_report" ||
        kind == "water_surface_report" ||
        kind == "wave_spectrum_report" ||
        kind == "foam_coverage_report" ||
        kind == "flow_field_report" ||
        kind == "current_report" ||
        kind == "splash_report" ||
        kind == "buoyancy_report" ||
        kind == "waterline_contact_report" ||
        kind == "shoreline_report" ||
        kind == "water_clarity_report" ||
        kind == "tide_report" ||
        kind == "water_volume_report" ||
        kind == "ripple_report" ||
        kind == "water_sim_report" ||
        kind == "water_audit" ||
        kind == "water_gate" ||
        kind == "water_body_declare" ||
        kind == "water_body_remove" ||
        kind == "water_body_copy" ||
        kind == "water_surface_generate" ||
        kind == "water_level_set" ||
        kind == "wave_preset_apply" ||
        kind == "flow_field_set" ||
        kind == "foam_apply" ||
        kind == "splash_emit" ||
        kind == "ripple_emit" ||
        kind == "tide_set" ||
        kind == "waterline_repair" ||
        kind == "foam_repair" ||
        kind == "flow_repair" ||
        kind == "water_calm" ||
        kind == "water_sim_step" ||
        kind == "water_repair_pass") {
        WaterResult r;
        if (kind == "water_body_list") r = water_body_list_op(s, op);
        else if (kind == "water_body_inspect") r = water_body_inspect_op(s, op);
        else if (kind == "waterline_report") r = waterline_report_op(s, op);
        else if (kind == "water_surface_report") r = water_surface_report_op(s, op);
        else if (kind == "wave_spectrum_report") r = wave_spectrum_report_op(s, op);
        else if (kind == "foam_coverage_report") r = foam_coverage_report_op(s, op);
        else if (kind == "flow_field_report") r = flow_field_report_op(s, op);
        else if (kind == "current_report") r = current_report_op(s, op);
        else if (kind == "splash_report") r = splash_report_op(s, op);
        else if (kind == "buoyancy_report") r = buoyancy_report_op(s, op);
        else if (kind == "waterline_contact_report") r = waterline_contact_report_op(s, op);
        else if (kind == "shoreline_report") r = shoreline_report_op(s, op);
        else if (kind == "water_clarity_report") r = water_clarity_report_op(s, op);
        else if (kind == "tide_report") r = tide_report_op(s, op);
        else if (kind == "water_volume_report") r = water_volume_report_op(s, op);
        else if (kind == "ripple_report") r = ripple_report_op(s, op);
        else if (kind == "water_sim_report") r = water_sim_report_op(s, op);
        else if (kind == "water_audit") r = water_audit_op(s, op);
        else if (kind == "water_gate") r = water_gate_op(s, op);
        else if (kind == "water_body_declare") r = water_body_declare_op(s, op);
        else if (kind == "water_body_remove") r = water_body_remove_op(s, op);
        else if (kind == "water_body_copy") r = water_body_copy_op(s, op);
        else if (kind == "water_surface_generate") r = water_surface_generate_op(s, op);
        else if (kind == "water_level_set") r = water_level_set_op(s, op);
        else if (kind == "wave_preset_apply") r = wave_preset_apply_op(s, op);
        else if (kind == "flow_field_set") r = flow_field_set_op(s, op);
        else if (kind == "foam_apply") r = foam_apply_op(s, op);
        else if (kind == "splash_emit") r = splash_emit_op(s, op);
        else if (kind == "ripple_emit") r = ripple_emit_op(s, op);
        else if (kind == "tide_set") r = tide_set_op(s, op);
        else if (kind == "waterline_repair") r = waterline_repair_op(s, op);
        else if (kind == "foam_repair") r = foam_repair_op(s, op);
        else if (kind == "flow_repair") r = flow_repair_op(s, op);
        else if (kind == "water_calm") r = water_calm_op(s, op);
        else if (kind == "water_sim_step") r = water_sim_step_op(s, op);
        else if (kind == "water_repair_pass") r = water_repair_pass_op(s, op);
        return from_water(r);
    }
    // v6 slice 6 — architecture & hard-surface.
    if (        kind == "building_list" ||
        kind == "building_inspect" ||
        kind == "building_intent_report" ||
        kind == "building_proportion_report" ||
        kind == "floor_plan_report" ||
        kind == "room_program_report" ||
        kind == "circulation_report" ||
        kind == "egress_report" ||
        kind == "opening_report" ||
        kind == "daylight_report" ||
        kind == "sky_visibility_report" ||
        kind == "sun_path_report" ||
        kind == "direct_sun_report" ||
        kind == "ventilation_proxy_report" ||
        kind == "structural_grid_report" ||
        kind == "facade_rhythm_report" ||
        kind == "interior_exterior_report" ||
        kind == "modular_kit_report" ||
        kind == "clearance_report" ||
        kind == "building_audit" ||
        kind == "building_gate" ||
        kind == "building_declare" ||
        kind == "building_remove" ||
        kind == "building_copy" ||
        kind == "building_generate" ||
        kind == "building_intent_set" ||
        kind == "room_add" ||
        kind == "room_remove" ||
        kind == "opening_add" ||
        kind == "opening_remove" ||
        kind == "modular_kit_apply" ||
        kind == "proportion_repair" ||
        kind == "circulation_repair" ||
        kind == "opening_repair" ||
        kind == "facade_rhythm_repair" ||
        kind == "building_rescale" ||
        kind == "building_repair_pass") {
        ArchitectureResult r;
        if (kind == "building_list") r = building_list_op(s, op);
        else if (kind == "building_inspect") r = building_inspect_op(s, op);
        else if (kind == "building_intent_report") r = building_intent_report_op(s, op);
        else if (kind == "building_proportion_report") r = building_proportion_report_op(s, op);
        else if (kind == "floor_plan_report") r = floor_plan_report_op(s, op);
        else if (kind == "room_program_report") r = room_program_report_op(s, op);
        else if (kind == "circulation_report") r = circulation_report_op(s, op);
        else if (kind == "egress_report") r = egress_report_op(s, op);
        else if (kind == "opening_report") r = opening_report_op(s, op);
        else if (kind == "daylight_report") r = daylight_report_op(s, op);
        else if (kind == "sky_visibility_report") r = sky_visibility_report_op(s, op);
        else if (kind == "sun_path_report") r = sun_path_report_op(s, op);
        else if (kind == "direct_sun_report") r = direct_sun_report_op(s, op);
        else if (kind == "ventilation_proxy_report") r = ventilation_proxy_report_op(s, op);
        else if (kind == "structural_grid_report") r = structural_grid_report_op(s, op);
        else if (kind == "facade_rhythm_report") r = facade_rhythm_report_op(s, op);
        else if (kind == "interior_exterior_report") r = interior_exterior_report_op(s, op);
        else if (kind == "modular_kit_report") r = modular_kit_report_op(s, op);
        else if (kind == "clearance_report") r = clearance_report_op(s, op);
        else if (kind == "building_audit") r = building_audit_op(s, op);
        else if (kind == "building_gate") r = building_gate_op(s, op);
        else if (kind == "building_declare") r = building_declare_op(s, op);
        else if (kind == "building_remove") r = building_remove_op(s, op);
        else if (kind == "building_copy") r = building_copy_op(s, op);
        else if (kind == "building_generate") r = building_generate_op(s, op);
        else if (kind == "building_intent_set") r = building_intent_set_op(s, op);
        else if (kind == "room_add") r = room_add_op(s, op);
        else if (kind == "room_remove") r = room_remove_op(s, op);
        else if (kind == "opening_add") r = opening_add_op(s, op);
        else if (kind == "opening_remove") r = opening_remove_op(s, op);
        else if (kind == "modular_kit_apply") r = modular_kit_apply_op(s, op);
        else if (kind == "proportion_repair") r = proportion_repair_op(s, op);
        else if (kind == "circulation_repair") r = circulation_repair_op(s, op);
        else if (kind == "opening_repair") r = opening_repair_op(s, op);
        else if (kind == "facade_rhythm_repair") r = facade_rhythm_repair_op(s, op);
        else if (kind == "building_rescale") r = building_rescale_op(s, op);
        else if (kind == "building_repair_pass") r = building_repair_pass_op(s, op);
        return from_architecture(r);
    }
    // v6 slice 5 — vegetation & organic growth.
    if (        kind == "vegetation_list" ||
        kind == "vegetation_inspect" ||
        kind == "growth_model_report" ||
        kind == "branch_structure_report" ||
        kind == "branch_angle_report" ||
        kind == "phyllotaxis_report" ||
        kind == "canopy_report" ||
        kind == "root_structure_report" ||
        kind == "seasonal_state_report" ||
        kind == "plant_health_report" ||
        kind == "growth_rate_report" ||
        kind == "biome_fit_report" ||
        kind == "vegetation_spacing_report" ||
        kind == "light_competition_report" ||
        kind == "pruning_need_report" ||
        kind == "branch_crossing_report" ||
        kind == "vegetation_audit" ||
        kind == "vegetation_gate" ||
        kind == "vegetation_light_report") {
        mutates = false;
    } else if (        kind == "vegetation_declare" ||
        kind == "vegetation_remove" ||
        kind == "vegetation_copy" ||
        kind == "vegetation_grow" ||
        kind == "vegetation_age_advance" ||
        kind == "season_set" ||
        kind == "moisture_set" ||
        kind == "vegetation_prune" ||
        kind == "branch_angle_repair" ||
        kind == "phyllotaxis_repair" ||
        kind == "canopy_thin" ||
        kind == "root_extend" ||
        kind == "vegetation_transplant" ||
        kind == "vegetation_tend" ||
        kind == "vegetation_grove_plant" ||
        kind == "vegetation_repair_pass" ||
        kind == "vegetation_growth_step" ||
        kind == "vegetation_grove_growth_step") {
        mutates = true;
    }
    // v6 slice 4 — destruction & dynamics quality.
    if (        kind == "destruction_body_list" ||
        kind == "destruction_body_inspect" ||
        kind == "fracture_pattern_report" ||
        kind == "shard_report" ||
        kind == "damage_state_report" ||
        kind == "debris_budget_report" ||
        kind == "debris_coverage_report" ||
        kind == "structural_integrity_report" ||
        kind == "collapse_sequence_report" ||
        kind == "collapse_prediction_report" ||
        kind == "impact_energy_report" ||
        kind == "fracture_plausibility_report" ||
        kind == "debris_velocity_report" ||
        kind == "damage_history_report" ||
        kind == "support_load_report" ||
        kind == "destruction_audit" ||
        kind == "destruction_gate" ||
        kind == "reset_readiness_report" ||
        kind == "dynamics_stability_report" ||
        kind == "debris_contact_report") {
        mutates = false;
    } else if (        kind == "destruction_body_declare" ||
        kind == "destruction_body_remove" ||
        kind == "destruction_body_copy" ||
        kind == "fracture_generate" ||
        kind == "fracture_refine" ||
        kind == "damage_apply" ||
        kind == "debris_spawn" ||
        kind == "debris_settle" ||
        kind == "debris_prune" ||
        kind == "support_link_add" ||
        kind == "support_link_remove" ||
        kind == "collapse_sequence_set" ||
        kind == "collapse_step" ||
        kind == "fracture_repair" ||
        kind == "destruction_reset" ||
        kind == "destruction_repair_pass" ||
        kind == "debris_contact_resolve") {
        mutates = true;
    }
    // v6 slice 3 — audio-reactive & performance.
    if (        kind == "audio_track_list" ||
        kind == "audio_track_inspect" ||
        kind == "audio_envelope_report" ||
        kind == "audio_beat_report" ||
        kind == "lip_sync_report" ||
        kind == "lip_sync_offset_report" ||
        kind == "viseme_coverage_report" ||
        kind == "beat_alignment_report" ||
        kind == "expression_report" ||
        kind == "expression_asymmetry_report" ||
        kind == "expression_readability_report" ||
        kind == "expression_combination_report" ||
        kind == "performance_timing_report" ||
        kind == "dialogue_overlap_report" ||
        kind == "reaction_timing_report" ||
        kind == "envelope_correlation_report" ||
        kind == "performance_audit" ||
        kind == "performance_gate") {
        mutates = false;
    } else if (        kind == "audio_track_declare" ||
        kind == "audio_track_remove" ||
        kind == "audio_track_copy" ||
        kind == "audio_wav_analyze" ||
        kind == "viseme_preset_apply" ||
        kind == "lip_sync_bake" ||
        kind == "lip_sync_repair" ||
        kind == "beat_accent_add" ||
        kind == "beat_snap_repair" ||
        kind == "expression_preset_apply" ||
        kind == "expression_symmetry_repair" ||
        kind == "expression_blend_repair" ||
        kind == "envelope_drive_bake" ||
        kind == "performance_retime" ||
        kind == "reaction_add" ||
        kind == "performance_repair_pass") {
        mutates = true;
    }
    // v6 slice 2 — environment & world building.
    if (        kind == "terrain_measure" ||
        kind == "terrain_slope_report" ||
        kind == "terrain_elevation_report" ||
        kind == "terrain_erosion_report" ||
        kind == "terrain_water_report" ||
        kind == "scatter_conformance_report" ||
        kind == "scatter_density_report" ||
        kind == "scatter_spacing_report" ||
        kind == "biome_consistency_report" ||
        kind == "biome_palette_report" ||
        kind == "path_grade_report" ||
        kind == "path_connectivity_report" ||
        kind == "world_composition_report" ||
        kind == "world_sightline_report" ||
        kind == "world_scale_report" ||
        kind == "world_compare" ||
        kind == "world_audit" ||
        kind == "world_gate") {
        mutates = false;
    } else if (        kind == "terrain_generate" ||
        kind == "terrain_erode" ||
        kind == "terrain_smooth" ||
        kind == "terrain_flatten_area" ||
        kind == "terrain_raise_area" ||
        kind == "scatter_apply" ||
        kind == "scatter_remove" ||
        kind == "scatter_repair" ||
        kind == "scatter_thin" ||
        kind == "biome_repair" ||
        kind == "path_lay" ||
        kind == "path_grade_repair" ||
        kind == "landmark_place" ||
        kind == "landmark_remove" ||
        kind == "world_preset_apply" ||
        kind == "world_repair_pass") {
        mutates = true;
    }
    // v7 slice 5 — rigging domain intelligence.
    if (        kind == "constraint_offset_report" ||
        kind == "constraint_stack_report" ||
        kind == "pose_delta_report" ||
        kind == "ik_reach_report" ||
        kind == "ik_chain_audit" ||
        kind == "bone_path_report" ||
        kind == "bone_path_compare" ||
        kind == "bone_coverage_report" ||
        kind == "pose_snapshot_compare" ||
        kind == "bone_stretch_report" ||
        kind == "rig_domain_audit") {
        mutates = false;
    } else if (        kind == "constraint_stack_repair" ||
        kind == "pose_commit_rest" ||
        kind == "breakdown_pose_synthesize" ||
        kind == "constraint_transfer" ||
        kind == "pose_transfer" ||
        kind == "rig_domain_repair_pass") {
        mutates = true;
    }
    // v8 slice 5 — rigging round 2.
    if (        kind == "constraint_residual_report" ||
        kind == "constraint_dependency_audit" ||
        kind == "constraint_influence_report" ||
        kind == "rest_bind_audit" ||
        kind == "ik_solve_verify" ||
        kind == "bone_axis_report" ||
        kind == "pose_symmetry_report" ||
        kind == "bone_hierarchy_report" ||
        kind == "bone_motion_census" ||
        kind == "pose_range_report" ||
        kind == "control_rig_audit" ||
        kind == "rig_round2_audit") {
        mutates = false;
    } else if (        kind == "constraint_bake_pass" ||
        kind == "rest_bind_repair" ||
        kind == "pose_symmetry_repair" ||
        kind == "bone_stretch_repair") {
        mutates = true;
    }
    // v8 slice 5 — rigging round 2.
    if (        kind == "constraint_residual_report" ||
        kind == "constraint_dependency_audit" ||
        kind == "constraint_influence_report" ||
        kind == "rest_bind_audit" ||
        kind == "ik_solve_verify" ||
        kind == "bone_axis_report" ||
        kind == "pose_symmetry_report" ||
        kind == "bone_hierarchy_report" ||
        kind == "bone_motion_census" ||
        kind == "pose_range_report" ||
        kind == "control_rig_audit" ||
        kind == "rig_round2_audit" ||
        kind == "constraint_bake_pass" ||
        kind == "rest_bind_repair" ||
        kind == "pose_symmetry_repair" ||
        kind == "bone_stretch_repair") {
        RigDomainResult r;
        if (kind == "constraint_residual_report") r = constraint_residual_report_op(s, op);
        else if (kind == "constraint_dependency_audit") r = constraint_dependency_audit_op(s, op);
        else if (kind == "constraint_influence_report") r = constraint_influence_report_op(s, op);
        else if (kind == "rest_bind_audit") r = rest_bind_audit_op(s, op);
        else if (kind == "ik_solve_verify") r = ik_solve_verify_op(s, op);
        else if (kind == "bone_axis_report") r = bone_axis_report_op(s, op);
        else if (kind == "pose_symmetry_report") r = pose_symmetry_report_op(s, op);
        else if (kind == "bone_hierarchy_report") r = bone_hierarchy_report_op(s, op);
        else if (kind == "bone_motion_census") r = bone_motion_census_op(s, op);
        else if (kind == "pose_range_report") r = pose_range_report_op(s, op);
        else if (kind == "control_rig_audit") r = control_rig_audit_op(s, op);
        else if (kind == "rig_round2_audit") r = rig_round2_audit_op(s, op);
        else if (kind == "constraint_bake_pass") r = constraint_bake_pass_op(s, op);
        else if (kind == "rest_bind_repair") r = rest_bind_repair_op(s, op);
        else if (kind == "pose_symmetry_repair") r = pose_symmetry_repair_op(s, op);
        else if (kind == "bone_stretch_repair") r = bone_stretch_repair_op(s, op);
        return from_rigdomain(r);
    }
    // v7 slice 6 — physics & simulation caches domain.
    if (        kind == "sim_cache_list" ||
        kind == "sim_cache_inspect" ||
        kind == "sim_cache_integrity_report" ||
        kind == "sim_cache_staleness_report" ||
        kind == "sim_cache_frame_report" ||
        kind == "sim_cache_compare" ||
        kind == "sim_cache_replay_verify" ||
        kind == "solver_state_audit" ||
        kind == "mass_property_report" ||
        kind == "momentum_energy_report" ||
        kind == "sim_budget_report" ||
        kind == "physics_domain_audit" ||
        kind == "sim_cache_coverage_report" ||
        kind == "sim_cache_storage_estimate" ||
        kind == "sim_cache_determinism_report" ||
        kind == "sim_cache_temporal_report" ||
        kind == "fluid_stage_audit" ||
        kind == "dynamic_paint_audit" ||
        kind == "physics_round2_audit") {
        mutates = false;
    } else if (        kind == "sim_cache_bake" ||
        kind == "sim_cache_repair" ||
        kind == "sim_cache_prune" ||
        kind == "physics_domain_repair_pass" ||
        kind == "rigidbody_keyframe_bake_solve") {
        mutates = true;
    }
    // v7 slice 7 — mesh editing domain.
    if (        kind == "mesh_attribute_list" ||
        kind == "mesh_attribute_report" ||
        kind == "mesh_topology_census" ||
        kind == "mesh_valence_report" ||
        kind == "mesh_face_quality_report" ||
        kind == "mesh_edge_length_report" ||
        kind == "mesh_island_report" ||
        kind == "mesh_symmetry_report" ||
        kind == "mesh_dihedral_report" ||
        kind == "mesh_normal_deviation_report" ||
        kind == "mesh_quad_pairing_report" ||
        kind == "mesh_domain_audit" ||
        kind == "mesh_corner_colour_audit" ||
        kind == "mesh_split_normal_audit" ||
        kind == "mesh_knife_projection_audit" ||
        kind == "mesh_rip_seam_audit" ||
        kind == "mesh_duplicate_vertex_audit" ||
        kind == "mesh_circularize_deviation_report" ||
        kind == "mesh_round2_audit") {
        mutates = false;
    } else if (        kind == "mesh_attribute_declare" ||
        kind == "mesh_attribute_convert_domain" ||
        kind == "mesh_attribute_repair" ||
        kind == "mesh_quad_reconstruct" ||
        kind == "mesh_sharp_edge_split" ||
        kind == "mesh_domain_repair_pass" ||
        kind == "mesh_split_normal_repair_solve") {
        mutates = true;
    }
    // v7 slice 8 — curves/text/metaballs domain.
    if (        kind == "curve_curvature_report" ||
        kind == "curve_continuity_report" ||
        kind == "curve_self_intersection_report" ||
        kind == "curve_parameterization_report" ||
        kind == "curve_tube_audit" ||
        kind == "text_layout_report" ||
        kind == "text_fit_report" ||
        kind == "metaball_topology_report" ||
        kind == "metaball_blend_report" ||
        kind == "cloud_mass_report" ||
        kind == "curve_domain_audit" ||
        kind == "curve_torsion_report" ||
        kind == "curve_proximity_report" ||
        kind == "curve_frame_report" ||
        kind == "text_wrap_report" ||
        kind == "metaball_surface_report" ||
        kind == "metaball_carve_report" ||
        kind == "cloud_transmittance_report" ||
        kind == "curve_round2_audit" ||
        kind == "text_depth_solve" ||
        kind == "loft_audit_report") {
        mutates = false;
    } else if (        kind == "curve_resample" ||
        kind == "curve_fair" ||
        kind == "curve_endpoint_join" ||
        kind == "metaball_threshold_solve" ||
        kind == "curve_domain_repair_pass" ||
        kind == "curve_split_solve" ||
        kind == "curve_simplify_solve" ||
        kind == "curve_close_solve" ||
        kind == "metaball_centroid_solve" ||
        kind == "curve_round2_repair_pass" ||
        kind == "loft_repair_pass" ||
        kind == "tube_sweep_solve") {
        mutates = true;
    }
    // v8 slice 4 — loft repair + tube-sweep.
    if (kind == "loft_audit_report" || kind == "loft_repair_pass" ||
        kind == "tube_sweep_solve") {
        LoftResult r;
        if (kind == "loft_audit_report") r = loft_audit_report_op(s, op);
        else if (kind == "loft_repair_pass") r = loft_repair_pass_op(s, op);
        else r = tube_sweep_solve_op(s, op);
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_loft(r);
    }
    if (        kind == "curve_curvature_report" ||
        kind == "curve_continuity_report" ||
        kind == "curve_self_intersection_report" ||
        kind == "curve_parameterization_report" ||
        kind == "curve_tube_audit" ||
        kind == "text_layout_report" ||
        kind == "text_fit_report" ||
        kind == "metaball_topology_report" ||
        kind == "metaball_blend_report" ||
        kind == "cloud_mass_report" ||
        kind == "curve_domain_audit" ||
        kind == "curve_resample" ||
        kind == "curve_fair" ||
        kind == "curve_endpoint_join" ||
        kind == "metaball_threshold_solve" ||
        kind == "curve_domain_repair_pass" ||
        kind == "curve_torsion_report" ||
        kind == "curve_proximity_report" ||
        kind == "curve_frame_report" ||
        kind == "text_wrap_report" ||
        kind == "metaball_surface_report" ||
        kind == "metaball_carve_report" ||
        kind == "cloud_transmittance_report" ||
        kind == "curve_round2_audit" ||
        kind == "text_depth_solve" ||
        kind == "curve_split_solve" ||
        kind == "curve_simplify_solve" ||
        kind == "curve_close_solve" ||
        kind == "metaball_centroid_solve" ||
        kind == "curve_round2_repair_pass") {
        CurveDomainResult r;
        if (kind == "curve_curvature_report") r = curve_curvature_report_op(s, op);
        else if (kind == "curve_continuity_report") r = curve_continuity_report_op(s, op);
        else if (kind == "curve_self_intersection_report") r = curve_self_intersection_report_op(s, op);
        else if (kind == "curve_parameterization_report") r = curve_parameterization_report_op(s, op);
        else if (kind == "curve_tube_audit") r = curve_tube_audit_op(s, op);
        else if (kind == "text_layout_report") r = text_layout_report_op(s, op);
        else if (kind == "text_fit_report") r = text_fit_report_op(s, op);
        else if (kind == "metaball_topology_report") r = metaball_topology_report_op(s, op);
        else if (kind == "metaball_blend_report") r = metaball_blend_report_op(s, op);
        else if (kind == "cloud_mass_report") r = cloud_mass_report_op(s, op);
        else if (kind == "curve_domain_audit") r = curve_domain_audit_op(s, op);
        else if (kind == "curve_resample") r = curve_resample_op(s, op);
        else if (kind == "curve_fair") r = curve_fair_op(s, op);
        else if (kind == "curve_endpoint_join") r = curve_endpoint_join_op(s, op);
        else if (kind == "metaball_threshold_solve") r = metaball_threshold_solve_op(s, op);
        else if (kind == "curve_domain_repair_pass") r = curve_domain_repair_pass_op(s, op);
        else if (kind == "curve_torsion_report") r = curve_torsion_report_op(s, op);
        else if (kind == "curve_proximity_report") r = curve_proximity_report_op(s, op);
        else if (kind == "curve_frame_report") r = curve_frame_report_op(s, op);
        else if (kind == "text_wrap_report") r = text_wrap_report_op(s, op);
        else if (kind == "metaball_surface_report") r = metaball_surface_report_op(s, op);
        else if (kind == "metaball_carve_report") r = metaball_carve_report_op(s, op);
        else if (kind == "cloud_transmittance_report") r = cloud_transmittance_report_op(s, op);
        else if (kind == "curve_round2_audit") r = curve_round2_audit_op(s, op);
        else if (kind == "text_depth_solve") r = text_depth_solve_op(s, op);
        else if (kind == "curve_split_solve") r = curve_split_solve_op(s, op);
        else if (kind == "curve_simplify_solve") r = curve_simplify_solve_op(s, op);
        else if (kind == "curve_close_solve") r = curve_close_solve_op(s, op);
        else if (kind == "metaball_centroid_solve") r = metaball_centroid_solve_op(s, op);
        else if (kind == "curve_round2_repair_pass") r = curve_round2_repair_pass_op(s, op);
        return from_curvedomain(r);
    }
    // v7 slice 9 — objects & transforms domain.
    if (        kind == "transform_health_report" ||
        kind == "hierarchy_report" ||
        kind == "world_bounds_report" ||
        kind == "object_overlap_report" ||
        kind == "origin_offset_report" ||
        kind == "instance_sharing_report" ||
        kind == "transform_distance_report" ||
        kind == "placement_audit" ||
        kind == "subtree_mass_report" ||
        kind == "naming_audit" ||
        kind == "object_domain_audit" ||
        kind == "object_type_census_report" ||
        kind == "transform_inheritance_report" ||
        kind == "object_dependency_report" ||
        kind == "pivot_orientation_report" ||
        kind == "object_proximity_report" ||
        kind == "object_alignment_audit" ||
        kind == "export_manifest_report" ||
        kind == "light_probe_coverage_report" ||
        kind == "object_round2_audit") {
        mutates = false;
    } else if (        kind == "reparent_preserve_world" ||
        kind == "transform_mirror_normalize" ||
        kind == "object_ground_snap" ||
        kind == "object_align_bounds" ||
        kind == "object_distribute" ||
        kind == "mesh_unshare" ||
        kind == "object_domain_repair_pass" ||
        kind == "instance_realize_solve" ||
        kind == "object_scale_bake_solve" ||
        kind == "transform_reset_solve" ||
        kind == "object_grid_snap_solve" ||
        kind == "object_copy_transform_solve" ||
        kind == "object_round2_repair_pass") {
        mutates = true;
    }
    // v7 slice 9 — objects & transforms domain.
    if (        kind == "transform_health_report" ||
        kind == "hierarchy_report" ||
        kind == "world_bounds_report" ||
        kind == "object_overlap_report" ||
        kind == "origin_offset_report" ||
        kind == "instance_sharing_report" ||
        kind == "transform_distance_report" ||
        kind == "placement_audit" ||
        kind == "subtree_mass_report" ||
        kind == "naming_audit" ||
        kind == "object_domain_audit" ||
        kind == "reparent_preserve_world" ||
        kind == "transform_mirror_normalize" ||
        kind == "object_ground_snap" ||
        kind == "object_align_bounds" ||
        kind == "object_distribute" ||
        kind == "mesh_unshare" ||
        kind == "object_domain_repair_pass" ||
        kind == "object_type_census_report" ||
        kind == "transform_inheritance_report" ||
        kind == "object_dependency_report" ||
        kind == "pivot_orientation_report" ||
        kind == "object_proximity_report" ||
        kind == "object_alignment_audit" ||
        kind == "export_manifest_report" ||
        kind == "light_probe_coverage_report" ||
        kind == "object_round2_audit" ||
        kind == "instance_realize_solve" ||
        kind == "object_scale_bake_solve" ||
        kind == "transform_reset_solve" ||
        kind == "object_grid_snap_solve" ||
        kind == "object_copy_transform_solve" ||
        kind == "object_round2_repair_pass") {
        ObjectDomainResult r;
        if (kind == "transform_health_report") r = transform_health_report_op(s, op);
        else if (kind == "hierarchy_report") r = hierarchy_report_op(s, op);
        else if (kind == "world_bounds_report") r = world_bounds_report_op(s, op);
        else if (kind == "object_overlap_report") r = object_overlap_report_op(s, op);
        else if (kind == "origin_offset_report") r = origin_offset_report_op(s, op);
        else if (kind == "instance_sharing_report") r = instance_sharing_report_op(s, op);
        else if (kind == "transform_distance_report") r = transform_distance_report_op(s, op);
        else if (kind == "placement_audit") r = placement_audit_op(s, op);
        else if (kind == "subtree_mass_report") r = subtree_mass_report_op(s, op);
        else if (kind == "naming_audit") r = naming_audit_op(s, op);
        else if (kind == "object_domain_audit") r = object_domain_audit_op(s, op);
        else if (kind == "reparent_preserve_world") r = reparent_preserve_world_op(s, op);
        else if (kind == "transform_mirror_normalize") r = transform_mirror_normalize_op(s, op);
        else if (kind == "object_ground_snap") r = object_ground_snap_op(s, op);
        else if (kind == "object_align_bounds") r = object_align_bounds_op(s, op);
        else if (kind == "object_distribute") r = object_distribute_op(s, op);
        else if (kind == "mesh_unshare") r = mesh_unshare_op(s, op);
        else if (kind == "object_domain_repair_pass") r = object_domain_repair_pass_op(s, op);
        else if (kind == "object_type_census_report") r = object_type_census_report_op(s, op);
        else if (kind == "transform_inheritance_report") r = transform_inheritance_report_op(s, op);
        else if (kind == "object_dependency_report") r = object_dependency_report_op(s, op);
        else if (kind == "pivot_orientation_report") r = pivot_orientation_report_op(s, op);
        else if (kind == "object_proximity_report") r = object_proximity_report_op(s, op);
        else if (kind == "object_alignment_audit") r = object_alignment_audit_op(s, op);
        else if (kind == "export_manifest_report") r = export_manifest_report_op(s, op);
        else if (kind == "light_probe_coverage_report") r = light_probe_coverage_report_op(s, op);
        else if (kind == "object_round2_audit") r = object_round2_audit_op(s, op);
        else if (kind == "instance_realize_solve") r = instance_realize_solve_op(s, op);
        else if (kind == "object_scale_bake_solve") r = object_scale_bake_solve_op(s, op);
        else if (kind == "transform_reset_solve") r = transform_reset_solve_op(s, op);
        else if (kind == "object_grid_snap_solve") r = object_grid_snap_solve_op(s, op);
        else if (kind == "object_copy_transform_solve") r = object_copy_transform_solve_op(s, op);
        else if (kind == "object_round2_repair_pass") r = object_round2_repair_pass_op(s, op);
        return from_objectdomain(r);
    }
    // v7 slice 10 — node graphs domain.
    if (        kind == "graph_topology_report" ||
        kind == "graph_socket_audit" ||
        kind == "graph_parameter_audit" ||
        kind == "graph_group_dependency_report" ||
        kind == "graph_cost_report" ||
        kind == "graph_param_sweep" ||
        kind == "shader_topology_report" ||
        kind == "shader_socket_audit" ||
        kind == "shader_value_range_report" ||
        kind == "graph_domain_audit" ||
        kind == "graph_output_sensitivity_report" ||
        kind == "graph_equivalence_report" ||
        kind == "graph_determinism_report" ||
        kind == "graph_scene_reference_audit" ||
        kind == "graph_instance_census_report" ||
        kind == "shader_equivalence_report" ||
        kind == "shader_sensitivity_report") {
        mutates = false;
    } else if (        kind == "graph_dead_node_prune" ||
        kind == "graph_link_repair" ||
        kind == "shader_dead_node_prune" ||
        kind == "shader_link_repair" ||
        kind == "graph_domain_repair_pass") {
        mutates = true;
    }
    // v7 slice 10 — node graphs domain.
    if (        kind == "graph_topology_report" ||
        kind == "graph_socket_audit" ||
        kind == "graph_parameter_audit" ||
        kind == "graph_group_dependency_report" ||
        kind == "graph_cost_report" ||
        kind == "graph_param_sweep" ||
        kind == "shader_topology_report" ||
        kind == "shader_socket_audit" ||
        kind == "shader_value_range_report" ||
        kind == "graph_domain_audit" ||
        kind == "graph_dead_node_prune" ||
        kind == "graph_link_repair" ||
        kind == "shader_dead_node_prune" ||
        kind == "shader_link_repair" ||
        kind == "graph_domain_repair_pass" ||
        kind == "graph_output_sensitivity_report" ||
        kind == "graph_equivalence_report" ||
        kind == "graph_determinism_report" ||
        kind == "graph_scene_reference_audit" ||
        kind == "graph_instance_census_report" ||
        kind == "shader_equivalence_report" ||
        kind == "shader_sensitivity_report") {
        NodeDomainResult r;
        if (kind == "graph_topology_report") r = graph_topology_report_op(s, op);
        else if (kind == "graph_socket_audit") r = graph_socket_audit_op(s, op);
        else if (kind == "graph_parameter_audit") r = graph_parameter_audit_op(s, op);
        else if (kind == "graph_group_dependency_report") r = graph_group_dependency_report_op(s, op);
        else if (kind == "graph_cost_report") r = graph_cost_report_op(s, op);
        else if (kind == "graph_param_sweep") r = graph_param_sweep_op(s, op);
        else if (kind == "shader_topology_report") r = shader_topology_report_op(s, op);
        else if (kind == "shader_socket_audit") r = shader_socket_audit_op(s, op);
        else if (kind == "shader_value_range_report") r = shader_value_range_report_op(s, op);
        else if (kind == "graph_domain_audit") r = graph_domain_audit_op(s, op);
        else if (kind == "graph_dead_node_prune") r = graph_dead_node_prune_op(s, op);
        else if (kind == "graph_link_repair") r = graph_link_repair_op(s, op);
        else if (kind == "shader_dead_node_prune") r = shader_dead_node_prune_op(s, op);
        else if (kind == "shader_link_repair") r = shader_link_repair_op(s, op);
        else if (kind == "graph_domain_repair_pass") r = graph_domain_repair_pass_op(s, op);
        else if (kind == "graph_output_sensitivity_report") r = graph_output_sensitivity_report_op(s, op);
        else if (kind == "graph_equivalence_report") r = graph_equivalence_report_op(s, op);
        else if (kind == "graph_determinism_report") r = graph_determinism_report_op(s, op);
        else if (kind == "graph_scene_reference_audit") r = graph_scene_reference_audit_op(s, op);
        else if (kind == "graph_instance_census_report") r = graph_instance_census_report_op(s, op);
        else if (kind == "shader_equivalence_report") r = shader_equivalence_report_op(s, op);
        else if (kind == "shader_sensitivity_report") r = shader_sensitivity_report_op(s, op);
        return from_nodedomain(r);
    }
    // v7 slice 11 — animation depth domain.
    if (        kind == "clip_census_report" ||
        kind == "track_key_audit" ||
        kind == "clip_timing_report" ||
        kind == "clip_extrapolation_report" ||
        kind == "driver_graph_audit" ||
        kind == "nla_stack_audit" ||
        kind == "clip_coverage_report" ||
        kind == "anim_domain_audit" ||
        kind == "clip_bake_deviation_report" ||
        kind == "clip_reference_audit" ||
        kind == "track_overshoot_report" ||
        kind == "nla_blend_sample_report" ||
        kind == "driver_sensitivity_report") {
        mutates = false;
    } else if (        kind == "clip_key_clean" ||
        kind == "clip_track_transfer" ||
        kind == "clip_merge" ||
        kind == "clip_envelope_key" ||
        kind == "nla_strip_repair" ||
        kind == "driver_repair" ||
        kind == "anim_domain_repair_pass" ||
        kind == "clip_adaptive_bake_solve" ||
        kind == "clip_reference_replace_solve" ||
        kind == "clip_time_reverse_solve") {
        mutates = true;
    }
    // v7 slice 11 — animation depth domain.
    if (        kind == "clip_census_report" ||
        kind == "track_key_audit" ||
        kind == "clip_timing_report" ||
        kind == "clip_extrapolation_report" ||
        kind == "driver_graph_audit" ||
        kind == "nla_stack_audit" ||
        kind == "clip_coverage_report" ||
        kind == "anim_domain_audit" ||
        kind == "clip_key_clean" ||
        kind == "clip_track_transfer" ||
        kind == "clip_merge" ||
        kind == "clip_envelope_key" ||
        kind == "nla_strip_repair" ||
        kind == "driver_repair" ||
        kind == "anim_domain_repair_pass" ||
        kind == "clip_bake_deviation_report" ||
        kind == "clip_reference_audit" ||
        kind == "track_overshoot_report" ||
        kind == "nla_blend_sample_report" ||
        kind == "driver_sensitivity_report" ||
        kind == "clip_adaptive_bake_solve" ||
        kind == "clip_reference_replace_solve" ||
        kind == "clip_time_reverse_solve") {
        AnimDomainResult r;
        if (kind == "clip_census_report") r = clip_census_report_op(s, op);
        else if (kind == "track_key_audit") r = track_key_audit_op(s, op);
        else if (kind == "clip_timing_report") r = clip_timing_report_op(s, op);
        else if (kind == "clip_extrapolation_report") r = clip_extrapolation_report_op(s, op);
        else if (kind == "driver_graph_audit") r = driver_graph_audit_op(s, op);
        else if (kind == "nla_stack_audit") r = nla_stack_audit_op(s, op);
        else if (kind == "clip_coverage_report") r = clip_coverage_report_op(s, op);
        else if (kind == "anim_domain_audit") r = anim_domain_audit_op(s, op);
        else if (kind == "clip_key_clean") r = clip_key_clean_op(s, op);
        else if (kind == "clip_track_transfer") r = clip_track_transfer_op(s, op);
        else if (kind == "clip_merge") r = clip_merge_op(s, op);
        else if (kind == "clip_envelope_key") r = clip_envelope_key_op(s, op);
        else if (kind == "nla_strip_repair") r = nla_strip_repair_op(s, op);
        else if (kind == "driver_repair") r = driver_repair_op(s, op);
        else if (kind == "anim_domain_repair_pass") r = anim_domain_repair_pass_op(s, op);
        else if (kind == "clip_bake_deviation_report") r = clip_bake_deviation_report_op(s, op);
        else if (kind == "clip_reference_audit") r = clip_reference_audit_op(s, op);
        else if (kind == "track_overshoot_report") r = track_overshoot_report_op(s, op);
        else if (kind == "nla_blend_sample_report") r = nla_blend_sample_report_op(s, op);
        else if (kind == "driver_sensitivity_report") r = driver_sensitivity_report_op(s, op);
        else if (kind == "clip_adaptive_bake_solve") r = clip_adaptive_bake_solve_op(s, op);
        else if (kind == "clip_reference_replace_solve") r = clip_reference_replace_solve_op(s, op);
        else if (kind == "clip_time_reverse_solve") r = clip_time_reverse_solve_op(s, op);
        return from_animdomain(r);
    }
    // v7 slice 12 — motion tracking & masking domain.
    if (        kind == "track_record_list" ||
        kind == "track_quality_report" ||
        kind == "track_coverage_report" ||
        kind == "track_outlier_report" ||
        kind == "stabilization_report" ||
        kind == "bundle_cloud_report" ||
        kind == "mask_coverage_report" ||
        kind == "tracking_domain_audit" ||
        kind == "track_velocity_report" ||
        kind == "track_gap_report" ||
        kind == "track_drift_report" ||
        kind == "track_pair_report" ||
        kind == "mask_overlap_report" ||
        kind == "mask_point_report") {
        mutates = false;
    } else if (        kind == "track_clean" ||
        kind == "track_gap_fill" ||
        kind == "track_smooth" ||
        kind == "track_average_synthesize" ||
        kind == "mask_declare" ||
        kind == "mask_transform" ||
        kind == "tracking_domain_repair_pass" ||
        kind == "stabilization_solve" ||
        kind == "mask_simplify_solve") {
        mutates = true;
    }
    // v7 slice 12 — motion tracking & masking domain.
    if (        kind == "track_record_list" ||
        kind == "track_quality_report" ||
        kind == "track_coverage_report" ||
        kind == "track_outlier_report" ||
        kind == "stabilization_report" ||
        kind == "bundle_cloud_report" ||
        kind == "mask_coverage_report" ||
        kind == "tracking_domain_audit" ||
        kind == "track_clean" ||
        kind == "track_gap_fill" ||
        kind == "track_smooth" ||
        kind == "track_average_synthesize" ||
        kind == "mask_declare" ||
        kind == "mask_transform" ||
        kind == "tracking_domain_repair_pass" ||
        kind == "track_velocity_report" ||
        kind == "track_gap_report" ||
        kind == "track_drift_report" ||
        kind == "track_pair_report" ||
        kind == "mask_overlap_report" ||
        kind == "mask_point_report" ||
        kind == "stabilization_solve" ||
        kind == "mask_simplify_solve") {
        TrackingDomainResult r;
        if (kind == "track_record_list") r = track_record_list_op(s, op);
        else if (kind == "track_quality_report") r = track_quality_report_op(s, op);
        else if (kind == "track_coverage_report") r = track_coverage_report_op(s, op);
        else if (kind == "track_outlier_report") r = track_outlier_report_op(s, op);
        else if (kind == "stabilization_report") r = stabilization_report_op(s, op);
        else if (kind == "bundle_cloud_report") r = bundle_cloud_report_op(s, op);
        else if (kind == "mask_coverage_report") r = mask_coverage_report_op(s, op);
        else if (kind == "tracking_domain_audit") r = tracking_domain_audit_op(s, op);
        else if (kind == "track_clean") r = track_clean_op(s, op);
        else if (kind == "track_gap_fill") r = track_gap_fill_op(s, op);
        else if (kind == "track_smooth") r = track_smooth_op(s, op);
        else if (kind == "track_average_synthesize") r = track_average_synthesize_op(s, op);
        else if (kind == "mask_declare") r = mask_declare_op(s, op);
        else if (kind == "mask_transform") r = mask_transform_op(s, op);
        else if (kind == "tracking_domain_repair_pass") r = tracking_domain_repair_pass_op(s, op);
        else if (kind == "track_velocity_report") r = track_velocity_report_op(s, op);
        else if (kind == "track_gap_report") r = track_gap_report_op(s, op);
        else if (kind == "track_drift_report") r = track_drift_report_op(s, op);
        else if (kind == "track_pair_report") r = track_pair_report_op(s, op);
        else if (kind == "mask_overlap_report") r = mask_overlap_report_op(s, op);
        else if (kind == "mask_point_report") r = mask_point_report_op(s, op);
        else if (kind == "stabilization_solve") r = stabilization_solve_op(s, op);
        else if (kind == "mask_simplify_solve") r = mask_simplify_solve_op(s, op);
        return from_trackingdomain(r);
    }
    // v7 slice 13 — materials, textures & rendering domain.
    if (        kind == "material_census_report" ||
        kind == "material_compare_report" ||
        kind == "texture_census_report" ||
        kind == "texture_sample_report" ||
        kind == "texture_histogram_report" ||
        kind == "texture_tileability_report" ||
        kind == "material_energy_report" ||
        kind == "render_readiness_report" ||
        kind == "material_domain_audit" ||
        kind == "material_palette_report" ||
        kind == "material_slot_report" ||
        kind == "texture_mipmap_report" ||
        kind == "texture_contrast_report" ||
        kind == "render_cost_report") {
        mutates = false;
    } else if (        kind == "material_transfer" ||
        kind == "material_variant_synthesize" ||
        kind == "texture_resize_solve" ||
        kind == "texture_tile_repair" ||
        kind == "reference_plane_declare" ||
        kind == "material_domain_repair_pass" ||
        kind == "texture_blur_solve" ||
        kind == "texture_levels_solve" ||
        kind == "material_blend_synthesize") {
        mutates = true;
    }
    if (        kind == "material_census_report" ||
        kind == "material_compare_report" ||
        kind == "texture_census_report" ||
        kind == "texture_sample_report" ||
        kind == "texture_histogram_report" ||
        kind == "texture_tileability_report" ||
        kind == "material_energy_report" ||
        kind == "render_readiness_report" ||
        kind == "material_domain_audit" ||
        kind == "material_transfer" ||
        kind == "material_variant_synthesize" ||
        kind == "texture_resize_solve" ||
        kind == "texture_tile_repair" ||
        kind == "reference_plane_declare" ||
        kind == "material_domain_repair_pass" ||
        kind == "material_palette_report" ||
        kind == "material_slot_report" ||
        kind == "texture_mipmap_report" ||
        kind == "texture_contrast_report" ||
        kind == "render_cost_report" ||
        kind == "texture_blur_solve" ||
        kind == "texture_levels_solve" ||
        kind == "material_blend_synthesize") {
        MaterialDomainResult r;
        if (kind == "material_census_report") r = material_census_report_op(s, op);
        else if (kind == "material_compare_report") r = material_compare_report_op(s, op);
        else if (kind == "texture_census_report") r = texture_census_report_op(s, op);
        else if (kind == "texture_sample_report") r = texture_sample_report_op(s, op);
        else if (kind == "texture_histogram_report") r = texture_histogram_report_op(s, op);
        else if (kind == "texture_tileability_report") r = texture_tileability_report_op(s, op);
        else if (kind == "material_energy_report") r = material_energy_report_op(s, op);
        else if (kind == "render_readiness_report") r = render_readiness_report_op(s, op);
        else if (kind == "material_domain_audit") r = material_domain_audit_op(s, op);
        else if (kind == "material_transfer") r = material_transfer_op(s, op);
        else if (kind == "material_variant_synthesize") r = material_variant_synthesize_op(s, op);
        else if (kind == "texture_resize_solve") r = texture_resize_solve_op(s, op);
        else if (kind == "texture_tile_repair") r = texture_tile_repair_op(s, op);
        else if (kind == "reference_plane_declare") r = reference_plane_declare_op(s, op);
        else if (kind == "material_domain_repair_pass") r = material_domain_repair_pass_op(s, op);
        else if (kind == "material_palette_report") r = material_palette_report_op(s, op);
        else if (kind == "material_slot_report") r = material_slot_report_op(s, op);
        else if (kind == "texture_mipmap_report") r = texture_mipmap_report_op(s, op);
        else if (kind == "texture_contrast_report") r = texture_contrast_report_op(s, op);
        else if (kind == "render_cost_report") r = render_cost_report_op(s, op);
        else if (kind == "texture_blur_solve") r = texture_blur_solve_op(s, op);
        else if (kind == "texture_levels_solve") r = texture_levels_solve_op(s, op);
        else if (kind == "material_blend_synthesize") r = material_blend_synthesize_op(s, op);
        return from_materialdomain(r);
    }
    // v7 slice 14 — video sequencer + grease pencil domains.
    if (        kind == "seq_retiming_report" ||
        kind == "seq_transition_report" ||
        kind == "seq_render_plan_report" ||
        kind == "seq_domain_audit" ||
        kind == "stroke_census_report" ||
        kind == "stroke_geometry_report" ||
        kind == "seq_frame_stack_report" ||
        kind == "seq_channel_load_report" ||
        kind == "seq_audio_mix_report" ||
        kind == "stroke_layer_timing_report" ||
        kind == "stroke_pressure_profile_report") {
        mutates = false;
    } else if (        kind == "seq_retiming_solve" ||
        kind == "seq_transition_solve" ||
        kind == "seq_mask_attach" ||
        kind == "seq_strip_transform_solve" ||
        kind == "seq_group_shift_solve" ||
        kind == "seq_domain_repair_pass" ||
        kind == "stroke_declare" ||
        kind == "stroke_interpolate_synthesize" ||
        kind == "stroke_simplify_solve" ||
        kind == "stroke_repair_pass" ||
        kind == "seq_gap_fill_solve" ||
        kind == "seq_rendersize_solve" ||
        kind == "stroke_cap_solve" ||
        kind == "stroke_bake_transform_solve") {
        mutates = true;
    }
    if (        kind == "seq_retiming_report" ||
        kind == "seq_transition_report" ||
        kind == "seq_render_plan_report" ||
        kind == "seq_domain_audit" ||
        kind == "stroke_census_report" ||
        kind == "stroke_geometry_report" ||
        kind == "seq_retiming_solve" ||
        kind == "seq_transition_solve" ||
        kind == "seq_mask_attach" ||
        kind == "seq_strip_transform_solve" ||
        kind == "seq_group_shift_solve" ||
        kind == "seq_domain_repair_pass" ||
        kind == "stroke_declare" ||
        kind == "stroke_interpolate_synthesize" ||
        kind == "stroke_simplify_solve" ||
        kind == "stroke_repair_pass" ||
        kind == "seq_frame_stack_report" ||
        kind == "seq_channel_load_report" ||
        kind == "seq_audio_mix_report" ||
        kind == "stroke_layer_timing_report" ||
        kind == "stroke_pressure_profile_report" ||
        kind == "seq_gap_fill_solve" ||
        kind == "seq_rendersize_solve" ||
        kind == "stroke_cap_solve" ||
        kind == "stroke_bake_transform_solve") {
        SeqDomainResult r;
        if (kind == "seq_retiming_report") r = seq_retiming_report_op(s, op);
        else if (kind == "seq_transition_report") r = seq_transition_report_op(s, op);
        else if (kind == "seq_render_plan_report") r = seq_render_plan_report_op(s, op);
        else if (kind == "seq_domain_audit") r = seq_domain_audit_op(s, op);
        else if (kind == "stroke_census_report") r = stroke_census_report_op(s, op);
        else if (kind == "stroke_geometry_report") r = stroke_geometry_report_op(s, op);
        else if (kind == "seq_retiming_solve") r = seq_retiming_solve_op(s, op);
        else if (kind == "seq_transition_solve") r = seq_transition_solve_op(s, op);
        else if (kind == "seq_mask_attach") r = seq_mask_attach_op(s, op);
        else if (kind == "seq_strip_transform_solve") r = seq_strip_transform_solve_op(s, op);
        else if (kind == "seq_group_shift_solve") r = seq_group_shift_solve_op(s, op);
        else if (kind == "seq_domain_repair_pass") r = seq_domain_repair_pass_op(s, op);
        else if (kind == "stroke_declare") r = stroke_declare_op(s, op);
        else if (kind == "stroke_interpolate_synthesize") r = stroke_interpolate_synthesize_op(s, op);
        else if (kind == "stroke_simplify_solve") r = stroke_simplify_solve_op(s, op);
        else if (kind == "stroke_repair_pass") r = stroke_repair_pass_op(s, op);
        else if (kind == "seq_frame_stack_report") r = seq_frame_stack_report_op(s, op);
        else if (kind == "seq_channel_load_report") r = seq_channel_load_report_op(s, op);
        else if (kind == "seq_audio_mix_report") r = seq_audio_mix_report_op(s, op);
        else if (kind == "stroke_layer_timing_report") r = stroke_layer_timing_report_op(s, op);
        else if (kind == "stroke_pressure_profile_report") r = stroke_pressure_profile_report_op(s, op);
        else if (kind == "seq_gap_fill_solve") r = seq_gap_fill_solve_op(s, op);
        else if (kind == "seq_rendersize_solve") r = seq_rendersize_solve_op(s, op);
        else if (kind == "stroke_cap_solve") r = stroke_cap_solve_op(s, op);
        else if (kind == "stroke_bake_transform_solve") r = stroke_bake_transform_solve_op(s, op);
        return from_seqdomain(r);
    }
    // v7 slice 15 — final domains (sculpt/paint/script/manifest/table).
    if (        kind == "sculpt_accel_audit" ||
        kind == "paint_coverage_report" ||
        kind == "script_audit" ||
        kind == "script_normalize_solve" ||
        kind == "capability_manifest_audit" ||
        kind == "capability_manifest_repair" ||
        kind == "attribute_table_query" ||
        kind == "final_domain_audit" ||
        kind == "uv_projection_deviation_report" ||
        kind == "sculpt_base_drift_report" ||
        kind == "sculpt_symmetry_report" ||
        kind == "paint_palette_report" ||
        kind == "attribute_column_stats_report" ||
        kind == "attribute_outlier_report" ||
        kind == "script_dependency_report" ||
        kind == "capability_manifest_diff_report" ||
        kind == "asset_tag_audit" ||
        kind == "audio_frame_cache_report" ||
        kind == "remainder_domain_audit") {
        mutates = false;
    } else if (        kind == "sculpt_mask_cavity_declare" ||
        kind == "sculpt_mask_extract" ||
        kind == "sculpt_mask_filter_solve" ||
        kind == "sculpt_filter_solve" ||
        kind == "sculpt_pivot_solve" ||
        kind == "paint_layer_declare" ||
        kind == "paint_stencil_solve" ||
        kind == "paint_stroke_solve" ||
        kind == "uv_region_fit_solve" ||
        kind == "sculpt_symmetry_solve" ||
        kind == "paint_quantize_solve" ||
        kind == "paint_layer_blend_solve" ||
        kind == "attribute_clamp_solve") {
        mutates = true;
    }
    if (        kind == "sculpt_accel_audit" ||
        kind == "paint_coverage_report" ||
        kind == "script_audit" ||
        kind == "script_normalize_solve" ||
        kind == "capability_manifest_audit" ||
        kind == "capability_manifest_repair" ||
        kind == "attribute_table_query" ||
        kind == "final_domain_audit" ||
        kind == "sculpt_mask_cavity_declare" ||
        kind == "sculpt_mask_extract" ||
        kind == "sculpt_mask_filter_solve" ||
        kind == "sculpt_filter_solve" ||
        kind == "sculpt_pivot_solve" ||
        kind == "paint_layer_declare" ||
        kind == "paint_stencil_solve" ||
        kind == "paint_stroke_solve" ||
        kind == "uv_projection_deviation_report" ||
        kind == "sculpt_base_drift_report" ||
        kind == "sculpt_symmetry_report" ||
        kind == "paint_palette_report" ||
        kind == "attribute_column_stats_report" ||
        kind == "attribute_outlier_report" ||
        kind == "script_dependency_report" ||
        kind == "capability_manifest_diff_report" ||
        kind == "asset_tag_audit" ||
        kind == "audio_frame_cache_report" ||
        kind == "remainder_domain_audit" ||
        kind == "uv_region_fit_solve" ||
        kind == "sculpt_symmetry_solve" ||
        kind == "paint_quantize_solve" ||
        kind == "paint_layer_blend_solve" ||
        kind == "attribute_clamp_solve") {
        FinalDomainResult r;
        if (kind == "sculpt_accel_audit") r = sculpt_accel_audit_op(s, op);
        else if (kind == "paint_coverage_report") r = paint_coverage_report_op(s, op);
        else if (kind == "script_audit") r = script_audit_op(s, op);
        else if (kind == "script_normalize_solve") r = script_normalize_solve_op(s, op);
        else if (kind == "capability_manifest_audit") r = capability_manifest_audit_op(s, op);
        else if (kind == "capability_manifest_repair") r = capability_manifest_repair_op(s, op);
        else if (kind == "attribute_table_query") r = attribute_table_query_op(s, op);
        else if (kind == "final_domain_audit") r = final_domain_audit_op(s, op);
        else if (kind == "sculpt_mask_cavity_declare") r = sculpt_mask_cavity_declare_op(s, op);
        else if (kind == "sculpt_mask_extract") r = sculpt_mask_extract_op(s, op);
        else if (kind == "sculpt_mask_filter_solve") r = sculpt_mask_filter_solve_op(s, op);
        else if (kind == "sculpt_filter_solve") r = sculpt_filter_solve_op(s, op);
        else if (kind == "sculpt_pivot_solve") r = sculpt_pivot_solve_op(s, op);
        else if (kind == "paint_layer_declare") r = paint_layer_declare_op(s, op);
        else if (kind == "paint_stencil_solve") r = paint_stencil_solve_op(s, op);
        else if (kind == "paint_stroke_solve") r = paint_stroke_solve_op(s, op);
        else if (kind == "uv_projection_deviation_report") r = uv_projection_deviation_report_op(s, op);
        else if (kind == "sculpt_base_drift_report") r = sculpt_base_drift_report_op(s, op);
        else if (kind == "sculpt_symmetry_report") r = sculpt_symmetry_report_op(s, op);
        else if (kind == "paint_palette_report") r = paint_palette_report_op(s, op);
        else if (kind == "attribute_column_stats_report") r = attribute_column_stats_report_op(s, op);
        else if (kind == "attribute_outlier_report") r = attribute_outlier_report_op(s, op);
        else if (kind == "script_dependency_report") r = script_dependency_report_op(s, op);
        else if (kind == "capability_manifest_diff_report") r = capability_manifest_diff_report_op(s, op);
        else if (kind == "asset_tag_audit") r = asset_tag_audit_op(s, op);
        else if (kind == "audio_frame_cache_report") r = audio_frame_cache_report_op(s, op);
        else if (kind == "remainder_domain_audit") r = remainder_domain_audit_op(s, op);
        else if (kind == "uv_region_fit_solve") r = uv_region_fit_solve_op(s, op);
        else if (kind == "sculpt_symmetry_solve") r = sculpt_symmetry_solve_op(s, op);
        else if (kind == "paint_quantize_solve") r = paint_quantize_solve_op(s, op);
        else if (kind == "paint_layer_blend_solve") r = paint_layer_blend_solve_op(s, op);
        else if (kind == "attribute_clamp_solve") r = attribute_clamp_solve_op(s, op);
        return from_finaldomain(r);
    }
    // v6 slice 1 — animation depth.
    if (        kind == "motion_quality_report" ||
        kind == "motion_arc_report" ||
        kind == "motion_spacing_report" ||
        kind == "motion_velocity_report" ||
        kind == "motion_acceleration_report" ||
        kind == "motion_anticipation_report" ||
        kind == "motion_followthrough_report" ||
        kind == "foot_slide_report" ||
        kind == "foot_contact_report" ||
        kind == "loop_quality_report" ||
        kind == "loop_seam_report" ||
        kind == "retarget_fidelity_report" ||
        kind == "timing_chart_report" ||
        kind == "motion_hold_report" ||
        kind == "motion_symmetry_report" ||
        kind == "motion_energy_report" ||
        kind == "motion_compare" ||
        kind == "motion_audit" ||
        kind == "motion_gate") {
        mutates = false;
    } else if (        kind == "motion_smooth_repair" ||
        kind == "motion_arc_repair" ||
        kind == "motion_spacing_repair" ||
        kind == "motion_anticipation_add" ||
        kind == "motion_followthrough_add" ||
        kind == "foot_slide_repair" ||
        kind == "loop_repair" ||
        kind == "motion_retarget_apply" ||
        kind == "timing_retime" ||
        kind == "motion_hold_add" ||
        kind == "motion_ease_apply" ||
        kind == "motion_key_reduce" ||
        kind == "motion_bake_sampled" ||
        kind == "motion_mirror_clip" ||
        kind == "motion_repair_pass") {
        mutates = true;
    }
    // v5 slice 15 — cloth & soft-body quality.
    if (        kind == "cloth_body_list" ||
        kind == "cloth_body_inspect" ||
        kind == "cloth_quality_report" ||
        kind == "cloth_stretch_report" ||
        kind == "cloth_shear_report" ||
        kind == "cloth_wrinkle_report" ||
        kind == "cloth_drape_report" ||
        kind == "soft_body_volume" ||
        kind == "soft_body_report" ||
        kind == "collision_clearance" ||
        kind == "membrane_tension" ||
        kind == "membrane_flutter_report" ||
        kind == "cloth_compare" ||
        kind == "cloth_audit" ||
        kind == "cloth_gate" ||
        kind == "cloth_self_collision_report") {
        mutates = false;
    } else if (        kind == "cloth_body_create" ||
        kind == "cloth_body_remove" ||
        kind == "cloth_body_set" ||
        kind == "cloth_preset_apply" ||
        kind == "cloth_pin_set" ||
        kind == "cloth_drape_run" ||
        kind == "cloth_relax" ||
        kind == "soft_squash" ||
        kind == "soft_inflate" ||
        kind == "collision_repair" ||
        kind == "membrane_tension_set" ||
        kind == "cloth_copy" ||
        kind == "cloth_repair_pass" ||
        kind == "cloth_self_collision_resolve") {
        mutates = true;
    }
    // v6 slice 5 — vegetation & organic growth.
    if (        kind == "vegetation_list" ||
        kind == "vegetation_inspect" ||
        kind == "growth_model_report" ||
        kind == "branch_structure_report" ||
        kind == "branch_angle_report" ||
        kind == "phyllotaxis_report" ||
        kind == "canopy_report" ||
        kind == "root_structure_report" ||
        kind == "seasonal_state_report" ||
        kind == "plant_health_report" ||
        kind == "growth_rate_report" ||
        kind == "biome_fit_report" ||
        kind == "vegetation_spacing_report" ||
        kind == "light_competition_report" ||
        kind == "pruning_need_report" ||
        kind == "branch_crossing_report" ||
        kind == "vegetation_audit" ||
        kind == "vegetation_gate" ||
        kind == "vegetation_declare" ||
        kind == "vegetation_remove" ||
        kind == "vegetation_copy" ||
        kind == "vegetation_grow" ||
        kind == "vegetation_age_advance" ||
        kind == "season_set" ||
        kind == "moisture_set" ||
        kind == "vegetation_prune" ||
        kind == "branch_angle_repair" ||
        kind == "phyllotaxis_repair" ||
        kind == "canopy_thin" ||
        kind == "root_extend" ||
        kind == "vegetation_transplant" ||
        kind == "vegetation_tend" ||
        kind == "vegetation_grove_plant" ||
        kind == "vegetation_repair_pass" ||
        kind == "vegetation_light_report" ||
        kind == "vegetation_growth_step" ||
        kind == "vegetation_grove_growth_step") {
        VegetationResult r;
        if (kind == "vegetation_list") r = vegetation_list_op(s, op);
        else if (kind == "vegetation_inspect") r = vegetation_inspect_op(s, op);
        else if (kind == "growth_model_report") r = growth_model_report_op(s, op);
        else if (kind == "branch_structure_report") r = branch_structure_report_op(s, op);
        else if (kind == "branch_angle_report") r = branch_angle_report_op(s, op);
        else if (kind == "phyllotaxis_report") r = phyllotaxis_report_op(s, op);
        else if (kind == "canopy_report") r = canopy_report_op(s, op);
        else if (kind == "root_structure_report") r = root_structure_report_op(s, op);
        else if (kind == "seasonal_state_report") r = seasonal_state_report_op(s, op);
        else if (kind == "plant_health_report") r = plant_health_report_op(s, op);
        else if (kind == "growth_rate_report") r = growth_rate_report_op(s, op);
        else if (kind == "biome_fit_report") r = biome_fit_report_op(s, op);
        else if (kind == "vegetation_spacing_report") r = vegetation_spacing_report_op(s, op);
        else if (kind == "light_competition_report") r = light_competition_report_op(s, op);
        else if (kind == "pruning_need_report") r = pruning_need_report_op(s, op);
        else if (kind == "branch_crossing_report") r = branch_crossing_report_op(s, op);
        else if (kind == "vegetation_audit") r = vegetation_audit_op(s, op);
        else if (kind == "vegetation_gate") r = vegetation_gate_op(s, op);
        else if (kind == "vegetation_declare") r = vegetation_declare_op(s, op);
        else if (kind == "vegetation_remove") r = vegetation_remove_op(s, op);
        else if (kind == "vegetation_copy") r = vegetation_copy_op(s, op);
        else if (kind == "vegetation_grow") r = vegetation_grow_op(s, op);
        else if (kind == "vegetation_age_advance") r = vegetation_age_advance_op(s, op);
        else if (kind == "season_set") r = season_set_op(s, op);
        else if (kind == "moisture_set") r = moisture_set_op(s, op);
        else if (kind == "vegetation_prune") r = vegetation_prune_op(s, op);
        else if (kind == "branch_angle_repair") r = branch_angle_repair_op(s, op);
        else if (kind == "phyllotaxis_repair") r = phyllotaxis_repair_op(s, op);
        else if (kind == "canopy_thin") r = canopy_thin_op(s, op);
        else if (kind == "root_extend") r = root_extend_op(s, op);
        else if (kind == "vegetation_transplant") r = vegetation_transplant_op(s, op);
        else if (kind == "vegetation_tend") r = vegetation_tend_op(s, op);
        else if (kind == "vegetation_grove_plant") r = vegetation_grove_plant_op(s, op);
        else if (kind == "vegetation_repair_pass") r = vegetation_repair_pass_op(s, op);
        else if (kind == "vegetation_light_report") r = vegetation_light_report_op(s, op);
        else if (kind == "vegetation_growth_step") r = vegetation_growth_step_op(s, op);
        else if (kind == "vegetation_grove_growth_step") r = vegetation_grove_growth_step_op(s, op);
        return from_vegetation(r);
    }
    // v6 slice 4 — destruction & dynamics quality.
    if (        kind == "destruction_body_list" ||
        kind == "destruction_body_inspect" ||
        kind == "fracture_pattern_report" ||
        kind == "shard_report" ||
        kind == "damage_state_report" ||
        kind == "debris_budget_report" ||
        kind == "debris_coverage_report" ||
        kind == "structural_integrity_report" ||
        kind == "collapse_sequence_report" ||
        kind == "collapse_prediction_report" ||
        kind == "impact_energy_report" ||
        kind == "fracture_plausibility_report" ||
        kind == "debris_velocity_report" ||
        kind == "damage_history_report" ||
        kind == "support_load_report" ||
        kind == "destruction_audit" ||
        kind == "destruction_gate" ||
        kind == "reset_readiness_report" ||
        kind == "dynamics_stability_report" ||
        kind == "destruction_body_declare" ||
        kind == "destruction_body_remove" ||
        kind == "destruction_body_copy" ||
        kind == "fracture_generate" ||
        kind == "fracture_refine" ||
        kind == "damage_apply" ||
        kind == "debris_spawn" ||
        kind == "debris_settle" ||
        kind == "debris_prune" ||
        kind == "support_link_add" ||
        kind == "support_link_remove" ||
        kind == "collapse_sequence_set" ||
        kind == "collapse_step" ||
        kind == "fracture_repair" ||
        kind == "destruction_reset" ||
        kind == "destruction_repair_pass" ||
        kind == "debris_contact_report" ||
        kind == "debris_contact_resolve") {
        DestructionResult r;
        if (kind == "destruction_body_list") r = destruction_body_list_op(s, op);
        else if (kind == "destruction_body_inspect") r = destruction_body_inspect_op(s, op);
        else if (kind == "fracture_pattern_report") r = fracture_pattern_report_op(s, op);
        else if (kind == "shard_report") r = shard_report_op(s, op);
        else if (kind == "damage_state_report") r = damage_state_report_op(s, op);
        else if (kind == "debris_budget_report") r = debris_budget_report_op(s, op);
        else if (kind == "debris_coverage_report") r = debris_coverage_report_op(s, op);
        else if (kind == "structural_integrity_report") r = structural_integrity_report_op(s, op);
        else if (kind == "collapse_sequence_report") r = collapse_sequence_report_op(s, op);
        else if (kind == "collapse_prediction_report") r = collapse_prediction_report_op(s, op);
        else if (kind == "impact_energy_report") r = impact_energy_report_op(s, op);
        else if (kind == "fracture_plausibility_report") r = fracture_plausibility_report_op(s, op);
        else if (kind == "debris_velocity_report") r = debris_velocity_report_op(s, op);
        else if (kind == "damage_history_report") r = damage_history_report_op(s, op);
        else if (kind == "support_load_report") r = support_load_report_op(s, op);
        else if (kind == "destruction_audit") r = destruction_audit_op(s, op);
        else if (kind == "destruction_gate") r = destruction_gate_op(s, op);
        else if (kind == "reset_readiness_report") r = reset_readiness_report_op(s, op);
        else if (kind == "dynamics_stability_report") r = dynamics_stability_report_op(s, op);
        else if (kind == "destruction_body_declare") r = destruction_body_declare_op(s, op);
        else if (kind == "destruction_body_remove") r = destruction_body_remove_op(s, op);
        else if (kind == "destruction_body_copy") r = destruction_body_copy_op(s, op);
        else if (kind == "fracture_generate") r = fracture_generate_op(s, op);
        else if (kind == "fracture_refine") r = fracture_refine_op(s, op);
        else if (kind == "damage_apply") r = damage_apply_op(s, op);
        else if (kind == "debris_spawn") r = debris_spawn_op(s, op);
        else if (kind == "debris_settle") r = debris_settle_op(s, op);
        else if (kind == "debris_prune") r = debris_prune_op(s, op);
        else if (kind == "support_link_add") r = support_link_add_op(s, op);
        else if (kind == "support_link_remove") r = support_link_remove_op(s, op);
        else if (kind == "collapse_sequence_set") r = collapse_sequence_set_op(s, op);
        else if (kind == "collapse_step") r = collapse_step_op(s, op);
        else if (kind == "fracture_repair") r = fracture_repair_op(s, op);
        else if (kind == "destruction_reset") r = destruction_reset_op(s, op);
        else if (kind == "destruction_repair_pass") r = destruction_repair_pass_op(s, op);
        else if (kind == "debris_contact_report") r = debris_contact_report_op(s, op);
        else if (kind == "debris_contact_resolve") r = debris_contact_resolve_op(s, op);
        return from_destruction(r);
    }
    // v6 slice 3 — audio-reactive & performance.
    if (        kind == "audio_track_list" ||
        kind == "audio_track_inspect" ||
        kind == "audio_envelope_report" ||
        kind == "audio_beat_report" ||
        kind == "lip_sync_report" ||
        kind == "lip_sync_offset_report" ||
        kind == "viseme_coverage_report" ||
        kind == "beat_alignment_report" ||
        kind == "expression_report" ||
        kind == "expression_asymmetry_report" ||
        kind == "expression_readability_report" ||
        kind == "expression_combination_report" ||
        kind == "performance_timing_report" ||
        kind == "dialogue_overlap_report" ||
        kind == "reaction_timing_report" ||
        kind == "envelope_correlation_report" ||
        kind == "performance_audit" ||
        kind == "performance_gate" ||
        kind == "audio_track_declare" ||
        kind == "audio_track_remove" ||
        kind == "audio_track_copy" ||
        kind == "audio_wav_analyze" ||
        kind == "viseme_preset_apply" ||
        kind == "lip_sync_bake" ||
        kind == "lip_sync_repair" ||
        kind == "beat_accent_add" ||
        kind == "beat_snap_repair" ||
        kind == "expression_preset_apply" ||
        kind == "expression_symmetry_repair" ||
        kind == "expression_blend_repair" ||
        kind == "envelope_drive_bake" ||
        kind == "performance_retime" ||
        kind == "reaction_add" ||
        kind == "performance_repair_pass") {
        AudioResult r;
        if (kind == "audio_track_list") r = audio_track_list_op(s, op);
        else if (kind == "audio_track_inspect") r = audio_track_inspect_op(s, op);
        else if (kind == "audio_envelope_report") r = audio_envelope_report_op(s, op);
        else if (kind == "audio_beat_report") r = audio_beat_report_op(s, op);
        else if (kind == "lip_sync_report") r = lip_sync_report_op(s, op);
        else if (kind == "lip_sync_offset_report") r = lip_sync_offset_report_op(s, op);
        else if (kind == "viseme_coverage_report") r = viseme_coverage_report_op(s, op);
        else if (kind == "beat_alignment_report") r = beat_alignment_report_op(s, op);
        else if (kind == "expression_report") r = expression_report_op(s, op);
        else if (kind == "expression_asymmetry_report") r = expression_asymmetry_report_op(s, op);
        else if (kind == "expression_readability_report") r = expression_readability_report_op(s, op);
        else if (kind == "expression_combination_report") r = expression_combination_report_op(s, op);
        else if (kind == "performance_timing_report") r = performance_timing_report_op(s, op);
        else if (kind == "dialogue_overlap_report") r = dialogue_overlap_report_op(s, op);
        else if (kind == "reaction_timing_report") r = reaction_timing_report_op(s, op);
        else if (kind == "envelope_correlation_report") r = envelope_correlation_report_op(s, op);
        else if (kind == "performance_audit") r = performance_audit_op(s, op);
        else if (kind == "performance_gate") r = performance_gate_op(s, op);
        else if (kind == "audio_track_declare") r = audio_track_declare_op(s, op);
        else if (kind == "audio_track_remove") r = audio_track_remove_op(s, op);
        else if (kind == "audio_track_copy") r = audio_track_copy_op(s, op);
        else if (kind == "audio_wav_analyze") r = audio_wav_analyze_op(s, op);
        else if (kind == "viseme_preset_apply") r = viseme_preset_apply_op(s, op);
        else if (kind == "lip_sync_bake") r = lip_sync_bake_op(s, op);
        else if (kind == "lip_sync_repair") r = lip_sync_repair_op(s, op);
        else if (kind == "beat_accent_add") r = beat_accent_add_op(s, op);
        else if (kind == "beat_snap_repair") r = beat_snap_repair_op(s, op);
        else if (kind == "expression_preset_apply") r = expression_preset_apply_op(s, op);
        else if (kind == "expression_symmetry_repair") r = expression_symmetry_repair_op(s, op);
        else if (kind == "expression_blend_repair") r = expression_blend_repair_op(s, op);
        else if (kind == "envelope_drive_bake") r = envelope_drive_bake_op(s, op);
        else if (kind == "performance_retime") r = performance_retime_op(s, op);
        else if (kind == "reaction_add") r = reaction_add_op(s, op);
        else if (kind == "performance_repair_pass") r = performance_repair_pass_op(s, op);
        return from_audio(r);
    }
    // v6 slice 2 — environment & world building.
    if (        kind == "terrain_measure" ||
        kind == "terrain_slope_report" ||
        kind == "terrain_elevation_report" ||
        kind == "terrain_erosion_report" ||
        kind == "terrain_water_report" ||
        kind == "scatter_conformance_report" ||
        kind == "scatter_density_report" ||
        kind == "scatter_spacing_report" ||
        kind == "biome_consistency_report" ||
        kind == "biome_palette_report" ||
        kind == "path_grade_report" ||
        kind == "path_connectivity_report" ||
        kind == "world_composition_report" ||
        kind == "world_sightline_report" ||
        kind == "world_scale_report" ||
        kind == "world_compare" ||
        kind == "world_audit" ||
        kind == "world_gate" ||
        kind == "terrain_generate" ||
        kind == "terrain_erode" ||
        kind == "terrain_smooth" ||
        kind == "terrain_flatten_area" ||
        kind == "terrain_raise_area" ||
        kind == "scatter_apply" ||
        kind == "scatter_remove" ||
        kind == "scatter_repair" ||
        kind == "scatter_thin" ||
        kind == "biome_repair" ||
        kind == "path_lay" ||
        kind == "path_grade_repair" ||
        kind == "landmark_place" ||
        kind == "landmark_remove" ||
        kind == "world_preset_apply" ||
        kind == "world_repair_pass") {
        WorldResult r;
        if (kind == "terrain_measure") r = terrain_measure_op(s, op);
        else if (kind == "terrain_slope_report") r = terrain_slope_report_op(s, op);
        else if (kind == "terrain_elevation_report") r = terrain_elevation_report_op(s, op);
        else if (kind == "terrain_erosion_report") r = terrain_erosion_report_op(s, op);
        else if (kind == "terrain_water_report") r = terrain_water_report_op(s, op);
        else if (kind == "scatter_conformance_report") r = scatter_conformance_report_op(s, op);
        else if (kind == "scatter_density_report") r = scatter_density_report_op(s, op);
        else if (kind == "scatter_spacing_report") r = scatter_spacing_report_op(s, op);
        else if (kind == "biome_consistency_report") r = biome_consistency_report_op(s, op);
        else if (kind == "biome_palette_report") r = biome_palette_report_op(s, op);
        else if (kind == "path_grade_report") r = path_grade_report_op(s, op);
        else if (kind == "path_connectivity_report") r = path_connectivity_report_op(s, op);
        else if (kind == "world_composition_report") r = world_composition_report_op(s, op);
        else if (kind == "world_sightline_report") r = world_sightline_report_op(s, op);
        else if (kind == "world_scale_report") r = world_scale_report_op(s, op);
        else if (kind == "world_compare") r = world_compare_op(s, op);
        else if (kind == "world_audit") r = world_audit_op(s, op);
        else if (kind == "world_gate") r = world_gate_op(s, op);
        else if (kind == "terrain_generate") r = terrain_generate_op(s, op);
        else if (kind == "terrain_erode") r = terrain_erode_op(s, op);
        else if (kind == "terrain_smooth") r = terrain_smooth_op(s, op);
        else if (kind == "terrain_flatten_area") r = terrain_flatten_area_op(s, op);
        else if (kind == "terrain_raise_area") r = terrain_raise_area_op(s, op);
        else if (kind == "scatter_apply") r = scatter_apply_op(s, op);
        else if (kind == "scatter_remove") r = scatter_remove_op(s, op);
        else if (kind == "scatter_repair") r = scatter_repair_op(s, op);
        else if (kind == "scatter_thin") r = scatter_thin_op(s, op);
        else if (kind == "biome_repair") r = biome_repair_op(s, op);
        else if (kind == "path_lay") r = path_lay_op(s, op);
        else if (kind == "path_grade_repair") r = path_grade_repair_op(s, op);
        else if (kind == "landmark_place") r = landmark_place_op(s, op);
        else if (kind == "landmark_remove") r = landmark_remove_op(s, op);
        else if (kind == "world_preset_apply") r = world_preset_apply_op(s, op);
        else if (kind == "world_repair_pass") r = world_repair_pass_op(s, op);
        return from_world(r);
    }
    // v7 slice 5 — rigging domain intelligence.
    if (        kind == "constraint_offset_report" ||
        kind == "constraint_stack_report" ||
        kind == "pose_delta_report" ||
        kind == "ik_reach_report" ||
        kind == "ik_chain_audit" ||
        kind == "bone_path_report" ||
        kind == "bone_path_compare" ||
        kind == "bone_coverage_report" ||
        kind == "pose_snapshot_compare" ||
        kind == "bone_stretch_report" ||
        kind == "rig_domain_audit" ||
        kind == "constraint_stack_repair" ||
        kind == "pose_commit_rest" ||
        kind == "breakdown_pose_synthesize" ||
        kind == "constraint_transfer" ||
        kind == "pose_transfer" ||
        kind == "rig_domain_repair_pass") {
        RigDomainResult r;
        if (kind == "constraint_offset_report") r = constraint_offset_report_op(s, op);
        else if (kind == "constraint_stack_report") r = constraint_stack_report_op(s, op);
        else if (kind == "pose_delta_report") r = pose_delta_report_op(s, op);
        else if (kind == "ik_reach_report") r = ik_reach_report_op(s, op);
        else if (kind == "ik_chain_audit") r = ik_chain_audit_op(s, op);
        else if (kind == "bone_path_report") r = bone_path_report_op(s, op);
        else if (kind == "bone_path_compare") r = bone_path_compare_op(s, op);
        else if (kind == "bone_coverage_report") r = bone_coverage_report_op(s, op);
        else if (kind == "pose_snapshot_compare") r = pose_snapshot_compare_op(s, op);
        else if (kind == "bone_stretch_report") r = bone_stretch_report_op(s, op);
        else if (kind == "rig_domain_audit") r = rig_domain_audit_op(s, op);
        else if (kind == "constraint_stack_repair") r = constraint_stack_repair_op(s, op);
        else if (kind == "pose_commit_rest") r = pose_commit_rest_op(s, op);
        else if (kind == "breakdown_pose_synthesize") r = breakdown_pose_synthesize_op(s, op);
        else if (kind == "constraint_transfer") r = constraint_transfer_op(s, op);
        else if (kind == "pose_transfer") r = pose_transfer_op(s, op);
        else if (kind == "rig_domain_repair_pass") r = rig_domain_repair_pass_op(s, op);
        return from_rigdomain(r);
    }
    // v7 slice 6 — physics & simulation caches domain.
    if (        kind == "sim_cache_list" ||
        kind == "sim_cache_inspect" ||
        kind == "sim_cache_integrity_report" ||
        kind == "sim_cache_staleness_report" ||
        kind == "sim_cache_frame_report" ||
        kind == "sim_cache_compare" ||
        kind == "sim_cache_replay_verify" ||
        kind == "solver_state_audit" ||
        kind == "mass_property_report" ||
        kind == "momentum_energy_report" ||
        kind == "sim_budget_report" ||
        kind == "physics_domain_audit" ||
        kind == "sim_cache_bake" ||
        kind == "sim_cache_repair" ||
        kind == "sim_cache_prune" ||
        kind == "physics_domain_repair_pass" ||
        kind == "sim_cache_coverage_report" ||
        kind == "sim_cache_storage_estimate" ||
        kind == "sim_cache_determinism_report" ||
        kind == "sim_cache_temporal_report" ||
        kind == "fluid_stage_audit" ||
        kind == "dynamic_paint_audit" ||
        kind == "physics_round2_audit" ||
        kind == "rigidbody_keyframe_bake_solve") {
        SimCacheResult r;
        if (kind == "sim_cache_list") r = sim_cache_list_op(s, op);
        else if (kind == "sim_cache_inspect") r = sim_cache_inspect_op(s, op);
        else if (kind == "sim_cache_integrity_report") r = sim_cache_integrity_report_op(s, op);
        else if (kind == "sim_cache_staleness_report") r = sim_cache_staleness_report_op(s, op);
        else if (kind == "sim_cache_frame_report") r = sim_cache_frame_report_op(s, op);
        else if (kind == "sim_cache_compare") r = sim_cache_compare_op(s, op);
        else if (kind == "sim_cache_replay_verify") r = sim_cache_replay_verify_op(s, op);
        else if (kind == "solver_state_audit") r = solver_state_audit_op(s, op);
        else if (kind == "mass_property_report") r = mass_property_report_op(s, op);
        else if (kind == "momentum_energy_report") r = momentum_energy_report_op(s, op);
        else if (kind == "sim_budget_report") r = sim_budget_report_op(s, op);
        else if (kind == "physics_domain_audit") r = physics_domain_audit_op(s, op);
        else if (kind == "sim_cache_bake") r = sim_cache_bake_op(s, op);
        else if (kind == "sim_cache_repair") r = sim_cache_repair_op(s, op);
        else if (kind == "sim_cache_prune") r = sim_cache_prune_op(s, op);
        else if (kind == "physics_domain_repair_pass") r = physics_domain_repair_pass_op(s, op);
        else if (kind == "sim_cache_coverage_report") r = sim_cache_coverage_report_op(s, op);
        else if (kind == "sim_cache_storage_estimate") r = sim_cache_storage_estimate_op(s, op);
        else if (kind == "sim_cache_determinism_report") r = sim_cache_determinism_report_op(s, op);
        else if (kind == "sim_cache_temporal_report") r = sim_cache_temporal_report_op(s, op);
        else if (kind == "fluid_stage_audit") r = fluid_stage_audit_op(s, op);
        else if (kind == "dynamic_paint_audit") r = dynamic_paint_audit_op(s, op);
        else if (kind == "physics_round2_audit") r = physics_round2_audit_op(s, op);
        else if (kind == "rigidbody_keyframe_bake_solve") r = rigidbody_keyframe_bake_solve_op(s, op);
        return from_simcache(r);
    }
    // v7 slice 7 — mesh editing domain.
    if (        kind == "mesh_attribute_list" ||
        kind == "mesh_attribute_report" ||
        kind == "mesh_topology_census" ||
        kind == "mesh_valence_report" ||
        kind == "mesh_face_quality_report" ||
        kind == "mesh_edge_length_report" ||
        kind == "mesh_island_report" ||
        kind == "mesh_symmetry_report" ||
        kind == "mesh_dihedral_report" ||
        kind == "mesh_normal_deviation_report" ||
        kind == "mesh_quad_pairing_report" ||
        kind == "mesh_domain_audit" ||
        kind == "mesh_attribute_declare" ||
        kind == "mesh_attribute_convert_domain" ||
        kind == "mesh_attribute_repair" ||
        kind == "mesh_quad_reconstruct" ||
        kind == "mesh_sharp_edge_split" ||
        kind == "mesh_domain_repair_pass" ||
        kind == "mesh_corner_colour_audit" ||
        kind == "mesh_split_normal_audit" ||
        kind == "mesh_knife_projection_audit" ||
        kind == "mesh_rip_seam_audit" ||
        kind == "mesh_duplicate_vertex_audit" ||
        kind == "mesh_circularize_deviation_report" ||
        kind == "mesh_round2_audit" ||
        kind == "mesh_split_normal_repair_solve") {
        MeshDomainResult r;
        if (kind == "mesh_attribute_list") r = mesh_attribute_list_op(s, op);
        else if (kind == "mesh_attribute_report") r = mesh_attribute_report_op(s, op);
        else if (kind == "mesh_topology_census") r = mesh_topology_census_op(s, op);
        else if (kind == "mesh_valence_report") r = mesh_valence_report_op(s, op);
        else if (kind == "mesh_face_quality_report") r = mesh_face_quality_report_op(s, op);
        else if (kind == "mesh_edge_length_report") r = mesh_edge_length_report_op(s, op);
        else if (kind == "mesh_island_report") r = mesh_island_report_op(s, op);
        else if (kind == "mesh_symmetry_report") r = mesh_symmetry_report_op(s, op);
        else if (kind == "mesh_dihedral_report") r = mesh_dihedral_report_op(s, op);
        else if (kind == "mesh_normal_deviation_report") r = mesh_normal_deviation_report_op(s, op);
        else if (kind == "mesh_quad_pairing_report") r = mesh_quad_pairing_report_op(s, op);
        else if (kind == "mesh_domain_audit") r = mesh_domain_audit_op(s, op);
        else if (kind == "mesh_attribute_declare") r = mesh_attribute_declare_op(s, op);
        else if (kind == "mesh_attribute_convert_domain") r = mesh_attribute_convert_domain_op(s, op);
        else if (kind == "mesh_attribute_repair") r = mesh_attribute_repair_op(s, op);
        else if (kind == "mesh_quad_reconstruct") r = mesh_quad_reconstruct_op(s, op);
        else if (kind == "mesh_sharp_edge_split") r = mesh_sharp_edge_split_op(s, op);
        else if (kind == "mesh_domain_repair_pass") r = mesh_domain_repair_pass_op(s, op);
        else if (kind == "mesh_corner_colour_audit") r = mesh_corner_colour_audit_op(s, op);
        else if (kind == "mesh_split_normal_audit") r = mesh_split_normal_audit_op(s, op);
        else if (kind == "mesh_knife_projection_audit") r = mesh_knife_projection_audit_op(s, op);
        else if (kind == "mesh_rip_seam_audit") r = mesh_rip_seam_audit_op(s, op);
        else if (kind == "mesh_duplicate_vertex_audit") r = mesh_duplicate_vertex_audit_op(s, op);
        else if (kind == "mesh_circularize_deviation_report") r = mesh_circularize_deviation_report_op(s, op);
        else if (kind == "mesh_round2_audit") r = mesh_round2_audit_op(s, op);
        else if (kind == "mesh_split_normal_repair_solve") r = mesh_split_normal_repair_solve_op(s, op);
        return from_meshdomain(r);
    }
    // v6 slice 1 — animation depth.
    if (        kind == "motion_quality_report" ||
        kind == "motion_arc_report" ||
        kind == "motion_spacing_report" ||
        kind == "motion_velocity_report" ||
        kind == "motion_acceleration_report" ||
        kind == "motion_anticipation_report" ||
        kind == "motion_followthrough_report" ||
        kind == "foot_slide_report" ||
        kind == "foot_contact_report" ||
        kind == "loop_quality_report" ||
        kind == "loop_seam_report" ||
        kind == "retarget_fidelity_report" ||
        kind == "timing_chart_report" ||
        kind == "motion_hold_report" ||
        kind == "motion_symmetry_report" ||
        kind == "motion_energy_report" ||
        kind == "motion_compare" ||
        kind == "motion_audit" ||
        kind == "motion_gate" ||
        kind == "motion_smooth_repair" ||
        kind == "motion_arc_repair" ||
        kind == "motion_spacing_repair" ||
        kind == "motion_anticipation_add" ||
        kind == "motion_followthrough_add" ||
        kind == "foot_slide_repair" ||
        kind == "loop_repair" ||
        kind == "motion_retarget_apply" ||
        kind == "timing_retime" ||
        kind == "motion_hold_add" ||
        kind == "motion_ease_apply" ||
        kind == "motion_key_reduce" ||
        kind == "motion_bake_sampled" ||
        kind == "motion_mirror_clip" ||
        kind == "motion_repair_pass") {
        MotionResult r;
        if (kind == "motion_quality_report") r = motion_quality_report_op(s, op);
        else if (kind == "motion_arc_report") r = motion_arc_report_op(s, op);
        else if (kind == "motion_spacing_report") r = motion_spacing_report_op(s, op);
        else if (kind == "motion_velocity_report") r = motion_velocity_report_op(s, op);
        else if (kind == "motion_acceleration_report") r = motion_acceleration_report_op(s, op);
        else if (kind == "motion_anticipation_report") r = motion_anticipation_report_op(s, op);
        else if (kind == "motion_followthrough_report") r = motion_followthrough_report_op(s, op);
        else if (kind == "foot_slide_report") r = foot_slide_report_op(s, op);
        else if (kind == "foot_contact_report") r = foot_contact_report_op(s, op);
        else if (kind == "loop_quality_report") r = loop_quality_report_op(s, op);
        else if (kind == "loop_seam_report") r = loop_seam_report_op(s, op);
        else if (kind == "retarget_fidelity_report") r = retarget_fidelity_report_op(s, op);
        else if (kind == "timing_chart_report") r = timing_chart_report_op(s, op);
        else if (kind == "motion_hold_report") r = motion_hold_report_op(s, op);
        else if (kind == "motion_symmetry_report") r = motion_symmetry_report_op(s, op);
        else if (kind == "motion_energy_report") r = motion_energy_report_op(s, op);
        else if (kind == "motion_compare") r = motion_compare_op(s, op);
        else if (kind == "motion_audit") r = motion_audit_op(s, op);
        else if (kind == "motion_gate") r = motion_gate_op(s, op);
        else if (kind == "motion_smooth_repair") r = motion_smooth_repair_op(s, op);
        else if (kind == "motion_arc_repair") r = motion_arc_repair_op(s, op);
        else if (kind == "motion_spacing_repair") r = motion_spacing_repair_op(s, op);
        else if (kind == "motion_anticipation_add") r = motion_anticipation_add_op(s, op);
        else if (kind == "motion_followthrough_add") r = motion_followthrough_add_op(s, op);
        else if (kind == "foot_slide_repair") r = foot_slide_repair_op(s, op);
        else if (kind == "loop_repair") r = loop_repair_op(s, op);
        else if (kind == "motion_retarget_apply") r = motion_retarget_apply_op(s, op);
        else if (kind == "timing_retime") r = timing_retime_op(s, op);
        else if (kind == "motion_hold_add") r = motion_hold_add_op(s, op);
        else if (kind == "motion_ease_apply") r = motion_ease_apply_op(s, op);
        else if (kind == "motion_key_reduce") r = motion_key_reduce_op(s, op);
        else if (kind == "motion_bake_sampled") r = motion_bake_sampled_op(s, op);
        else if (kind == "motion_mirror_clip") r = motion_mirror_clip_op(s, op);
        else if (kind == "motion_repair_pass") r = motion_repair_pass_op(s, op);
        return from_motion(r);
    }
    // v5 slice 15 — cloth & soft-body quality.
    if (        kind == "cloth_body_list" ||
        kind == "cloth_body_inspect" ||
        kind == "cloth_quality_report" ||
        kind == "cloth_stretch_report" ||
        kind == "cloth_shear_report" ||
        kind == "cloth_wrinkle_report" ||
        kind == "cloth_drape_report" ||
        kind == "soft_body_volume" ||
        kind == "soft_body_report" ||
        kind == "collision_clearance" ||
        kind == "membrane_tension" ||
        kind == "membrane_flutter_report" ||
        kind == "cloth_compare" ||
        kind == "cloth_audit" ||
        kind == "cloth_gate" ||
        kind == "cloth_body_create" ||
        kind == "cloth_body_remove" ||
        kind == "cloth_body_set" ||
        kind == "cloth_preset_apply" ||
        kind == "cloth_pin_set" ||
        kind == "cloth_drape_run" ||
        kind == "cloth_relax" ||
        kind == "soft_squash" ||
        kind == "soft_inflate" ||
        kind == "collision_repair" ||
        kind == "membrane_tension_set" ||
        kind == "cloth_copy" ||
        kind == "cloth_repair_pass" ||
        kind == "cloth_self_collision_report" ||
        kind == "cloth_self_collision_resolve") {
        ClothResult r;
        if (kind == "cloth_body_list") r = cloth_body_list_op(s, op);
        else if (kind == "cloth_body_inspect") r = cloth_body_inspect_op(s, op);
        else if (kind == "cloth_quality_report") r = cloth_quality_report_op(s, op);
        else if (kind == "cloth_stretch_report") r = cloth_stretch_report_op(s, op);
        else if (kind == "cloth_shear_report") r = cloth_shear_report_op(s, op);
        else if (kind == "cloth_wrinkle_report") r = cloth_wrinkle_report_op(s, op);
        else if (kind == "cloth_drape_report") r = cloth_drape_report_op(s, op);
        else if (kind == "soft_body_volume") r = soft_body_volume_op(s, op);
        else if (kind == "soft_body_report") r = soft_body_report_op(s, op);
        else if (kind == "collision_clearance") r = collision_clearance_op(s, op);
        else if (kind == "membrane_tension") r = membrane_tension_op(s, op);
        else if (kind == "membrane_flutter_report") r = membrane_flutter_report_op(s, op);
        else if (kind == "cloth_compare") r = cloth_compare_op(s, op);
        else if (kind == "cloth_audit") r = cloth_audit_op(s, op);
        else if (kind == "cloth_gate") r = cloth_gate_op(s, op);
        else if (kind == "cloth_body_create") r = cloth_body_create_op(s, op);
        else if (kind == "cloth_body_remove") r = cloth_body_remove_op(s, op);
        else if (kind == "cloth_body_set") r = cloth_body_set_op(s, op);
        else if (kind == "cloth_preset_apply") r = cloth_preset_apply_op(s, op);
        else if (kind == "cloth_pin_set") r = cloth_pin_set_op(s, op);
        else if (kind == "cloth_drape_run") r = cloth_drape_run_op(s, op);
        else if (kind == "cloth_relax") r = cloth_relax_op(s, op);
        else if (kind == "soft_squash") r = soft_squash_op(s, op);
        else if (kind == "soft_inflate") r = soft_inflate_op(s, op);
        else if (kind == "collision_repair") r = collision_repair_op(s, op);
        else if (kind == "membrane_tension_set") r = membrane_tension_set_op(s, op);
        else if (kind == "cloth_copy") r = cloth_copy_op(s, op);
        else if (kind == "cloth_repair_pass") r = cloth_repair_pass_op(s, op);
        else if (kind == "cloth_self_collision_report") r = cloth_self_collision_report_op(s, op);
        else if (kind == "cloth_self_collision_resolve") r = cloth_self_collision_resolve_op(s, op);
        else { if (mutates) doc.undo.pop_back(); return fail("unknown op: " + kind); }
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_cloth(r);
    }
    // v5 slice 14 — hair, fur & grooming intelligence.
    if (        kind == "groom_field_list" ||
        kind == "groom_field_inspect" ||
        kind == "groom_coverage_report" ||
        kind == "groom_flow_report" ||
        kind == "groom_density_report" ||
        kind == "groom_bald_report" ||
        kind == "groom_direction_break_report" ||
        kind == "groom_state_report" ||
        kind == "groom_silhouette_report" ||
        kind == "groom_shell_report" ||
        kind == "groom_compare" ||
        kind == "groom_audit" ||
        kind == "groom_gate" ||
        kind == "strand_census_report" ||
        kind == "strand_material_audit" ||
        kind == "hair_card_readiness_report" ||
        kind == "strand_density_report" ||
        kind == "hair_card_uv_report" ||
        kind == "hair_card_render_verify" ||
        kind == "strand_cost_report") {
        mutates = false;
    } else if (        kind == "groom_field_create" ||
        kind == "groom_field_remove" ||
        kind == "groom_field_set" ||
        kind == "groom_target_set" ||
        kind == "groom_preset_apply" ||
        kind == "groom_state_apply" ||
        kind == "groom_flow_align" ||
        kind == "groom_density_equalize" ||
        kind == "groom_bald_repair" ||
        kind == "groom_length_set" ||
        kind == "groom_blend" ||
        kind == "groom_copy" ||
        kind == "fur_shell_bake" ||
        kind == "fur_fin_bake" ||
        kind == "groom_repair_pass" ||
        kind == "strand_material_share_solve" ||
        kind == "hair_card_material_solve" ||
        kind == "strand_detach_solve" ||
        kind == "hair_card_generate_solve" ||
        kind == "strand_batch_solve" ||
        kind == "strand_lod_solve") {
        mutates = true;
    }
    // v5 slice 14 — hair, fur & grooming intelligence.
    if (        kind == "groom_field_list" ||
        kind == "groom_field_inspect" ||
        kind == "groom_coverage_report" ||
        kind == "groom_flow_report" ||
        kind == "groom_density_report" ||
        kind == "groom_bald_report" ||
        kind == "groom_direction_break_report" ||
        kind == "groom_state_report" ||
        kind == "groom_silhouette_report" ||
        kind == "groom_shell_report" ||
        kind == "groom_compare" ||
        kind == "groom_audit" ||
        kind == "groom_gate" ||
        kind == "groom_field_create" ||
        kind == "groom_field_remove" ||
        kind == "groom_field_set" ||
        kind == "groom_target_set" ||
        kind == "groom_preset_apply" ||
        kind == "groom_state_apply" ||
        kind == "groom_flow_align" ||
        kind == "groom_density_equalize" ||
        kind == "groom_bald_repair" ||
        kind == "groom_length_set" ||
        kind == "groom_blend" ||
        kind == "groom_copy" ||
        kind == "fur_shell_bake" ||
        kind == "fur_fin_bake" ||
        kind == "groom_repair_pass" ||
        kind == "strand_census_report" ||
        kind == "strand_material_audit" ||
        kind == "hair_card_readiness_report" ||
        kind == "strand_density_report" ||
        kind == "strand_material_share_solve" ||
        kind == "hair_card_material_solve" ||
        kind == "strand_detach_solve" ||
        kind == "hair_card_generate_solve" ||
        kind == "hair_card_uv_report" ||
        kind == "hair_card_render_verify" ||
        kind == "strand_batch_solve" ||
        kind == "strand_cost_report" ||
        kind == "strand_lod_solve") {
        GroomResult r;
        if (kind == "groom_field_list") r = groom_field_list_op(s, op);
        else if (kind == "groom_field_inspect") r = groom_field_inspect_op(s, op);
        else if (kind == "groom_coverage_report") r = groom_coverage_report_op(s, op);
        else if (kind == "groom_flow_report") r = groom_flow_report_op(s, op);
        else if (kind == "groom_density_report") r = groom_density_report_op(s, op);
        else if (kind == "groom_bald_report") r = groom_bald_report_op(s, op);
        else if (kind == "groom_direction_break_report") r = groom_direction_break_report_op(s, op);
        else if (kind == "groom_state_report") r = groom_state_report_op(s, op);
        else if (kind == "groom_silhouette_report") r = groom_silhouette_report_op(s, op);
        else if (kind == "groom_shell_report") r = groom_shell_report_op(s, op);
        else if (kind == "groom_compare") r = groom_compare_op(s, op);
        else if (kind == "groom_audit") r = groom_audit_op(s, op);
        else if (kind == "groom_gate") r = groom_gate_op(s, op);
        else if (kind == "groom_field_create") r = groom_field_create_op(s, op);
        else if (kind == "groom_field_remove") r = groom_field_remove_op(s, op);
        else if (kind == "groom_field_set") r = groom_field_set_op(s, op);
        else if (kind == "groom_target_set") r = groom_target_set_op(s, op);
        else if (kind == "groom_preset_apply") r = groom_preset_apply_op(s, op);
        else if (kind == "groom_state_apply") r = groom_state_apply_op(s, op);
        else if (kind == "groom_flow_align") r = groom_flow_align_op(s, op);
        else if (kind == "groom_density_equalize") r = groom_density_equalize_op(s, op);
        else if (kind == "groom_bald_repair") r = groom_bald_repair_op(s, op);
        else if (kind == "groom_length_set") r = groom_length_set_op(s, op);
        else if (kind == "groom_blend") r = groom_blend_op(s, op);
        else if (kind == "groom_copy") r = groom_copy_op(s, op);
        else if (kind == "fur_shell_bake") r = fur_shell_bake_op(s, op);
        else if (kind == "fur_fin_bake") r = fur_fin_bake_op(s, op);
        else if (kind == "groom_repair_pass") r = groom_repair_pass_op(s, op);
        else if (kind == "strand_census_report") r = strand_census_report_op(s, op);
        else if (kind == "strand_material_audit") r = strand_material_audit_op(s, op);
        else if (kind == "hair_card_readiness_report") r = hair_card_readiness_report_op(s, op);
        else if (kind == "strand_density_report") r = strand_density_report_op(s, op);
        else if (kind == "strand_material_share_solve") r = strand_material_share_solve_op(s, op);
        else if (kind == "hair_card_material_solve") r = hair_card_material_solve_op(s, op);
        else if (kind == "strand_detach_solve") r = strand_detach_solve_op(s, op);
        else if (kind == "hair_card_generate_solve") r = hair_card_generate_solve_op(s, op);
        else if (kind == "hair_card_uv_report") r = hair_card_uv_report_op(s, op);
        else if (kind == "hair_card_render_verify") r = hair_card_render_verify_op(s, op);
        else if (kind == "strand_batch_solve") r = strand_batch_solve_op(s, op);
        else if (kind == "strand_cost_report") r = strand_cost_report_op(s, op);
        else if (kind == "strand_lod_solve") r = strand_lod_solve_op(s, op);
        else { if (mutates) doc.undo.pop_back(); return fail("unknown op: " + kind); }
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_groom(r);
    }
    // v5 slice 13 — neural depth.
    if (        kind == "neural_brief_inspect" ||
        kind == "neural_brief_list" ||
        kind == "neural_prompt_compile" ||
        kind == "neural_seed_plan" ||
        kind == "neural_conformance_report" ||
        kind == "neural_palette_report" ||
        kind == "neural_pattern_report" ||
        kind == "neural_detail_scale_report" ||
        kind == "neural_defect_report" ||
        kind == "neural_style_score" ||
        kind == "neural_variation_rank" ||
        kind == "neural_variation_compare" ||
        kind == "generation_provenance" ||
        kind == "neural_repro_check" ||
        kind == "neural_gate" ||
        kind == "neural_audit") {
        mutates = false;
    } else if (        kind == "neural_brief_create" ||
        kind == "neural_brief_remove" ||
        kind == "neural_texture_direct" ||
        kind == "neural_style_transfer_measured" ||
        kind == "neural_variation_set" ||
        kind == "neural_variation_select" ||
        kind == "neural_inpaint_repair" ||
        kind == "neural_texture_grade" ||
        kind == "neural_seam_repair" ||
        kind == "neural_provenance_record" ||
        kind == "neural_gate_record" ||
        kind == "neural_repair_pass") {
        mutates = true;
    }
    // v5 slice 13 — neural depth.
    if (        kind == "neural_brief_inspect" ||
        kind == "neural_brief_list" ||
        kind == "neural_prompt_compile" ||
        kind == "neural_seed_plan" ||
        kind == "neural_conformance_report" ||
        kind == "neural_palette_report" ||
        kind == "neural_pattern_report" ||
        kind == "neural_detail_scale_report" ||
        kind == "neural_defect_report" ||
        kind == "neural_style_score" ||
        kind == "neural_variation_rank" ||
        kind == "neural_variation_compare" ||
        kind == "generation_provenance" ||
        kind == "neural_repro_check" ||
        kind == "neural_gate" ||
        kind == "neural_audit" ||
        kind == "neural_brief_create" ||
        kind == "neural_brief_remove" ||
        kind == "neural_texture_direct" ||
        kind == "neural_style_transfer_measured" ||
        kind == "neural_variation_set" ||
        kind == "neural_variation_select" ||
        kind == "neural_inpaint_repair" ||
        kind == "neural_texture_grade" ||
        kind == "neural_seam_repair" ||
        kind == "neural_provenance_record" ||
        kind == "neural_gate_record" ||
        kind == "neural_repair_pass") {
        NeuralDepthResult r;
        if (kind == "neural_brief_inspect") r = neural_brief_inspect_op(s, op);
        else if (kind == "neural_brief_list") r = neural_brief_list_op(s, op);
        else if (kind == "neural_prompt_compile") r = neural_prompt_compile_op(s, op);
        else if (kind == "neural_seed_plan") r = neural_seed_plan_op(s, op);
        else if (kind == "neural_conformance_report") r = neural_conformance_report_op(s, op);
        else if (kind == "neural_palette_report") r = neural_palette_report_op(s, op);
        else if (kind == "neural_pattern_report") r = neural_pattern_report_op(s, op);
        else if (kind == "neural_detail_scale_report") r = neural_detail_scale_report_op(s, op);
        else if (kind == "neural_defect_report") r = neural_defect_report_op(s, op);
        else if (kind == "neural_style_score") r = neural_style_score_op(s, op);
        else if (kind == "neural_variation_rank") r = neural_variation_rank_op(s, op);
        else if (kind == "neural_variation_compare") r = neural_variation_compare_op(s, op);
        else if (kind == "generation_provenance") r = generation_provenance_op(s, op);
        else if (kind == "neural_repro_check") r = neural_repro_check_op(s, op);
        else if (kind == "neural_gate") r = neural_gate_op(s, op);
        else if (kind == "neural_audit") r = neural_audit_op(s, op);
        else if (kind == "neural_brief_create") r = neural_brief_create_op(s, op);
        else if (kind == "neural_brief_remove") r = neural_brief_remove_op(s, op);
        else if (kind == "neural_texture_direct") r = neural_texture_direct_op(s, op);
        else if (kind == "neural_style_transfer_measured") r = neural_style_transfer_measured_op(s, op);
        else if (kind == "neural_variation_set") r = neural_variation_set_op(s, op);
        else if (kind == "neural_variation_select") r = neural_variation_select_op(s, op);
        else if (kind == "neural_inpaint_repair") r = neural_inpaint_repair_op(s, op);
        else if (kind == "neural_texture_grade") r = neural_texture_grade_op(s, op);
        else if (kind == "neural_seam_repair") r = neural_seam_repair_op(s, op);
        else if (kind == "neural_provenance_record") r = neural_provenance_record_op(s, op);
        else if (kind == "neural_gate_record") r = neural_gate_record_op(s, op);
        else if (kind == "neural_repair_pass") r = neural_repair_pass_op(s, op);
        else { if (mutates) doc.undo.pop_back(); return fail("unknown op: " + kind); }
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_neuraldepth(r);
    }
    // v5 slice 12 — interop verification + scene/lighting intelligence.
    if (        kind == "interop_roundtrip" ||
        kind == "interop_loss_report" ||
        kind == "engine_profile_list" ||
        kind == "engine_profile_check" ||
        kind == "scene_composition_report" ||
        kind == "focal_hierarchy_report" ||
        kind == "sight_line_report" ||
        kind == "scale_consistency_report" ||
        kind == "lighting_coverage_report" ||
        kind == "lighting_contrast_report" ||
        kind == "lighting_shadow_report" ||
        kind == "lighting_score" ||
        kind == "camera_framing_check" ||
        kind == "shot_list_check" ||
        kind == "framing_suggest" ||
        kind == "scene_audit" ||
        kind == "scene_gate") {
        mutates = false;
    } else if (        kind == "lighting_three_point" ||
        kind == "lighting_design_pass" ||
        kind == "lighting_balance" ||
        kind == "lighting_rig_remove" ||
        kind == "camera_frame_subject" ||
        kind == "shot_list_apply" ||
        kind == "composition_arrange" ||
        kind == "focal_emphasize" ||
        kind == "interop_prepare" ||
        kind == "interop_bake_detail" ||
        kind == "scene_repair_pass") {
        mutates = true;
    }
    // v5 slice 3 — agent protocol depth + domain verification.
    // Digest/status/receipt/negotiate/conflicts and the check/gate
    // triad members read only; the rest store state or repair.
    if (kind == "session_digest" || kind == "txn_status" ||
        kind == "idem_receipt" || kind == "cap_negotiate" ||
        kind == "work_status" || kind == "touch_conflicts" ||
        kind == "verify_rig_check" || kind == "verify_rig_gate" ||
        kind == "verify_anim_check" || kind == "verify_anim_gate" ||
        kind == "verify_material_check" ||
        kind == "verify_material_gate" ||
        kind == "verify_physics_check" || kind == "verify_physics_gate" ||
        kind == "verify_seq_check" || kind == "verify_seq_gate") {
        mutates = false;
    } else if (kind.rfind("session_", 0) == 0 ||
               kind.rfind("txn_", 0) == 0 || kind.rfind("idem_", 0) == 0 ||
               kind.rfind("work_", 0) == 0 ||
               kind == "presence_heartbeat" ||
               kind == "verify_rig_repair" ||
               kind == "verify_anim_repair" ||
               kind == "verify_material_repair" ||
               kind == "verify_physics_repair" ||
               kind == "verify_seq_repair") {
        mutates = true;
    }
    // Family D enforcement: a held write lock or lease, or a
    // read-only session, blocks a mutating op before it runs (and
    // before any undo entry is pushed).
    // Family G conditional mutation: geo_budget_allocate pushes undo
    // only when it actually applies the plan.
    if (kind == "geo_budget_allocate")
        mutates = op.value("apply", false);
    if (mutates) {
        std::string block_reason;
        if (protocol_blocks_write(s, op, block_reason)) return fail(block_reason);
    }
    if (mutates) doc.push_undo();

    if (kind == "create") {
        std::string prims = require_str(op, "primitive", "cube");
        PrimType prim;
        // P13 slice 4 — Family D namespace: a create with a
        // "namespace" field prefixes the node name (and the mesh
        // name, so the two stay equal), and the namespace must be
        // registered first.
        std::string ns_prefix;
        if (op.contains("namespace")) {
            if (!op["namespace"].is_string() || op["namespace"].get<std::string>().empty()) {
                if (mutates) doc.undo.pop_back();
                return fail("create: 'namespace' must be a non-empty string");
            }
            const std::string ns = op["namespace"].get<std::string>();
            bool registered = false;
            for (const auto& n : s.protocol.namespaces)
                if (n.is_string() && n.get<std::string>() == ns) registered = true;
            if (!registered) {
                if (mutates) doc.undo.pop_back();
                return fail("create: unknown namespace '" + ns +
                            "' (fix: proto_namespace create '" + ns + "')");
            }
            ns_prefix = ns + "/";
        }
        if (!parse_prim(prims, prim)) {
            if (prims == "camera") {
                Node n;
                n.type = NodeType::Camera;
                n.name = ns_prefix + require_str(op, "name", "Camera");
                n.translation = require_vec3(op, "translation", {4, 3, 5});
                n.rotation_deg = require_vec3(op, "rotation", {-20, 35, 0});
                n.fov_deg = require_f(op, "fov", 50);
                int i = s.add_node(n);
                s.active_camera = i;
                s.selection = i;
                return ok("created camera " + s.nodes[i].name);
            }
            if (prims == "light" || prims == "sun" || prims == "point" || prims == "spot") {
                Node n;
                n.type = NodeType::Light;
                n.name = ns_prefix + require_str(op, "name",
                                                 prims == "point"   ? "Point"
                                                 : prims == "spot" ? "Spot"
                                                                  : "Sun");
                n.light = prims == "point"   ? LightType::Point
                          : prims == "spot" ? LightType::Spot
                                            : LightType::Sun;
                n.translation = require_vec3(op, "translation", {0, 3, 0});
                n.rotation_deg = require_vec3(op, "rotation", {-50, 30, 0});
                n.light_color = require_vec3(op, "albedo", n.light_color);
                n.light_intensity = require_f(op, "intensity", 1);
                n.light_range = require_f(op, "range", 0);
                n.light_angle_deg = require_f(op, "angle", 60);
                if (n.light_intensity < 0)
                    return fail("create light: intensity must be >= 0, got " +
                                std::to_string(n.light_intensity));
                if (n.light_range < 0)
                    return fail("create light: range must be >= 0 (0 = unlimited), got " +
                                std::to_string(n.light_range));
                if (n.light_angle_deg < 1 || n.light_angle_deg > 180)
                    return fail("create light: angle must be 1..180 degrees, got " +
                                std::to_string(n.light_angle_deg));
                int i = s.add_node(n);
                s.selection = i;
                return ok("created light " + s.nodes[i].name);
            }
            if (prims == "empty") {
                Node n;
                n.type = NodeType::Empty;
                n.name = ns_prefix + require_str(op, "name", "Empty");
                n.translation = require_vec3(op, "translation");
                int i = s.add_node(n);
                s.selection = i;
                return ok("created empty " + s.nodes[i].name);
            }
            if (prims == "bone") {
                // Bones previously only arrived by importing a rigged glTF or
                // FBX, which left `parent`, `pose`, `ik` and `skin` unusable on a
                // built scene and untestable without a fixture file.
                Node n;
                n.type = NodeType::Bone;
                n.name = ns_prefix + require_str(op, "name", "Bone");
                n.translation = require_vec3(op, "translation");
                n.rotation_deg = require_vec3(op, "rotation");
                n.scale = require_vec3(op, "scale", {1, 1, 1});
                n.bone_length = require_f(op, "bone_length", 0.2f);
                int i = s.add_node(n);
                if (op.contains("parent")) {
                    const std::string pn = require_str(op, "parent", "");
                    const int pi = s.find_node(pn);
                    if (pi < 0 || static_cast<size_t>(pi) >= s.nodes.size() ||
                        s.nodes[static_cast<size_t>(pi)].type != NodeType::Bone) {
                        return fail("create bone: parent '" + pn + "' is not a bone node");
                    }
                    if (pi == i) return fail("create bone: a bone cannot be its own parent");
                    s.nodes[i].parent = pi;
                }
                s.selection = i;
                return ok("created bone " + s.nodes[i].name);
            }
            if (mutates) doc.undo_once();
            return fail("unknown primitive '" + prims + "'");
        }
        Vec3 size = require_vec3(op, "size", {1, 1, 1});
        if (prim == PrimType::Plane && size.z == 1 && size.x != 1) size.z = size.x;
        Mesh mesh = make_primitive(prim, size, static_cast<int>(require_f(op, "segments", 24)));
        // Curved primitives are smooth-shaded, flat ones are not. This is not
        // only cosmetic: mesh_sync_render welds on (position, normal, uv), so a
        // flat-shaded sphere cannot share a single vertex and exports as a
        // topologically open surface -- 18% of its edges shared when measured.
        // A sphere is smooth, and it should also be one connected mesh.
        const bool curved = prim == PrimType::Sphere || prim == PrimType::Cylinder ||
                            prim == PrimType::Cone || prim == PrimType::Torus;
        mesh.smooth = curved;
        s.meshes.push_back(std::move(mesh));
        int mi = static_cast<int>(s.meshes.size()) - 1;
        Vec3 albedo = require_vec3(op, "albedo", {0.72f, 0.73f, 0.76f});
        int mati = add_material(s, albedo);
        if (op.contains("roughness")) s.materials[mati].roughness = require_f(op, "roughness", 0.45f);
        if (op.contains("metallic")) s.materials[mati].metallic = require_f(op, "metallic", 0);
        if (op.contains("sss")) {
            const float v = require_f(op, "sss", 0.0f);
            if (v < 0.0f || v > 1.0f) {
                if (mutates) doc.undo_once();
                return fail("create: sss must be 0..1, got " + std::to_string(v));
            }
            s.materials[mati].sss = v;
        }
        if (op.contains("sss_scale")) {
            const float v = require_f(op, "sss_scale", 0.2f);
            if (!(v > 0.0f)) {
                if (mutates) doc.undo_once();
                return fail("create: sss_scale must be > 0, got " + std::to_string(v));
            }
            s.materials[mati].sss_scale = v;
        }
        {
            std::string terr;
            if (!apply_transmission_fields(s.materials[mati], op, terr,
                                           "create")) {
                if (mutates) doc.undo_once();
                return fail(terr);
            }
        }
        Node n;
        n.type = NodeType::Mesh;
        n.name = require_str(op, "name", prim_name(prim));
        if (!n.name.empty()) n.name[0] = static_cast<char>(std::toupper(n.name[0]));
        n.name = ns_prefix + n.name;
        // Keep the mesh name equal to the node name under a
        // namespace; without one the mesh keeps the primitive name,
        // exactly as before.
        if (!ns_prefix.empty()) s.meshes[mi].name = n.name;
        n.mesh = mi;
        n.material = mati;
        n.translation = require_vec3(op, "translation");
        n.rotation_deg = require_vec3(op, "rotation");
        n.scale = require_vec3(op, "scale", {1, 1, 1});
        int i = s.add_node(n);
        s.selection = i;
        s.edit_mode = EditMode::Object;
        s.face_sel.clear();
        s.edge_sel.clear();
        return ok("created " + s.nodes[i].name);
    }

    if (kind == "delete") {
        int i = resolve_node(s, op);
        if (i < 0) return fail("delete: no target");
        std::string name = s.nodes[i].name;
        s.remove_node_at(i);
        return ok("deleted " + name);
    }

    if (kind == "duplicate") {
        int i = resolve_node(s, op);
        if (i < 0) return fail("duplicate: no target");
        Node n = s.nodes[i];
        n.id = 0;
        n.name = require_str(op, "name", n.name);
        n.translation.x += 1.0f;
        int ni = s.add_node(n);
        s.selection = ni;
        return ok("duplicated " + s.nodes[ni].name);
    }

    if (kind == "rename") {
        int i = resolve_node(s, op);
        if (i < 0) return fail("rename: no target");
        std::string nn = require_str(op, "to", require_str(op, "new_name"));
        if (nn.empty()) return fail("rename: missing to");
        s.nodes[i].name = s.unique_name(nn);
        return ok("renamed " + s.nodes[i].name);
    }

    if (kind == "select") {
        if (op.contains("target") && (op["target"] == "none" || op["target"] == "")) {
            s.selection = -1;
            return ok("cleared selection");
        }
        int i = resolve_node(s, op);
        if (i < 0) return fail("select: not found");
        s.selection = i;
        s.edit_mode = EditMode::Object;
        s.face_sel.clear();
        s.edge_sel.clear();
        s.vert_sel.clear();
        return ok("selected " + s.nodes[i].name);
    }

    if (kind == "mode") {
        std::string md = require_str(op, "mode", "object");
        if (md == "face" || md == "faces") s.edit_mode = EditMode::Face;
        else if (md == "edge" || md == "edges") s.edit_mode = EditMode::Edge;
        else if (md == "vert" || md == "vertex" || md == "verts" || md == "vertices")
            s.edit_mode = EditMode::Vert;
        else {
            s.edit_mode = EditMode::Object;
            s.face_sel.clear();
            s.edge_sel.clear();
            s.vert_sel.clear();
        }
        return ok(std::string("mode ") + edit_mode_name(s.edit_mode));
    }

    if (kind == "select_faces") {
        int i = resolve_node(s, op);
        if (i < 0) i = s.selection;
        if (i < 0) return fail("select_faces: no mesh");
        s.selection = i;
        Node& n = s.nodes[i];
        if (n.mesh < 0) return fail("select_faces: not a mesh");
        Mesh& mesh = s.meshes[n.mesh];
        mesh_ensure_faces(mesh);
        std::vector<int> faces;
        if (op.contains("region") && op["region"].is_string()) {
            faces = faces_matching(mesh, op["region"].get<std::string>());
        } else if (op.contains("faces") && op["faces"].is_array()) {
            for (const auto& x : op["faces"]) {
                if (x.is_number_integer()) faces.push_back(x.get<int>());
            }
        }
        s.edit_mode = EditMode::Face;
        s.face_sel = std::move(faces);
        s.edge_sel.clear();
        s.vert_sel.clear();
        return ok("selected " + std::to_string(s.face_sel.size()) + " faces on " + n.name);
    }

    if (kind == "select_edges") {
        Mesh* mesh = nullptr;
        int i = resolve_node(s, op);
        if (i < 0) i = s.selection;
        if (i >= 0) s.selection = i;
        mesh = s.selected_mesh();
        if (!mesh) return fail("select_edges: no mesh");
        mesh_ensure_faces(*mesh);
        std::vector<Edge> edges;
        if (op.contains("region") && op["region"].is_string()) {
            auto faces = faces_matching(*mesh, op["region"].get<std::string>());
            edges = edges_of_faces(*mesh, faces);
        } else if (op.contains("axis") && op["axis"].is_string()) {
            Vec3 ax;
            if (parse_axis(op["axis"].get<std::string>(), ax)) {
                Edge e = pick_edge_axis(*mesh, ax);
                edges = edge_loop(*mesh, e);
            }
        } else if (op.contains("edges") && op["edges"].is_array()) {
            for (const auto& x : op["edges"]) {
                Edge e = edge_from_json(x);
                if (e.a != e.b) edges.push_back(e);
            }
        }
        s.edit_mode = EditMode::Edge;
        s.edge_sel = std::move(edges);
        s.face_sel.clear();
        s.vert_sel.clear();
        return ok("selected " + std::to_string(s.edge_sel.size()) + " edges");
    }

    if (kind == "select_edge_loop" || kind == "select_edge_ring") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("edge loop: no mesh");
        mesh_ensure_faces(*mesh);
        Edge seed{};
        if (op.contains("edge")) seed = edge_from_json(op["edge"]);
        else if (!s.edge_sel.empty()) seed = s.edge_sel[0];
        else if (op.contains("region") && op["region"].is_string()) {
            auto faces = faces_matching(*mesh, op["region"].get<std::string>());
            auto es = edges_of_faces(*mesh, faces);
            if (!es.empty()) seed = es[0];
        } else if (op.contains("axis") && op["axis"].is_string()) {
            Vec3 ax;
            if (parse_axis(op["axis"].get<std::string>(), ax)) seed = pick_edge_axis(*mesh, ax);
        }
        if (seed.a == seed.b && seed.a == 0) {
            if (!mesh->faces.empty() && mesh->faces[0].v.size() >= 2)
                seed = make_edge(mesh->faces[0].v[0], mesh->faces[0].v[1]);
        }
        auto got = (kind == "select_edge_ring") ? edge_ring(*mesh, seed) : edge_loop(*mesh, seed);
        s.edit_mode = EditMode::Edge;
        s.edge_sel = std::move(got);
        s.face_sel.clear();
        s.vert_sel.clear();
        return ok(std::string(kind == "select_edge_ring" ? "ring " : "loop ") +
                  std::to_string(s.edge_sel.size()) + " edges");
    }

    if (kind == "select_verts" || kind == "select_vertices") {
        Mesh* mesh = s.selected_mesh();
        int i = resolve_node(s, op);
        if (i < 0) i = s.selection;
        if (i >= 0) s.selection = i;
        mesh = s.selected_mesh();
        if (!mesh) return fail("select_verts: no mesh");
        mesh_ensure_faces(*mesh);
        std::vector<uint32_t> verts;
        if (op.contains("region") && op["region"].is_string()) {
            verts = verts_matching(*mesh, op["region"].get<std::string>());
        } else if (op.contains("verts") && op["verts"].is_array()) {
            for (const auto& x : op["verts"]) {
                if (x.is_number()) {
                    if (x.is_number_float()) verts.push_back(uint32_t(x.get<float>()));
                    else verts.push_back(x.get<uint32_t>());
                }
            }
        } else if (!s.face_sel.empty()) {
            verts = verts_of_faces(*mesh, s.face_sel);
        } else if (!s.edge_sel.empty()) {
            std::set<uint32_t> u;
            for (Edge e : s.edge_sel) {
                u.insert(e.a);
                u.insert(e.b);
            }
            verts.assign(u.begin(), u.end());
        }
        s.edit_mode = EditMode::Vert;
        s.vert_sel = std::move(verts);
        s.face_sel.clear();
        s.edge_sel.clear();
        return ok("selected " + std::to_string(s.vert_sel.size()) + " verts");
    }

    if (kind == "extrude") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("extrude: no mesh");
        mesh_ensure_faces(*mesh);
        std::vector<int> faces = s.face_sel;
        if (faces.empty() && op.contains("region") && op["region"].is_string())
            faces = faces_matching(*mesh, op["region"].get<std::string>());
        if (faces.empty()) return fail("extrude: no faces selected");
        float amt = require_f(op, "amount", 0.35f);
        std::vector<int> neu;
        if (!extrude_faces(*mesh, faces, amt, neu)) {
            if (mutates) doc.undo_once();
            return fail("extrude failed");
        }
        s.edit_mode = EditMode::Face;
        s.face_sel = neu;
        return ok("extruded " + std::to_string(neu.size()) + " faces by " + std::to_string(amt));
    }

    if (kind == "inset") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("inset: no mesh");
        mesh_ensure_faces(*mesh);
        std::vector<int> faces = s.face_sel;
        if (faces.empty() && op.contains("region") && op["region"].is_string())
            faces = faces_matching(*mesh, op["region"].get<std::string>());
        if (faces.empty()) return fail("inset: no faces selected");
        float amt = require_f(op, "amount", 0.15f);
        std::vector<int> neu;
        if (!inset_faces(*mesh, faces, amt, neu)) {
            if (mutates) doc.undo_once();
            return fail("inset failed");
        }
        s.face_sel = neu;
        s.edit_mode = EditMode::Face;
        return ok("inset " + std::to_string(neu.size()) + " faces");
    }

    if (kind == "delete_faces") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("delete_faces: no mesh");
        mesh_ensure_faces(*mesh);
        std::vector<int> faces = s.face_sel;
        if (faces.empty() && op.contains("region") && op["region"].is_string())
            faces = faces_matching(*mesh, op["region"].get<std::string>());
        if (faces.empty()) return fail("delete_faces: no faces");
        if (!delete_faces_mesh(*mesh, faces)) {
            if (mutates) doc.undo_once();
            return fail("delete_faces failed");
        }
        s.face_sel.clear();
        return ok("deleted faces");
    }

    if (kind == "loop_cut" || kind == "loopcut") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("loop_cut: no mesh");
        mesh_ensure_faces(*mesh);
        Edge seed{};
        if (op.contains("edge")) seed = edge_from_json(op["edge"]);
        else if (!s.edge_sel.empty()) seed = s.edge_sel[0];
        else if (op.contains("axis") && op["axis"].is_string()) {
            Vec3 ax;
            if (parse_axis(op["axis"].get<std::string>(), ax)) seed = pick_edge_axis(*mesh, ax);
        } else if (op.contains("region") && op["region"].is_string()) {
            auto faces = faces_matching(*mesh, op["region"].get<std::string>());
            auto es = edges_of_faces(*mesh, faces);
            if (!es.empty()) seed = es[0];
        }
        if (seed.a == seed.b) seed = pick_edge_axis(*mesh, {0, 1, 0});
        int cuts = 1;
        if (op.contains("cuts") && op["cuts"].is_number()) cuts = std::max(1, int(op["cuts"].get<float>()));
        if (op.contains("count") && op["count"].is_number()) cuts = std::max(1, int(op["count"].get<float>()));
        std::vector<Edge> neu;
        if (!loop_cut(*mesh, seed, cuts, neu)) {
            if (mutates) doc.undo_once();
            return fail("loop_cut failed");
        }
        s.edit_mode = EditMode::Edge;
        s.edge_sel = std::move(neu);
        s.face_sel.clear();
        return ok("loop cut x" + std::to_string(cuts));
    }

    if (kind == "bevel") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("bevel: no mesh");
        mesh_ensure_faces(*mesh);
        std::vector<Edge> edges = s.edge_sel;
        if (edges.empty() && !s.face_sel.empty()) edges = edges_of_faces(*mesh, s.face_sel);
        if (edges.empty() && op.contains("region") && op["region"].is_string()) {
            auto faces = faces_matching(*mesh, op["region"].get<std::string>());
            edges = edges_of_faces(*mesh, faces);
        }
        if (edges.empty()) return fail("bevel: no edges");
        float amt = require_f(op, "amount", 0.12f);
        std::vector<Edge> neu;
        if (!bevel_edges(*mesh, edges, amt, neu)) {
            if (mutates) doc.undo_once();
            return fail("bevel failed");
        }
        s.edit_mode = EditMode::Edge;
        s.edge_sel = std::move(neu);
        s.face_sel.clear();
        return ok("bevelled " + std::to_string(edges.size()) + " edges");
    }

    if (kind == "subdivide" || kind == "subdiv") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("subdivide: no mesh");
        int cuts = 1;
        if (op.contains("cuts") && op["cuts"].is_number()) cuts = std::max(1, int(op["cuts"].get<float>()));
        if (op.contains("count") && op["count"].is_number()) cuts = std::max(1, int(op["count"].get<float>()));
        std::vector<int> faces = s.face_sel;
        if (faces.empty() && op.contains("region") && op["region"].is_string())
            faces = faces_matching(*mesh, op["region"].get<std::string>());
        std::vector<int> neu;
        if (!subdivide_faces(*mesh, faces, cuts, neu)) {
            if (mutates) doc.undo_once();
            return fail("subdivide failed");
        }
        s.edit_mode = EditMode::Face;
        s.face_sel = neu;
        s.edge_sel.clear();
        s.vert_sel.clear();
        return ok("subdivided to " + std::to_string(mesh->faces.size()) + " faces");
    }

    if (kind == "merge" || kind == "weld") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("merge: no mesh");
        std::vector<uint32_t> verts = s.vert_sel;
        if (verts.empty() && !s.face_sel.empty()) verts = verts_of_faces(*mesh, s.face_sel);
        if (verts.empty() && !s.edge_sel.empty()) {
            std::set<uint32_t> u;
            for (Edge e : s.edge_sel) {
                u.insert(e.a);
                u.insert(e.b);
            }
            verts.assign(u.begin(), u.end());
        }
        if (verts.empty() && op.contains("region") && op["region"].is_string())
            verts = verts_matching(*mesh, op["region"].get<std::string>());
        uint32_t survivor = 0;
        if (!merge_verts(*mesh, verts, survivor)) {
            if (mutates) doc.undo_once();
            return fail("merge: need 2+ verts");
        }
        s.edit_mode = EditMode::Vert;
        s.vert_sel = {survivor};
        s.face_sel.clear();
        s.edge_sel.clear();
        return ok("merged to vert " + std::to_string(survivor));
    }

    if (kind == "fill") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("fill: no mesh");
        std::vector<Edge> edges = s.edge_sel;
        if (edges.empty() && s.vert_sel.size() >= 3) {
            for (size_t i = 0; i < s.vert_sel.size(); ++i)
                edges.push_back(make_edge(s.vert_sel[i], s.vert_sel[(i + 1) % s.vert_sel.size()]));
        }
        std::vector<int> neu;
        if (!fill_loops(*mesh, edges, neu)) {
            if (mutates) doc.undo_once();
            return fail("fill: no loop");
        }
        s.edit_mode = EditMode::Face;
        s.face_sel = neu;
        s.edge_sel.clear();
        s.vert_sel.clear();
        return ok("filled " + std::to_string(neu.size()) + " faces");
    }

    if (kind == "mirror") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("mirror: no mesh");
        int axis = 0;
        Vec3 ax;
        std::string as = require_str(op, "axis", "x");
        if (parse_axis(as, ax)) {
            if (std::abs(ax.y) > 0.5f) axis = 1;
            else if (std::abs(ax.z) > 0.5f) axis = 2;
            else axis = 0;
        }
        if (!mirror_mesh(*mesh, axis)) {
            if (mutates) doc.undo_once();
            return fail("mirror failed");
        }
        s.face_sel.clear();
        s.edge_sel.clear();
        s.vert_sel.clear();
        s.edit_mode = EditMode::Object;
        return ok(std::string("mirrored ") + (axis == 1 ? "y" : axis == 2 ? "z" : "x"));
    }

    if (kind == "solidify") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("solidify: no mesh");
        float t = require_f(op, "thickness", require_f(op, "amount", 0.08f));
        if (!solidify_mesh(*mesh, t)) {
            if (mutates) doc.undo_once();
            return fail("solidify failed");
        }
        s.face_sel.clear();
        s.edge_sel.clear();
        s.vert_sel.clear();
        s.edit_mode = EditMode::Object;
        return ok("solidified " + std::to_string(t));
    }

    if (kind == "array") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("array: no mesh");
        int count = 3;
        if (op.contains("count") && op["count"].is_number()) count = std::max(2, int(op["count"].get<float>()));
        Vec3 off = require_vec3(op, "offset", {0, 0, 0});
        if (length(off) < 1e-6f) {
            Vec3 ax{1, 0, 0};
            parse_axis(require_str(op, "axis", "x"), ax);
            float sp = require_f(op, "spacing", 1.2f);
            off = ax * sp;
        }
        if (!array_mesh(*mesh, count, off)) {
            if (mutates) doc.undo_once();
            return fail("array failed");
        }
        s.face_sel.clear();
        s.edge_sel.clear();
        s.vert_sel.clear();
        s.edit_mode = EditMode::Object;
        return ok("array x" + std::to_string(count));
    }

    // Modifier stack (v2.0 P9 slice 1). Non-destructive: the base mesh is
    // never touched by the stack; evaluation copies the base and applies
    // the enabled modifiers in order. The evaluated result is inspectable
    // through modifier_eval (per-step verts/faces/volume/bounds), and
    // modifier_apply bakes it into the base. Exporters still export the
    // base mesh, so a modified result is exported only after it is
    // applied — that is stated here and in docs/RPC.md, not left for a
    // caller to discover by exporting the wrong geometry.
    if (kind == "modifier_add") {
        std::string err;
        Mesh* mesh = resolve_modifier_mesh(s, op, err);
        if (!mesh) { if (mutates) doc.undo_once(); return fail(err); }
        Modifier mod;
        if (!modifier_from_json(op, mod, err)) {
            if (mutates) doc.undo_once();
            return fail("modifier_add: " + err);
        }
        if (op.contains("name") && op["name"].is_string()) {
            for (const auto& have : mesh->modifiers) {
                if (have.name == mod.name) {
                    if (mutates) doc.undo_once();
                    return fail("modifier_add: mesh '" + mesh->name + "' already has a "
                                "modifier named '" + mod.name + "'");
                }
            }
        } else {
            mod.name = unique_modifier_name(*mesh, mod.type);
        }
        mesh->modifiers.push_back(mod);
        OpResult r = ok("added " + std::string(modifier_type_name(mod.type)) +
                        " modifier '" + mod.name + "' to '" + mesh->name + "'");
        r.data = modifier_stack_data(*mesh);
        return r;
    }

    if (kind == "modifier_remove") {
        std::string err;
        Mesh* mesh = resolve_modifier_mesh(s, op, err);
        if (!mesh) { if (mutates) doc.undo_once(); return fail(err); }
        int i = find_modifier_index(*mesh, op, err);
        if (i < 0) { if (mutates) doc.undo_once(); return fail("modifier_remove: " + err); }
        std::string name = mesh->modifiers[static_cast<size_t>(i)].name;
        mesh->modifiers.erase(mesh->modifiers.begin() + i);
        OpResult r = ok("removed modifier '" + name + "' from '" + mesh->name + "'");
        r.data = modifier_stack_data(*mesh);
        return r;
    }

    if (kind == "modifier_set") {
        std::string err;
        Mesh* mesh = resolve_modifier_mesh(s, op, err);
        if (!mesh) { if (mutates) doc.undo_once(); return fail(err); }
        int i = find_modifier_index(*mesh, op, err);
        if (i < 0) { if (mutates) doc.undo_once(); return fail("modifier_set: " + err); }
        Modifier& mod = mesh->modifiers[static_cast<size_t>(i)];
        if (!modifier_apply_params(mod, op, err)) {
            if (mutates) doc.undo_once();
            return fail("modifier_set: " + err);
        }
        OpResult r = ok("set modifier '" + mod.name + "' on '" + mesh->name + "'");
        r.data = modifier_stack_data(*mesh);
        return r;
    }

    if (kind == "modifier_move") {
        std::string err;
        Mesh* mesh = resolve_modifier_mesh(s, op, err);
        if (!mesh) { if (mutates) doc.undo_once(); return fail(err); }
        int i = find_modifier_index(*mesh, op, err);
        if (i < 0) { if (mutates) doc.undo_once(); return fail("modifier_move: " + err); }
        if (!op.contains("to") || !op["to"].is_number()) {
            if (mutates) doc.undo_once();
            return fail("modifier_move: supply the destination as 'to' (index)");
        }
        int to = int(op["to"].get<float>());
        if (to < 0 || to >= int(mesh->modifiers.size())) {
            if (mutates) doc.undo_once();
            return fail("modifier_move: 'to' index " + std::to_string(to) +
                        " out of range (stack has " +
                        std::to_string(mesh->modifiers.size()) + ")");
        }
        if (to == i) {
            OpResult r = ok("modifier '" + mesh->modifiers[static_cast<size_t>(i)].name +
                            "' is already at index " + std::to_string(to));
            r.data = modifier_stack_data(*mesh);
            return r;
        }
        Modifier mod = mesh->modifiers[static_cast<size_t>(i)];
        mesh->modifiers.erase(mesh->modifiers.begin() + i);
        mesh->modifiers.insert(mesh->modifiers.begin() + to, std::move(mod));
        OpResult r = ok("moved modifier '" + mesh->modifiers[static_cast<size_t>(to)].name +
                        "' to index " + std::to_string(to) + " on '" + mesh->name + "'");
        r.data = modifier_stack_data(*mesh);
        return r;
    }

    if (kind == "modifier_eval") {
        std::string err;
        Mesh* mesh = resolve_modifier_mesh(s, op, err);
        if (!mesh) return fail(err);
        std::vector<ModifierStep> steps;
        if (!evaluate_modifier_steps(*mesh, steps, err))
            return fail("modifier_eval: " + err);
        nlohmann::json d = nlohmann::json::object();
        d["mesh"] = mesh->name;
        d["modifiers"] = modifiers_to_json(mesh->modifiers);
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& st : steps) arr.push_back(modifier_step_json(st));
        d["steps"] = std::move(arr);
        OpResult r = ok("evaluated " + std::to_string(mesh->modifiers.size()) +
                        " modifier(s) on '" + mesh->name + "'");
        r.data = std::move(d);
        return r;
    }

    if (kind == "modifier_apply") {
        std::string err;
        Mesh* mesh = resolve_modifier_mesh(s, op, err);
        if (!mesh) { if (mutates) doc.undo_once(); return fail(err); }
        // With a name, bake the prefix through that modifier and remove
        // only it; later modifiers stay and will be evaluated against
        // the baked base. Without a name, bake the whole stack.
        int single = -1;
        if (op.contains("name") || op.contains("index")) {
            single = find_modifier_index(*mesh, op, err);
            if (single < 0) { if (mutates) doc.undo_once(); return fail("modifier_apply: " + err); }
            if (!mesh->modifiers[static_cast<size_t>(single)].enabled) {
                if (mutates) doc.undo_once();
                return fail("modifier_apply: modifier '" +
                            mesh->modifiers[static_cast<size_t>(single)].name +
                            "' is disabled; enable it before applying");
            }
        }
        Mesh eval;
        if (single >= 0) {
            Mesh prefix = *mesh;
            prefix.modifiers.erase(prefix.modifiers.begin() + single + 1, prefix.modifiers.end());
            if (!evaluate_modifiers(prefix, eval, err)) {
                if (mutates) doc.undo_once();
                return fail("modifier_apply: " + err);
            }
        } else {
            if (!evaluate_modifiers(*mesh, eval, err)) {
                if (mutates) doc.undo_once();
                return fail("modifier_apply: " + err);
            }
        }
        std::string applied_name;
        if (single >= 0) applied_name = mesh->modifiers[static_cast<size_t>(single)].name;
        // Bake: the evaluated geometry becomes the base. Skin, corner
        // attributes and LOD levels belonged to the old base and no
        // longer index the baked vertices, so they are dropped with it.
        mesh->positions = std::move(eval.positions);
        mesh->faces = std::move(eval.faces);
        mesh->vertices.clear();
        mesh->indices.clear();
        mesh->tri_face.clear();
        mesh->skin.clear();
        mesh->joints.clear();
        mesh->joint_positions.clear();
        mesh->inv_bind.clear();
        mesh->shapes.clear();
        mesh->corner_attr.clear();
        mesh->has_uv = false;
        mesh->lods.clear();
        mesh->lod = 0;
        mesh_sync_render(*mesh);
        if (single >= 0) {
            mesh->modifiers.erase(mesh->modifiers.begin() + single);
        } else {
            mesh->modifiers.clear();
        }
        OpResult r;
        if (single >= 0) {
            r = ok("applied modifier '" + applied_name + "' to '" + mesh->name + "' (" +
                   std::to_string(mesh->faces.size()) + " faces)");
        } else {
            r = ok("applied the modifier stack to '" + mesh->name + "' (" +
                   std::to_string(mesh->faces.size()) + " faces)");
        }
        r.data = modifier_stack_data(*mesh);
        return r;
    }

    if (kind == "spin") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("spin: no mesh");
        int steps = 8;
        if (op.contains("steps") && op["steps"].is_number()) steps = std::max(2, int(op["steps"].get<float>()));
        if (op.contains("count") && op["count"].is_number()) steps = std::max(2, int(op["count"].get<float>()));
        float ang = require_f(op, "angle", 360.0f);
        Vec3 ax{0, 1, 0};
        parse_axis(require_str(op, "axis", "y"), ax);
        Vec3 center = require_vec3(op, "center", {0, 0, 0});
        std::vector<Edge> profile = s.edge_sel;
        if (!spin_mesh(*mesh, profile, steps, ang, ax, center)) {
            if (mutates) doc.undo_once();
            return fail("spin failed");
        }
        s.face_sel.clear();
        s.edge_sel.clear();
        s.vert_sel.clear();
        s.edit_mode = EditMode::Object;
        return ok("spun x" + std::to_string(steps));
    }

    if (kind == "bridge") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("bridge: no mesh");
        std::vector<int> neu;
        if (!bridge_loops(*mesh, s.face_sel, s.edge_sel, neu)) {
            if (mutates) doc.undo_once();
            return fail("bridge: need two loops");
        }
        s.edit_mode = EditMode::Face;
        s.face_sel = neu;
        s.edge_sel.clear();
        s.vert_sel.clear();
        return ok("bridged " + std::to_string(neu.size()) + " faces");
    }

    if (kind == "join") {
        int b = -1;
        if (op.contains("other") && op["other"].is_string()) b = s.find_node(op["other"].get<std::string>());
        else if (op.contains("with") && op["with"].is_string()) b = s.find_node(op["with"].get<std::string>());
        int a = -1;
        if (op.contains("target") && op["target"].is_string()) a = s.find_node(op["target"].get<std::string>());
        if (a < 0 && s.selection >= 0 && s.selection != b) a = s.selection;
        if (a < 0) {
            for (int i = 0; i < int(s.nodes.size()); ++i) {
                if (i != b && s.nodes[i].type == NodeType::Mesh && s.nodes[i].mesh >= 0) {
                    a = i;
                    break;
                }
            }
        }
        if (a < 0 || b < 0) return fail("join: need two meshes");
        if (a == b) return fail("join: same object");
        if (s.nodes[a].type != NodeType::Mesh || s.nodes[b].type != NodeType::Mesh)
            return fail("join: not meshes");
        if (s.nodes[a].mesh < 0 || s.nodes[b].mesh < 0) return fail("join: missing mesh");
        std::string an = s.nodes[a].name;
        std::string bn = s.nodes[b].name;
        int users = 0;
        for (const auto& n : s.nodes)
            if (n.mesh == s.nodes[a].mesh) ++users;
        if (users > 1) {
            s.meshes.push_back(s.meshes[s.nodes[a].mesh]);
            s.nodes[a].mesh = int(s.meshes.size()) - 1;
        }
        Mat4 xa = s.world_matrix(a);
        Mat4 xb = s.world_matrix(b);
        Mat4 xform = mul(invert_affine(xa), xb);
        mesh_append_transformed(s.meshes[s.nodes[a].mesh], s.meshes[s.nodes[b].mesh], xform);
        mesh_sync_render(s.meshes[s.nodes[a].mesh]);
        s.remove_node_at(b);
        s.selection = s.find_node(an);
        s.edit_mode = EditMode::Object;
        s.face_sel.clear();
        s.edge_sel.clear();
        s.vert_sel.clear();
        return ok("joined " + bn + " into " + an);
    }

    if (kind == "ground" || kind == "to_ground") {
        int i = resolve_node(s, op);
        if (i < 0) i = s.selection;
        if (i < 0) return fail("ground: no target");
        Node& n = s.nodes[i];
        if (n.type != NodeType::Mesh || n.mesh < 0) return fail("ground: not a mesh");
        Mesh& mesh = s.meshes[n.mesh];
        Mat4 W = s.world_matrix(i);
        float ymin = 1e9f;
        for (const auto& p : mesh.positions) ymin = std::min(ymin, transform_point(W, p).y);
        if (ymin > 1e8f) return fail("ground: empty");
        n.translation.y -= ymin;
        return ok("grounded " + n.name);
    }

    if (kind == "origin") {
        int i = resolve_node(s, op);
        if (i < 0) i = s.selection;
        if (i < 0) return fail("origin: no target");
        Node& n = s.nodes[i];
        if (n.type != NodeType::Mesh || n.mesh < 0) return fail("origin: not a mesh");
        Mesh& mesh = s.meshes[n.mesh];
        Vec3 c = mesh_centroid(mesh);
        for (auto& p : mesh.positions) p = p - c;
        mesh_sync_render(mesh);
        Vec3 world_c = transform_point(s.world_matrix(i), c);
        if (n.parent >= 0) {
            Mat4 invp = invert_affine(s.world_matrix(n.parent));
            n.translation = transform_point(invp, world_c);
        } else {
            n.translation = world_c;
        }
        return ok("origin to geometry " + n.name);
    }

    if (kind == "rig") {
        std::string k = require_str(op, "kind", require_str(op, "rig", "biped"));
        int root = -1;
        if (k == "quadruped" || k == "animal" || k == "dog" || k == "horse") root = rig_quadruped(s);
        else if (k == "avian" || k == "bird") root = rig_avian(s);
        else if (k == "insect" || k == "bug") root = rig_insect(s);
        else if (k == "serpent" || k == "snake") root = rig_serpent(s);
        else if (k == "face" || k == "facial") root = rig_face(s);
        else {
            bool apose = require_str(op, "pose", "") == "apose" || require_str(op, "pose", "") == "a";
            if (k == "apose") apose = true;
            root = rig_biped(s, apose);
        }
        if (root < 0) {
            if (mutates) doc.undo_once();
            return fail("rig failed");
        }
        return ok(std::string("rigged ") + k + " at " + s.nodes[root].name);
    }

    if (kind == "control_rig") {
        std::string mode = lower_copy(require_str(op, "mode", "ik"));
        if (mode != "fk" && mode != "ik" && mode != "both") {
            if (mutates) doc.undo_once();
            return fail("control_rig: mode must be fk, ik or both");
        }
        const int n = build_control_rig(s, mode);
        if (n < 0) {
            if (mutates) doc.undo_once();
            return fail("control_rig failed");
        }
        return {true,
                "control rig (" + mode + "): " + std::to_string(n) + " controls created",
                {{"mode", mode}, {"controls", n}}};
    }

    if (kind == "control_drive") {
        const std::string control = require_str(op, "control", require_str(op, "target", ""));
        if (control.empty()) {
            if (mutates) doc.undo_once();
            return fail("control_drive needs a 'control' (a CTRL_<bone> node)");
        }
        const bool has_t = op.contains("translation");
        const bool has_r = op.contains("rotation");
        if (!has_t && !has_r) {
            if (mutates) doc.undo_once();
            return fail("control_drive needs a 'translation' and/or 'rotation'");
        }
        Vec3 t = require_vec3(op, "translation", {0, 0, 0});
        Vec3 r = require_vec3(op, "rotation", {0, 0, 0});
        if (!drive_control(s, control, t, has_t, r, has_r)) {
            if (mutates) doc.undo_once();
            return fail("control_drive: '" + control +
                        "' is not a control, its bone is missing, or an IK tip "
                        "was driven without a translation");
        }
        return ok("drove " + control);
    }

    if (kind == "constraint_add") {
        const std::string type = lower_copy(require_str(op, "type", "parent"));
        const std::string target = require_str(op, "target", "");
        const std::string source = require_str(op, "source", "");
        if (type != "parent" && type != "point" && type != "orient" && type != "aim") {
            if (mutates) doc.undo_once();
            return fail("constraint_add: type must be parent, point, orient or aim");
        }
        if (target.empty() || source.empty()) {
            if (mutates) doc.undo_once();
            return fail("constraint_add needs a 'target' bone and a 'source' node");
        }
        const int ti = s.find_node(target);
        const int si = s.find_node(source);
        if (ti < 0 || s.nodes[static_cast<size_t>(ti)].type != NodeType::Bone) {
            if (mutates) doc.undo_once();
            return fail("constraint_add: '" + target + "' is not a bone");
        }
        if (si < 0) {
            if (mutates) doc.undo_once();
            return fail("constraint_add: no node '" + source + "'");
        }
        float w = require_f(op, "weight", 1.0f);
        if (w < 0.0f) w = 0.0f;
        if (w > 1.0f) w = 1.0f;
        Constraint c;
        c.name = "C_" + target + "_" + type;
        c.type = type == "point"  ? ConstraintType::Point
                 : type == "orient" ? ConstraintType::Orient
                 : type == "aim"    ? ConstraintType::Aim
                                    : ConstraintType::Parent;
        c.target = target;
        c.source = source;
        c.weight = w;
        for (const Constraint& old : s.constraints)
            if (old.name == c.name) {
                if (mutates) doc.undo_once();
                return fail("constraint_add: '" + c.name + "' already exists");
            }
        s.constraints.push_back(std::move(c));
        return {true,
                "added " + type + " constraint on " + target + " from " + source,
                {{"name", "C_" + target + "_" + type},
                 {"type", type},
                 {"target", target},
                 {"source", source},
                 {"weight", w},
                 {"constraints", static_cast<int>(s.constraints.size())}}};
    }

    if (kind == "constraint_apply") {
        int skipped = 0;
        const int applied = apply_constraints(s, &skipped);
        return {true,
                "applied " + std::to_string(applied) + " constraint(s), " +
                    std::to_string(skipped) + " skipped (missing target/source)",
                {{"applied", applied}, {"skipped", skipped}}};
    }

    if (kind == "foot_plant") {
        const std::string target = require_str(op, "target", "feet");
        const float ground = require_f(op, "ground", 0.0f);
        float residual = 0.0f;
        if (!foot_plant(s, target, ground, &residual)) {
            if (mutates) doc.undo_once();
            return fail("foot_plant: '" + target +
                        "' cannot reach the ground plane (residual " +
                        std::to_string(residual) +
                        "); the leg is too short or the target is not a foot "
                        "with a two-bone chain");
        }
        return {true,
                "planted " + target + " on y=" + std::to_string(ground) +
                    " (residual " + std::to_string(residual) + ")",
                {{"target", target}, {"ground", ground}, {"residual", residual}}};
    }

    if (kind == "weight_cleanup") {
        // `target` names the mesh node to clean (v4.0 P4: the gate's rig
        // findings fix through this op, so the fix must be addressable).
        // Without it, the selected mesh, else the first mesh node — the
        // old behaviour, unchanged.
        Mesh* mesh = nullptr;
        int mesh_node = -1;
        if (op.contains("target") && op["target"].is_string()) {
            const int ti = s.find_node(op["target"].get<std::string>());
            if (ti < 0 || s.nodes[ti].type != NodeType::Mesh || s.nodes[ti].mesh < 0)
                return fail("weight_cleanup: no mesh node named '" +
                            op["target"].get<std::string>() + "'");
            mesh_node = ti;
            mesh = &s.meshes[s.nodes[ti].mesh];
        }
        if (!mesh) {
            mesh = s.selected_mesh();
            if (mesh) mesh_node = s.selection;
        }
        if (!mesh) {
            for (size_t i = 0; i < s.nodes.size(); ++i)
                if (s.nodes[i].type == NodeType::Mesh && s.nodes[i].mesh >= 0) {
                    mesh_node = static_cast<int>(i);
                    mesh = &s.meshes[s.nodes[i].mesh];
                    break;
                }
        }
        if (!mesh) return fail("weight_cleanup: no mesh");
        std::string mode = lower_copy(require_str(op, "mode", "all"));
        const float threshold = require_f(op, "threshold", 0.01f);
        const int iterations = std::max(1, static_cast<int>(require_f(op, "iterations", 1.0f)));
        WeightReport rep;
        if (!weight_cleanup(s.world_matrix(mesh_node), *mesh, mode, threshold,
                            iterations, &rep)) {
            if (mutates) doc.undo_once();
            return fail("weight_cleanup: the mesh is not skinned, the mode '" + mode +
                        "' is not smooth/normalise/prune/all, or " +
                        std::to_string(rep.zero_weight_after) +
                        " vertices still have no weight and " +
                        std::to_string(rep.max_sum_dev_after) +
                        " is the worst weight-sum deviation after cleanup");
        }
        return {true,
                "weight cleanup (" + mode + "): " + std::to_string(rep.verts) +
                    " verts, zero-weight " + std::to_string(rep.zero_weight_before) + " -> " +
                    std::to_string(rep.zero_weight_after) + ", worst sum deviation " +
                    std::to_string(rep.max_sum_dev_before) + " -> " +
                    std::to_string(rep.max_sum_dev_after) + ", pruned " +
                    std::to_string(rep.pruned) + ", changed " + std::to_string(rep.changed),
                {{"mode", mode},
                 {"verts", rep.verts},
                 {"zero_weight_before", rep.zero_weight_before},
                 {"zero_weight_after", rep.zero_weight_after},
                 {"max_sum_dev_before", rep.max_sum_dev_before},
                 {"max_sum_dev_after", rep.max_sum_dev_after},
                 {"pruned", rep.pruned},
                 {"changed", rep.changed}}};
    }

    if (kind == "rig_check") {
        RigCheck rep;
        const bool okk = rig_check(s, &rep);
        nlohmann::json data = {{"meshes", rep.meshes},
                               {"verts", rep.verts},
                               {"bad_sum", rep.bad_sum},
                               {"zero_weight", rep.zero_weight},
                               {"bad_joint", rep.bad_joint},
                               {"unbound_bones", rep.unbound_bones}};
        if (!okk) {
            return {false,
                    "rig_check failed: " + std::to_string(rep.bad_sum) +
                        " verts with weights not summing to 1, " +
                        std::to_string(rep.zero_weight) + " zero-weight verts, " +
                        std::to_string(rep.bad_joint) + " bad joint slots, " +
                        std::to_string(rep.unbound_bones) +
                        " bones bound to no skinned mesh (" +
                        std::to_string(rep.meshes) + " skinned meshes, " +
                        std::to_string(rep.verts) + " verts checked)",
                    data};
        }
        return {true,
                "rig_check passed: " + std::to_string(rep.meshes) + " skinned mesh(es), " +
                    std::to_string(rep.verts) + " verts, all weights sum to 1, no "
                    "zero-weight verts, no bad joints, every bone bound",
                data};
    }

    if (kind == "mocap_import") {
        const std::string path = require_str(op, "path", "");
        if (path.empty()) {
            if (mutates) doc.undo_once();
            return fail("mocap_import needs 'path'");
        }
        MocapImportStats stats;
        std::string err;
        if (!import_mocap(s, path, stats, err)) {
            if (mutates) doc.undo_once();
            return fail("mocap_import failed: " + err);
        }
        nlohmann::json unmatched = nlohmann::json::array();
        for (const std::string& u : stats.unmatched) unmatched.push_back(u);
        return {true,
                "imported " + std::to_string(stats.clips) + " mocap clip(s) from " + path +
                    ": " + std::to_string(stats.tracks) + " tracks, " +
                    std::to_string(stats.keys) + " keys at " + std::to_string(stats.fps) +
                    " fps, " + std::to_string(stats.dropped_static) +
                    " constant location/scale track(s) dropped, " +
                    std::to_string(stats.locations_absolute) +
                    " location track(s) left absolute (node not in scene), " +
                    std::to_string(stats.unmatched.size()) +
                    " channel(s) naming nodes not in this scene",
                {{"path", path},
                 {"clips", stats.clips},
                 {"tracks", stats.tracks},
                 {"keys", stats.keys},
                 {"fps", stats.fps},
                 {"dropped_static", stats.dropped_static},
                 {"locations_absolute", stats.locations_absolute},
                 {"unmatched", unmatched},
                 {"notice", stats.notice}}};
    }

    if (kind == "bind") {
        int i = resolve_node(s, op);
        if (i < 0) i = s.selection;
        if (i < 0 || s.nodes[i].type != NodeType::Mesh) {
            i = -1;
            for (int k = 0; k < int(s.nodes.size()); ++k)
                if (s.nodes[k].type == NodeType::Mesh && s.nodes[k].mesh >= 0) {
                    i = k;
                    break;
                }
        }
        if (i < 0) return fail("bind: no mesh");
        if (!bind_mesh(s, i)) {
            if (mutates) doc.undo_once();
            return fail("bind: need a mesh and bones");
        }
        return ok("bound skin");
    }

    if (kind == "pose") {
        int i = resolve_node(s, op);
        if (i < 0) i = s.selection;
        if (i < 0 || s.nodes[i].type != NodeType::Bone) return fail("pose: pick a bone");
        if (op.contains("rotation")) s.nodes[i].pose_rot = require_vec3(op, "rotation", s.nodes[i].pose_rot);
        if (op.contains("delta")) s.nodes[i].pose_rot += require_vec3(op, "delta");
        if (op.contains("translation")) s.nodes[i].pose_loc = require_vec3(op, "translation", s.nodes[i].pose_loc);
        return ok("posed " + s.nodes[i].name);
    }

    if (kind == "rest") {
        for (auto& n : s.nodes) {
            if (n.type != NodeType::Bone) continue;
            n.pose_rot = {0, 0, 0};
            n.pose_loc = {0, 0, 0};
        }
        return ok("rest pose");
    }

    if (kind == "shape") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) {
            for (auto& n : s.nodes)
                if (n.type == NodeType::Mesh && n.mesh >= 0) {
                    mesh = &s.meshes[n.mesh];
                    break;
                }
        }
        if (!mesh) return fail("shape: no mesh");
        std::string name = require_str(op, "name", require_str(op, "shape"));
        float v = require_f(op, "value", require_f(op, "amount", 1.0f));
        bool found = false;
        for (auto& sh : mesh->shapes) {
            if (name.empty() || sh.name == name) {
                sh.value = v;
                found = true;
                if (!name.empty()) break;
            }
        }
        if (!found) return fail("shape: no key '" + name + "'");
        return ok("shape " + name + " = " + std::to_string(v));
    }

    if (kind == "lod") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("lod: no mesh");
        int levels = 3;
        if (op.contains("levels") && op["levels"].is_number()) levels = std::max(1, int(op["levels"].get<float>()));
        if (op.contains("level") && op["level"].is_number()) {
            mesh->lod = std::max(0, int(op["level"].get<float>()));
            if (mesh->lod > int(mesh->lods.size())) mesh->lod = int(mesh->lods.size());
            return ok("lod " + std::to_string(mesh->lod));
        }
        // Levels are LOD1..LOD3 only: budgets.py defines fractions for
        // 1..3 and there is no LOD4 ceiling. A request for more is
        // clamped, not silently extended.
        if (levels > 3) levels = 3;
        std::string err;
        if (!build_lods(*mesh, levels, err)) {
            if (mutates) doc.undo_once();
            return fail(err);
        }
        mesh->lod = 0;
        return ok("built " + std::to_string(mesh->lods.size()) + " lods");
    }

    // B-Rep solids (v2.0 P7 slice 1). Solids live in Scene::solids,
    // addressed by name -- they are volumes, not render objects, so
    // they have no node and no mesh until `solid_tessellate` makes
    // one. Every op that produces a solid validates it first; a
    // result that fails solid_check is never stored.
    if (kind == "solid_create") {
        const std::string prims = require_str(op, "primitive", "cube");
        PrimType prim;
        if (!parse_prim(prims, prim))
            return fail("solid_create: unknown primitive '" + prims + "'");
        const std::string name = require_str(op, "name", prim_name(prim));
        if (find_solid(s, name) >= 0)
            return fail("solid_create: a solid named '" + name + "' already exists");
        const Vec3 size = require_vec3(op, "size", {1, 1, 1});
        const int segments = static_cast<int>(require_f(op, "segments", 24));
        Solid solid;
        std::string err;
        if (!solid_from_primitive(static_cast<int>(prim), size, segments, solid, err))
            return fail(err);
        // Solids have no node transform: they live in world space as
        // built, so a placement offset moves the vertices themselves.
        const Vec3 at = require_vec3(op, "translation");
        if (at.x != 0 || at.y != 0 || at.z != 0)
            for (Vec3& v : solid.verts) v = v + at;
        solid.name = name;
        const SolidStats st = solid_stats(solid);
        s.solids.push_back(std::move(solid));
        return ok("solid '" + name + "' created: " + std::to_string(st.faces) + " faces, " +
                  std::to_string(st.verts) + " verts, volume " + std::to_string(st.volume));
    }

    if (kind == "solid_boolean") {
        const std::string an = require_str(op, "a", "");
        const std::string bn = require_str(op, "b", "");
        const std::string mode_s = require_str(op, "mode", "union");
        SolidBoolOp mode;
        if (!parse_solid_bool_op(mode_s, mode))
            return fail("solid_boolean: unknown mode '" + mode_s +
                        "' (union, intersect or difference)");
        const int ai = find_solid(s, an);
        if (ai < 0) return fail("solid_boolean: no solid '" + an + "'");
        const int bi = find_solid(s, bn);
        if (bi < 0) return fail("solid_boolean: no solid '" + bn + "'");
        if (ai == bi) return fail("solid_boolean: the two operands are the same solid");
        const std::string name = require_str(op, "name", an + "_" + mode_s + "_" + bn);
        if (find_solid(s, name) >= 0)
            return fail("solid_boolean: a solid named '" + name + "' already exists");
        Solid out;
        std::string err;
        if (!solid_boolean(s.solids[ai], s.solids[bi], mode, out, err)) return fail(err);
        out.name = name;
        const SolidStats st = solid_stats(out);
        s.solids.push_back(std::move(out));
        return ok("solid '" + name + "' (" + mode_s + " of '" + an + "' and '" + bn +
                  "'): " + std::to_string(st.faces) + " faces, " +
                  std::to_string(st.verts) + " verts, volume " + std::to_string(st.volume));
    }

    if (kind == "solid_volume") {
        const std::string name = require_str(op, "solid", require_str(op, "name", ""));
        const int i = find_solid(s, name);
        if (i < 0) return fail("solid_volume: no solid '" + name + "'");
        const SolidStats st = solid_stats(s.solids[i]);
        return ok("solid '" + s.solids[i].name + "': volume " + std::to_string(st.volume) +
                  ", surface area " + std::to_string(st.surface_area) + ", " +
                  std::to_string(st.faces) + " faces, " + std::to_string(st.verts) + " verts");
    }

    if (kind == "solid_check") {
        const std::string name = require_str(op, "solid", require_str(op, "name", ""));
        const int i = find_solid(s, name);
        if (i < 0) return fail("solid_check: no solid '" + name + "'");
        SolidStats st;
        std::string err;
        if (!solid_check(s.solids[i], st, err)) return fail("solid '" + name + "' invalid: " + err);
        return ok("solid '" + name + "' valid: watertight, " + std::to_string(st.faces) +
                  " faces, " + std::to_string(st.edges) + " edges, volume " +
                  std::to_string(st.volume));
    }

    if (kind == "solid_tessellate") {
        const std::string name = require_str(op, "solid", require_str(op, "name", ""));
        const int i = find_solid(s, name);
        if (i < 0) return fail("solid_tessellate: no solid '" + name + "'");
        Mesh mesh = solid_to_mesh(s.solids[i]);
        const std::string node_name = require_str(op, "target", s.solids[i].name);
        mesh.name = node_name;
        s.meshes.push_back(std::move(mesh));
        const int mi = static_cast<int>(s.meshes.size()) - 1;
        const int mati = add_material(s, {0.72f, 0.73f, 0.76f});
        Node n;
        n.type = NodeType::Mesh;
        n.name = node_name;
        if (!n.name.empty()) n.name[0] = static_cast<char>(std::toupper(n.name[0]));
        n.mesh = mi;
        n.material = mati;
        const int ni = s.add_node(n);
        s.selection = ni;
        const MeshStats mst = mesh_stats(s.meshes[mi]);
        return ok("solid '" + name + "' tessellated to mesh '" + s.nodes[ni].name + "': " +
                  std::to_string(mst.faces) + " triangles, volume " +
                  std::to_string(mst.signed_volume));
    }

    if (kind == "solid_from_mesh") {
        const int ni = resolve_node(s, op);
        if (ni < 0 || s.nodes[ni].type != NodeType::Mesh || s.nodes[ni].mesh < 0 ||
            s.nodes[ni].mesh >= static_cast<int>(s.meshes.size()))
            return fail("solid_from_mesh: select or name a mesh node");
        const std::string name = require_str(op, "name", s.nodes[ni].name + "_solid");
        if (find_solid(s, name) >= 0)
            return fail("solid_from_mesh: a solid named '" + name + "' already exists");
        Solid solid;
        std::string err;
        if (!solid_from_mesh(s.meshes[s.nodes[ni].mesh], solid, err)) return fail(err);
        solid.name = name;
        const SolidStats st = solid_stats(solid);
        s.solids.push_back(std::move(solid));
        return ok("solid '" + name + "' from mesh '" + s.nodes[ni].name + "': " +
                  std::to_string(st.faces) + " faces, " + std::to_string(st.verts) +
                  " verts, volume " + std::to_string(st.volume));
    }

    // Fillets (v2.0 P7 slice 3). `edges` is "all" (every edge rounded
    // by the offset construction) or "edge" with `edge` [v0, v1]
    // vertex indices (one straight edge, trimmed faces + cylinder
    // strip + cap faces). A result that fails the hardened
    // solid_check is never stored.
    if (kind == "solid_fillet") {
        const std::string name = require_str(op, "solid", require_str(op, "name", ""));
        const int i = find_solid(s, name);
        if (i < 0) return fail("solid_fillet: no solid '" + name + "'");
        const double radius = require_f(op, "radius", -1);
        if (radius <= 0)
            return fail("solid_fillet: radius must be a positive number, got " +
                        std::to_string(radius));
        const int segments = std::max(1, static_cast<int>(require_f(op, "segments", 8)));
        const std::string mode = lower_copy(require_str(op, "edges", "all"));
        const std::string out_name = require_str(op, "result", name + "_fillet");
        if (find_solid(s, out_name) >= 0)
            return fail("solid_fillet: a solid named '" + out_name + "' already exists");
        Solid out;
        std::string err;
        if (mode == "all") {
            if (!solid_fillet_all(s.solids[static_cast<size_t>(i)], radius, segments, out, err))
                return fail(err);
        } else if (mode == "edge") {
            if (!op.contains("edge") || !op["edge"].is_array() || op["edge"].size() != 2 ||
                !op["edge"][0].is_number() || !op["edge"][1].is_number())
                return fail("solid_fillet: mode 'edge' needs 'edge' [v0, v1] vertex indices");
            const uint32_t va = static_cast<uint32_t>(op["edge"][0].get<int>());
            const uint32_t vb = static_cast<uint32_t>(op["edge"][1].get<int>());
            if (!solid_fillet_edge(s.solids[static_cast<size_t>(i)], va, vb, radius, segments,
                                   out, err))
                return fail(err);
        } else {
            return fail("solid_fillet: unknown edges mode '" + mode +
                        "' (all or edge)");
        }
        out.name = out_name;
        const SolidStats st = solid_stats(out);
        s.solids.push_back(std::move(out));
        return ok("solid '" + out_name + "' filleted (" + mode + ", radius " +
                  std::to_string(radius) + "): " + std::to_string(st.faces) + " faces, " +
                  std::to_string(st.verts) + " verts, volume " + std::to_string(st.volume));
    }

    // Manufacture check (v4.0 slice 12, beyond v3.0 solid kernel):
    // can this part be made, with measured evidence. Takes a solid
    // by name (`solid`) or a mesh node (`target`); thresholds are
    // the caller's (`min_wall`, `max_overhang_fraction`,
    // `overhang_angle`, `build_dir`, `allow_voids`). The op itself
    // succeeds whenever the part exists — the verdict is in the
    // data, like the Family F gates — because a failing part is a
    // measurement, not an error.
    if (kind == "solid_manufacture_check") {
        ManufactureThresholds th;
        th.min_wall = require_f(op, "min_wall", 0.0);
        th.max_overhang_fraction = require_f(op, "max_overhang_fraction", -1.0);
        th.overhang_angle_deg = require_f(op, "overhang_angle", 45.0);
        th.build_dir = require_vec3(op, "build_dir", {0, 0, 1});
        th.allow_voids = op.value("allow_voids", false);
        if (th.min_wall < 0)
            return fail("solid_manufacture_check: min_wall cannot be negative");
        if (th.overhang_angle_deg <= 0 || th.overhang_angle_deg >= 90)
            return fail("solid_manufacture_check: overhang_angle must be "
                        "between 0 and 90 degrees");
        if (th.build_dir.x == 0 && th.build_dir.y == 0 && th.build_dir.z == 0)
            return fail("solid_manufacture_check: build_dir cannot be zero");
        ManufactureReport rep;
        std::string part_name;
        const std::string solid_name =
            require_str(op, "solid", require_str(op, "name", ""));
        if (!solid_name.empty()) {
            const int i = find_solid(s, solid_name);
            if (i < 0)
                return fail("solid_manufacture_check: no solid '" + solid_name + "'");
            rep = solid_manufacture_check(s.solids[i], th);
            part_name = s.solids[i].name;
        } else {
            const int ni = resolve_node(s, op);
            if (ni < 0 || s.nodes[ni].type != NodeType::Mesh ||
                s.nodes[ni].mesh < 0 ||
                s.nodes[ni].mesh >= static_cast<int>(s.meshes.size()))
                return fail("solid_manufacture_check: name a solid ('solid') "
                            "or a mesh node ('target')");
            rep = mesh_manufacture_check(s.meshes[s.nodes[ni].mesh], th);
            part_name = s.nodes[ni].name;
        }
        OpResult r;
        r.ok = true;
        r.message = std::string("manufacture check '") + part_name + "': " +
                    (rep.passed ? "pass" : "fail") + " — volume " +
                    std::to_string(rep.volume) + ", min wall " +
                    std::to_string(rep.min_wall_thickness) + " (sampled at " +
                    std::to_string(rep.wall_samples) + " centroids), overhang " +
                    std::to_string(rep.overhang_fraction) + ", " +
                    std::to_string(rep.defects.size()) + " defect(s)";
        auto vec = [](Vec3 v) {
            return nlohmann::json::array({v.x, v.y, v.z});
        };
        nlohmann::json defects = nlohmann::json::array();
        for (const std::string& d : rep.defects) defects.push_back(d);
        nlohmann::json crossings = nlohmann::json::array();
        for (const Vec3& p : rep.self_intersection_points)
            crossings.push_back(vec(p));
        r.data = {
            {"verdict", rep.passed ? "pass" : "fail"},
            {"passed", rep.passed},
            {"defects", defects},
            {"watertight", rep.watertight},
            {"boundary_edges", rep.boundary_edges},
            {"nonmanifold_edges", rep.nonmanifold_edges},
            {"degenerate_faces", rep.degenerate_faces},
            {"shells", rep.shells},
            {"void_shells", rep.void_shells},
            {"void_volume", rep.void_volume},
            {"self_intersections", rep.self_intersections},
            {"self_intersection_points", crossings},
            {"volume", rep.volume},
            {"surface_area", rep.surface_area},
            {"triangles", rep.triangles},
            {"min_wall_thickness", rep.min_wall_thickness},
            {"median_wall_thickness", rep.median_wall_thickness},
            {"min_wall_at", vec(rep.min_wall_at)},
            {"wall_samples", rep.wall_samples},
            {"wall_method",
             "inward ray from every surface triangle centroid to the "
             "first exit surface; sampled minimum, not a proof over "
             "the whole surface"},
            {"overhang_area", rep.overhang_area},
            {"overhang_fraction", rep.overhang_fraction},
            {"base_area", rep.base_area},
            {"overhang_angle_deg", th.overhang_angle_deg},
            {"build_dir", vec(th.build_dir)},
            {"min_edge_length", rep.min_edge_length},
            {"min_face_area", rep.min_face_area},
            {"max_planarity_deviation", rep.max_planarity_deviation},
            {"bbox_min", vec(rep.bbox_min)},
            {"bbox_max", vec(rep.bbox_max)},
            {"thresholds",
             {{"min_wall", th.min_wall},
              {"max_overhang_fraction", th.max_overhang_fraction},
              {"allow_voids", th.allow_voids}}},
        };
        return r;
    }

    // NURBS curves and surfaces (v2.0 P7 slice 2). Curves and
    // surfaces live in Scene::curves / Scene::surfaces, addressed by
    // name like solids. Loft / sweep / revolve build a surface and,
    // when the profiles close it, a solid plus a mesh node from the
    // tessellated, capped surface. A surface that cannot be capped
    // is still stored: the op reports the reason instead of failing,
    // because the surface itself is real and usable.
    if (kind == "nurbs_curve") {
        const std::string name = require_str(op, "name", "Curve");
        if (find_curve(s, name) >= 0)
            return fail("nurbs_curve: a curve named '" + name + "' already exists");
        NurbsCurve c;
        c.name = name;
        c.degree = static_cast<int>(require_f(op, "degree", 3));
        std::string perr;
        if (!op.contains("points") || !parse_vec3_array(op["points"], c.points, perr))
            return fail("nurbs_curve: 'points' is required: " + perr);
        if (op.contains("knots") && op["knots"].is_array())
            c.knots = op["knots"].get<std::vector<double>>();
        else
            c.knots = nurbs_uniform_knots(c.points.size(), c.degree);
        if (op.contains("weights") && op["weights"].is_array())
            c.weights = op["weights"].get<std::vector<double>>();
        else
            c.weights.assign(c.points.size(), 1.0);
        std::string verr;
        if (!nurbs_validate_curve(c, verr)) return fail("nurbs_curve: " + verr);
        c.closed = c.points.size() >= 2 &&
                   length(c.points.front() - c.points.back()) <= 1e-9f;
        const double umin = nurbs_curve_u_min(c), umax = nurbs_curve_u_max(c);
        OpResult r = ok("curve '" + name + "': degree " + std::to_string(c.degree) + ", " +
                        std::to_string(c.points.size()) + " control points, " +
                        (c.closed ? "closed" : "open") + ", u in [" + std::to_string(umin) +
                        ", " + std::to_string(umax) + "]");
        r.data = {{"name", name},
                  {"degree", c.degree},
                  {"points", static_cast<int>(c.points.size())},
                  {"closed", c.closed},
                  {"u_min", umin},
                  {"u_max", umax}};
        s.curves.push_back(std::move(c));
        return r;
    }

    if (kind == "nurbs_circle") {
        const std::string name = require_str(op, "name", "Circle");
        if (find_curve(s, name) >= 0)
            return fail("nurbs_circle: a curve named '" + name + "' already exists");
        const Vec3 center = require_vec3(op, "center", {0, 0, 0});
        const double radius = require_f(op, "radius", 1.0f);
        if (!(radius > 0.0))
            return fail("nurbs_circle: radius must be positive, got " + std::to_string(radius));
        std::string axis = lower_copy(require_str(op, "axis", "z"));
        if (axis != "x" && axis != "y" && axis != "z")
            return fail("nurbs_circle: axis must be 'x', 'y' or 'z', got '" + axis + "'");
        NurbsCurve c = nurbs_circle_curve(center, radius, axis);
        c.name = name;
        std::string verr;
        if (!nurbs_validate_curve(c, verr)) return fail("nurbs_circle: " + verr);
        OpResult r = ok("circle '" + name + "': radius " + std::to_string(radius) +
                        " in the plane normal to " + axis + ", centre " + fmt_vec3(center) +
                        ", degree 2, 9 control points, closed");
        // Measured centre from sampled points (#579: the declared
        // centre must be where the curve actually is, every axis).
        Vec3 measured{0, 0, 0};
        for (int i = 0; i < 64; ++i) {
            const Vec3 pt = nurbs_curve_point(c, double(i) / 64.0);
            measured = measured + pt * (1.0f / 64.0f);
        }
        r.data = {{"name", name},
                  {"radius", radius},
                  {"axis", axis},
                  {"closed", true},
                  {"center", {center.x, center.y, center.z}},
                  {"measured_center", {measured.x, measured.y, measured.z}},
                  {"center_error", length(measured - center)}};
        s.curves.push_back(std::move(c));
        return r;
    }

    if (kind == "nurbs_surface") {
        const std::string name = require_str(op, "name", "Surface");
        if (find_surface(s, name) >= 0)
            return fail("nurbs_surface: a surface named '" + name + "' already exists");
        NurbsSurface surf;
        surf.name = name;
        surf.degree_u = static_cast<int>(require_f(op, "degree_u", 3));
        surf.degree_v = static_cast<int>(require_f(op, "degree_v", 3));
        if (!op.contains("points") || !op["points"].is_array() || op["points"].empty())
            return fail("nurbs_surface: 'points' is required (rows of [x, y, z] points)");
        std::string perr;
        for (const auto& row : op["points"]) {
            std::vector<Vec3> r;
            if (!parse_vec3_array(row, r, perr))
                return fail("nurbs_surface: 'points' is required: " + perr);
            surf.points.push_back(std::move(r));
        }
        if (op.contains("knots_u") && op["knots_u"].is_array())
            surf.knots_u = op["knots_u"].get<std::vector<double>>();
        else
            surf.knots_u = nurbs_uniform_knots(surf.points[0].size(), surf.degree_u);
        if (op.contains("knots_v") && op["knots_v"].is_array())
            surf.knots_v = op["knots_v"].get<std::vector<double>>();
        else
            surf.knots_v = nurbs_uniform_knots(surf.points.size(), surf.degree_v);
        if (op.contains("weights") && op["weights"].is_array()) {
            for (const auto& row : op["weights"]) {
                if (!row.is_array()) return fail("nurbs_surface: 'weights' must be rows of numbers");
                std::vector<double> wr;
                for (const auto& w : row) {
                    if (!w.is_number()) return fail("nurbs_surface: weights must be numbers");
                    wr.push_back(w.get<double>());
                }
                surf.weights.push_back(std::move(wr));
            }
        } else {
            surf.weights.assign(surf.points.size(),
                                std::vector<double>(surf.points[0].size(), 1.0));
        }
        std::string verr;
        if (!nurbs_validate_surface(surf, verr)) return fail("nurbs_surface: " + verr);
        OpResult r = ok("surface '" + name + "': degrees " + std::to_string(surf.degree_u) +
                        " x " + std::to_string(surf.degree_v) + ", " +
                        std::to_string(surf.points.size()) + " x " +
                        std::to_string(surf.points[0].size()) + " control points");
        r.data = {{"name", name},
                  {"degree_u", surf.degree_u},
                  {"degree_v", surf.degree_v},
                  {"rows", static_cast<int>(surf.points.size())},
                  {"cols", static_cast<int>(surf.points[0].size())}};
        s.surfaces.push_back(std::move(surf));
        return r;
    }

    if (kind == "nurbs_eval") {
        const std::string name = require_str(op, "target", require_str(op, "name", ""));
        const int ci = find_curve(s, name);
        if (ci >= 0) {
            const NurbsCurve& c = s.curves[ci];
            const double u = require_f(op, "u", 0.5f * static_cast<float>(nurbs_curve_u_min(c) +
                                                                          nurbs_curve_u_max(c)));
            if (u < nurbs_curve_u_min(c) - 1e-9 || u > nurbs_curve_u_max(c) + 1e-9)
                return fail("nurbs_eval: u = " + std::to_string(u) + " is outside the curve "
                            "range [" +
                            std::to_string(nurbs_curve_u_min(c)) + ", " +
                            std::to_string(nurbs_curve_u_max(c)) + "]");
            const Vec3 p = nurbs_curve_point(c, u);
            const Vec3 t = nurbs_curve_tangent(c, u);
            OpResult r = ok("curve '" + name + "' at u = " + std::to_string(u) + ": point " +
                            fmt_vec3(p) + ", tangent " + fmt_vec3(t));
            r.data = {{"type", "curve"},
                      {"name", name},
                      {"u", u},
                      {"point", {p.x, p.y, p.z}},
                      {"tangent", {t.x, t.y, t.z}}};
            return r;
        }
        const int si = find_surface(s, name);
        if (si >= 0) {
            const NurbsSurface& surf = s.surfaces[si];
            const double u = require_f(op, "u", 0.5f * static_cast<float>(nurbs_surface_u_min(surf) +
                                                                          nurbs_surface_u_max(surf)));
            const double v = require_f(op, "v", 0.5f * static_cast<float>(nurbs_surface_v_min(surf) +
                                                                          nurbs_surface_v_max(surf)));
            if (u < nurbs_surface_u_min(surf) - 1e-9 || u > nurbs_surface_u_max(surf) + 1e-9 ||
                v < nurbs_surface_v_min(surf) - 1e-9 || v > nurbs_surface_v_max(surf) + 1e-9)
                return fail("nurbs_eval: (u, v) = (" + std::to_string(u) + ", " +
                            std::to_string(v) + ") is outside the surface range");
            const Vec3 p = nurbs_surface_point(surf, u, v);
            const Vec3 n = nurbs_surface_normal(surf, u, v);
            OpResult r = ok("surface '" + name + "' at (u, v) = (" + std::to_string(u) + ", " +
                            std::to_string(v) + "): point " + fmt_vec3(p) + ", normal " +
                            fmt_vec3(n));
            r.data = {{"type", "surface"},
                      {"name", name},
                      {"u", u},
                      {"v", v},
                      {"point", {p.x, p.y, p.z}},
                      {"normal", {n.x, n.y, n.z}}};
            return r;
        }
        return fail("nurbs_eval: no curve or surface '" + name + "'");
    }

    if (kind == "loft") {
        if (!op.contains("profiles") || !op["profiles"].is_array() ||
            op["profiles"].size() < 2)
            return fail("loft: 'profiles' is required (a list of at least two curve names)");
        std::vector<NurbsCurve> profiles;
        for (const auto& pj : op["profiles"]) {
            if (!pj.is_string()) return fail("loft: profile names must be strings");
            const int i = find_curve(s, pj.get<std::string>());
            if (i < 0) return fail("loft: no curve '" + pj.get<std::string>() + "'");
            profiles.push_back(s.curves[i]);
        }
        const std::string name = require_str(op, "name", "Loft");
        if (find_surface(s, name) >= 0)
            return fail("loft: a surface named '" + name + "' already exists");
        // A closed solid needs every profile closed, planar and
        // convex. Checked before anything is stored, so a refusal
        // here leaves the scene untouched.
        std::string no_solid;
        for (const NurbsCurve& p : profiles)
            if (!nurbs_profile_cappable(p, no_solid)) break;
        if (no_solid.empty() && find_solid(s, name) >= 0)
            return fail("loft: a solid named '" + name + "' already exists");
        std::vector<const NurbsCurve*> ptrs;
        for (const NurbsCurve& p : profiles) ptrs.push_back(&p);
        NurbsSurface surf;
        std::string err;
        if (!nurbs_loft_surface(ptrs, surf, err)) return fail(err);
        surf.name = name;
        s.surfaces.push_back(surf);
        const int nu = std::max(2, std::min(512, static_cast<int>(require_f(op, "nu", 64))));
        const int nv = std::max(2, std::min(512, static_cast<int>(require_f(op, "nv", 32))));
        const std::string node_name = require_str(op, "target", name);
        OpResult r;
        r.data = {{"name", name},
                  {"surface", name},
                  {"profiles", static_cast<int>(profiles.size())}};
        // #580: declared profile centres / off-axis offsets / twist /
        // deviation are reported measured, never silent (an offset
        // middle profile bends the loft; volume alone cannot show
        // it, by Cavalieri).
        const nlohmann::json measured = loft_profile_measurements(profiles);
        for (const auto& [k, v] : measured.items()) r.data[k] = v;
        if (no_solid.empty()) {
            double volume = 0;
            int tris = 0;
            if (!nurbs_surface_to_solid_and_node(
                    s, surf, true, nurbs_curve_centroid(profiles.front()), true,
                    nurbs_curve_centroid(profiles.back()), false, {}, false, {}, name,
                    node_name, nu, nv, volume, tris, err))
                return fail(err);
            r.ok = true;
            r.message = "loft '" + name + "': surface through " +
                        std::to_string(profiles.size()) + " profiles, solid '" + name +
                        "' volume " + std::to_string(volume) + ", " + std::to_string(tris) +
                        " triangles in mesh node '" + node_name + "'";
            r.data["solid"] = name;
            r.data["volume"] = volume;
            r.data["triangles"] = tris;
        } else {
            r.ok = true;
            r.message = "loft '" + name + "': surface through " +
                        std::to_string(profiles.size()) +
                        " profiles, no solid: " + no_solid;
            r.data["solid"] = nullptr;
            r.data["no_solid_reason"] = no_solid;
        }
        return r;
    }

    if (kind == "sweep") {
        const std::string pname = require_str(op, "profile", "");
        const int pi = find_curve(s, pname);
        if (pi < 0) return fail("sweep: no curve '" + pname + "'");
        const std::string pathn = require_str(op, "path_curve", "");
        const int pai = find_curve(s, pathn);
        if (pai < 0) return fail("sweep: no curve '" + pathn + "'");
        const std::string name = require_str(op, "name", "Sweep");
        if (find_surface(s, name) >= 0)
            return fail("sweep: a surface named '" + name + "' already exists");
        const NurbsCurve profile = s.curves[pi];
        const NurbsCurve path = s.curves[pai];
        std::string no_solid;
        if (!nurbs_profile_cappable(profile, no_solid)) {
            // Not cappable: surface only. The reason is carried
            // through to the result below.
        }
        if (no_solid.empty() && find_solid(s, name) >= 0)
            return fail("sweep: a solid named '" + name + "' already exists");
        const int stations =
            std::max(2, std::min(256, static_cast<int>(require_f(op, "stations", 16))));
        NurbsSurface surf;
        std::string err;
        if (!nurbs_sweep_surface(profile, path, stations, surf, err)) return fail(err);
        surf.name = name;
        s.surfaces.push_back(surf);
        const int nu = std::max(2, std::min(512, static_cast<int>(require_f(op, "nu", 64))));
        const int nv = std::max(2, std::min(512, static_cast<int>(require_f(op, "nv", 32))));
        const std::string node_name = require_str(op, "target", name);
        OpResult r;
        r.data = {{"name", name}, {"surface", name}, {"stations", stations}};
        if (no_solid.empty()) {
            double volume = 0;
            int tris = 0;
            if (path.closed) {
                // The path closes on itself: the surface is already
                // closed in v (the first and last station rows
                // coincide), so no caps. Capping the seam ring would
                // put a disc inside the tube and make its edges
                // non-manifold.
                if (!nurbs_surface_to_solid_and_node(s, surf, false, {}, false, {}, false,
                                                     {}, false, {}, name, node_name, nu, nv,
                                                     volume, tris, err))
                    return fail(err);
            } else {
                const Vec3 c0 = nurbs_curve_point(path, nurbs_curve_u_min(path));
                const Vec3 c1 = nurbs_curve_point(path, nurbs_curve_u_max(path));
                if (!nurbs_surface_to_solid_and_node(s, surf, true, c0, true, c1, false, {},
                                                     false, {}, name, node_name, nu, nv, volume,
                                                     tris, err))
                    return fail(err);
            }
            r.ok = true;
            r.message = "sweep '" + name + "': profile '" + pname + "' along path '" + pathn +
                        "', solid '" + name + "' volume " + std::to_string(volume) + ", " +
                        std::to_string(tris) + " triangles in mesh node '" + node_name + "'";
            r.data["solid"] = name;
            r.data["volume"] = volume;
            r.data["triangles"] = tris;
        } else {
            r.ok = true;
            r.message = "sweep '" + name + "': surface of profile '" + pname + "' along path '" +
                        pathn + "', no solid: " + no_solid;
            r.data["solid"] = nullptr;
            r.data["no_solid_reason"] = no_solid;
        }
        return r;
    }

    if (kind == "revolve") {
        const std::string pname = require_str(op, "profile", "");
        const int pi = find_curve(s, pname);
        if (pi < 0) return fail("revolve: no curve '" + pname + "'");
        const std::string name = require_str(op, "name", "Revolve");
        if (find_surface(s, name) >= 0)
            return fail("revolve: a surface named '" + name + "' already exists");
        const NurbsCurve profile = s.curves[pi];
        if (find_solid(s, name) >= 0)
            return fail("revolve: a solid named '" + name + "' already exists");
        NurbsSurface surf;
        std::string err;
        if (!nurbs_revolve_surface(profile, surf, err)) return fail(err);
        surf.name = name;
        s.surfaces.push_back(surf);
        const int nu = std::max(2, std::min(512, static_cast<int>(require_f(op, "nu", 64))));
        const int nv = std::max(2, std::min(512, static_cast<int>(require_f(op, "nv", 64))));
        const std::string node_name = require_str(op, "target", name);
        // The revolution closes in v by itself. The u ends need caps
        // only when the profile is open: a profile point on the axis
        // is a pole (its ring collapses to one vertex, so the cap
        // fan skips itself), and a closed profile (a torus) needs no
        // cap at all — capping its seam ring would put a disc inside
        // the torus.
        const bool need_caps = !profile.closed;
        const Vec3 c0{0, 0, profile.points.front().z};
        const Vec3 c1{0, 0, profile.points.back().z};
        double volume = 0;
        int tris = 0;
        if (!nurbs_surface_to_solid_and_node(s, surf, false, {}, false, {}, need_caps, c0,
                                             need_caps, c1, name, node_name, nu, nv, volume,
                                             tris, err))
            return fail(err);
        OpResult r = ok("revolve '" + name + "': profile '" + pname +
                        "' revolved about Z, solid '" + name + "' volume " +
                        std::to_string(volume) + ", " + std::to_string(tris) +
                        " triangles in mesh node '" + node_name + "'");
        r.data = {{"name", name},
                  {"surface", name},
                  {"solid", name},
                  {"volume", volume},
                  {"triangles", tris}};
        return r;
    }

    // 2D sketches (v2.0 P7 slice 4). A sketch is geometry plus
    // constraints in Scene::sketches, addressed by name. The solver
    // runs in double precision over the flat parameter vector; the
    // ops below take doubles from the JSON, so a DSL line (float
    // tokens) rounds its inputs to float first while JSON-RPC is
    // exact. sketch_solve never fails a conflicting system: it
    // reports "conflicting" with the worst constraint named.
    if (kind == "sketch_create") {
        const std::string name = require_str(op, "name", "Sketch");
        if (find_sketch(s, name) >= 0)
            return fail("sketch_create: a sketch named '" + name + "' already exists");
        Sketch sk;
        sk.name = name;
        s.sketches.push_back(std::move(sk));
        return ok("sketch '" + name + "' created");
    }

    if (kind == "sketch_add") {
        const std::string sname = require_str(op, "sketch", require_str(op, "name", ""));
        const int si = find_sketch(s, sname);
        if (si < 0) return fail("sketch_add: no sketch '" + sname + "'");
        const std::string kinds = lower_copy(require_str(op, "kind", ""));
        SketchGeom g;
        if (kinds == "point") g.kind = SketchGeomKind::Point;
        else if (kinds == "line") g.kind = SketchGeomKind::Line;
        else if (kinds == "circle") g.kind = SketchGeomKind::Circle;
        else if (kinds == "arc") g.kind = SketchGeomKind::Arc;
        else
            return fail("sketch_add: unknown geometry kind '" + kinds +
                        "' (point, line, circle, arc)");
        auto read_xy = [&](const char* key, double& x, double& y) {
            if (!op.contains(key) || !op[key].is_array() || op[key].size() < 2) return false;
            x = op[key][0].get<double>();
            y = op[key][1].get<double>();
            return true;
        };
        auto read_num = [&](const char* key, double dflt) {
            return op.contains(key) && op[key].is_number() ? op[key].get<double>() : dflt;
        };
        constexpr double kDeg = 3.14159265358979323846 / 180.0;
        if (g.kind == SketchGeomKind::Point) {
            double x = 0, y = 0;
            bool have = read_xy("point", x, y);
            if (!have && op.contains("points") && op["points"].is_array() &&
                !op["points"].empty() && op["points"][0].is_array() &&
                op["points"][0].size() >= 2) {
                x = op["points"][0][0].get<double>();
                y = op["points"][0][1].get<double>();
                have = true;
            }
            if (!have) return fail("sketch_add: a point needs 'point' [x, y]");
            g.p = {x, y};
        } else if (g.kind == SketchGeomKind::Line) {
            if (!op.contains("points") || !op["points"].is_array() ||
                op["points"].size() < 2 || !op["points"][0].is_array() ||
                !op["points"][1].is_array() || op["points"][0].size() < 2 ||
                op["points"][1].size() < 2)
                return fail("sketch_add: a line needs 'points' [[x1, y1], [x2, y2]]");
            g.p = {op["points"][0][0].get<double>(), op["points"][0][1].get<double>(),
                   op["points"][1][0].get<double>(), op["points"][1][1].get<double>()};
        } else if (g.kind == SketchGeomKind::Circle) {
            double cx = 0, cy = 0;
            if (!read_xy("center", cx, cy))
                return fail("sketch_add: a circle needs 'center' [x, y] and 'radius'");
            const double r = read_num("radius", -1);
            g.p = {cx, cy, r};
        } else {
            double cx = 0, cy = 0;
            if (!read_xy("center", cx, cy))
                return fail("sketch_add: an arc needs 'center' [x, y], 'radius', 'a0', 'a1'");
            const double r = read_num("radius", -1);
            const double a0 = read_num("a0", 0) * kDeg;
            const double a1 = read_num("a1", 0) * kDeg;
            g.p = {cx, cy, r, a0, a1};
        }
        std::string verr;
        if (!sketch_validate_geom(g, verr)) return fail("sketch_add: " + verr);
        Sketch& sk = s.sketches[static_cast<size_t>(si)];
        sk.geoms.push_back(g);
        OpResult r = ok("sketch '" + sname + "': " + sketch_geom_kind_name(g.kind) + " " +
                        std::to_string(sk.geoms.size() - 1) + " added");
        r.data = {{"sketch", sname},
                  {"index", static_cast<int>(sk.geoms.size() - 1)},
                  {"kind", sketch_geom_kind_name(g.kind)}};
        return r;
    }

    if (kind == "sketch_constrain") {
        const std::string sname = require_str(op, "sketch", require_str(op, "name", ""));
        const int si = find_sketch(s, sname);
        if (si < 0) return fail("sketch_constrain: no sketch '" + sname + "'");
        const std::string types = lower_copy(require_str(op, "type", ""));
        SketchConstraint c;
        if (types == "coincident") c.kind = SketchConstraintKind::Coincident;
        else if (types == "horizontal") c.kind = SketchConstraintKind::Horizontal;
        else if (types == "vertical") c.kind = SketchConstraintKind::Vertical;
        else if (types == "parallel") c.kind = SketchConstraintKind::Parallel;
        else if (types == "perpendicular") c.kind = SketchConstraintKind::Perpendicular;
        else if (types == "equal") c.kind = SketchConstraintKind::Equal;
        else if (types == "distance") c.kind = SketchConstraintKind::Distance;
        else if (types == "fixed") c.kind = SketchConstraintKind::Fixed;
        else
            return fail("sketch_constrain: unknown constraint type '" + types +
                        "' (coincident, horizontal, vertical, parallel, perpendicular, "
                        "equal, distance, fixed)");
        auto parse_ref = [&](const char* key) {
            SketchRef ref;
            if (!op.contains(key)) return ref;
            const auto& jr = op[key];
            if (jr.is_number_integer()) {
                ref.geom = jr.get<int>();
            } else if (jr.is_array() && !jr.empty() && jr[0].is_number_integer()) {
                ref.geom = jr[0].get<int>();
                if (jr.size() >= 2 && jr[1].is_string()) ref.part = jr[1].get<std::string>();
            }
            return ref;
        };
        c.a = parse_ref("a");
        c.b = parse_ref("b");
        c.value = op.contains("value") && op["value"].is_number() ? op["value"].get<double>()
                                                                  : 0;
        if (op.contains("at") && op["at"].is_array() && op["at"].size() >= 2) {
            c.at.x = op["at"][0].get<double>();
            c.at.y = op["at"][1].get<double>();
        }
        Sketch& sk = s.sketches[static_cast<size_t>(si)];
        std::string verr;
        if (!sketch_validate_constraint(sk, c, verr)) return fail("sketch_constrain: " + verr);
        sk.constraints.push_back(c);
        OpResult r = ok("sketch '" + sname + "': " + types + " constraint " +
                        std::to_string(sk.constraints.size() - 1) + " added");
        r.data = {{"sketch", sname},
                  {"index", static_cast<int>(sk.constraints.size() - 1)},
                  {"type", types}};
        return r;
    }

    if (kind == "sketch_solve" || kind == "sketch_report") {
        const std::string sname = require_str(op, "sketch", require_str(op, "name", ""));
        const int si = find_sketch(s, sname);
        if (si < 0) return fail(std::string(kind) + ": no sketch '" + sname + "'");
        Sketch& sk = s.sketches[static_cast<size_t>(si)];
        if (kind == "sketch_solve") {
            std::string serr;
            if (!sketch_solve(sk, serr)) return fail("sketch_solve: " + serr);
        }
        OpResult r = ok("sketch '" + sname + "': " +
                        (sk.status.empty() ? std::string("not solved yet") : sk.status) +
                        ", max residual " + std::to_string(sk.max_residual) + ", dof " +
                        std::to_string(sk.dof) + ", " +
                        std::to_string(sk.solve_iterations) + " iterations");
        r.data = sketch_report_json(sk);
        return r;
    }

    if (kind == "sketch_extrude") {
        const std::string sname = require_str(op, "sketch", require_str(op, "name", ""));
        const int si = find_sketch(s, sname);
        if (si < 0) return fail("sketch_extrude: no sketch '" + sname + "'");
        const double depth = op.contains("depth") && op["depth"].is_number()
                                 ? op["depth"].get<double>()
                                 : 1.0;
        const double chord_tol = op.contains("chord_tol") && op["chord_tol"].is_number()
                                     ? op["chord_tol"].get<double>()
                                     : 1e-3;
        const std::string name = require_str(op, "result", sname + "_solid");
        if (find_solid(s, name) >= 0)
            return fail("sketch_extrude: a solid named '" + name + "' already exists");
        Solid solid;
        std::string err;
        if (!sketch_extrude(s.sketches[static_cast<size_t>(si)], depth, chord_tol, solid, err))
            return fail(err);
        solid.name = name;
        const SolidStats st = solid_stats(solid);
        s.solids.push_back(std::move(solid));
        OpResult r = ok("sketch '" + sname + "' extruded by " + std::to_string(depth) +
                        ": solid '" + name + "', " + std::to_string(st.faces) +
                        " faces, volume " + std::to_string(st.volume));
        r.data = {{"sketch", sname},
                  {"solid", name},
                  {"depth", depth},
                  {"volume", st.volume},
                  {"faces", st.faces},
                  {"verts", st.verts}};
        return r;
    }

    if (kind == "describe") {
        return ok(describe_scene(s).dump(2));
    }

    if (kind == "triangulate") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("triangulate: no mesh");
        if (!triangulate_faces(*mesh, s.face_sel)) {
            if (mutates) doc.undo_once();
            return fail("triangulate failed");
        }
        return ok("triangulated " + std::to_string(mesh->faces.size()) + " faces");
    }

    if (kind == "poke") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("poke: no mesh");
        std::vector<int> neu;
        if (!poke_faces(*mesh, s.face_sel, neu)) {
            if (mutates) doc.undo_once();
            return fail("poke failed");
        }
        s.edit_mode = EditMode::Face;
        s.face_sel = neu;
        return ok("poked " + std::to_string(neu.size()) + " faces");
    }

    if (kind == "flip" || kind == "flip_normals") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("flip: no mesh");
        if (!flip_faces(*mesh, s.face_sel)) {
            if (mutates) doc.undo_once();
            return fail("flip failed");
        }
        return ok("flipped faces");
    }

    if (kind == "dissolve") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("dissolve: no mesh");
        std::vector<int> neu;
        if (!dissolve_faces(*mesh, s.face_sel, neu)) {
            if (mutates) doc.undo_once();
            return fail("dissolve: select faces");
        }
        s.face_sel = neu;
        s.edit_mode = EditMode::Face;
        return ok("dissolved to " + std::to_string(neu.size()) + " faces");
    }

    if (kind == "duplicate_faces") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("duplicate_faces: no mesh");
        std::vector<int> faces = s.face_sel;
        if (faces.empty() && op.contains("region") && op["region"].is_string())
            faces = faces_matching(*mesh, op["region"].get<std::string>());
        float amt = require_f(op, "amount", 0.0f);
        std::vector<int> neu;
        if (!duplicate_faces_mesh(*mesh, faces, amt, neu)) {
            if (mutates) doc.undo_once();
            return fail("duplicate_faces: select faces");
        }
        s.edit_mode = EditMode::Face;
        s.face_sel = neu;
        return ok("duplicated " + std::to_string(neu.size()) + " faces");
    }

    if (kind == "separate") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("separate: no mesh");
        int ni = s.selection;
        std::vector<int> faces = s.face_sel;
        if (faces.empty()) return fail("separate: select faces");
        Mesh part;
        part.name = mesh->name + "_sep";
        std::set<uint32_t> used;
        for (int fi : faces)
            if (fi >= 0 && fi < int(mesh->faces.size()))
                for (uint32_t v : mesh->faces[fi].v) used.insert(v);
        std::map<uint32_t, uint32_t> remap;
        for (uint32_t v : used) {
            remap[v] = uint32_t(part.positions.size());
            part.positions.push_back(mesh->positions[v]);
        }
        for (int fi : faces) {
            if (fi < 0 || fi >= int(mesh->faces.size())) continue;
            Face nf;
            for (uint32_t v : mesh->faces[fi].v) nf.v.push_back(remap[v]);
            part.faces.push_back(std::move(nf));
        }
        mesh_sync_render(part);
        delete_faces_mesh(*mesh, faces);
        s.meshes.push_back(std::move(part));
        Node n = s.nodes[ni];
        n.id = 0;
        n.name = s.unique_name(n.name + "_sep");
        n.mesh = int(s.meshes.size()) - 1;
        n.translation.x += 1.2f;
        int pi = s.add_node(std::move(n));
        s.selection = pi;
        s.face_sel.clear();
        s.edit_mode = EditMode::Object;
        return ok("separated " + s.nodes[pi].name);
    }

    if (kind == "weld" || kind == "weld_distance") {
        // Honour an explicit target (#584): these ops read the
        // selection, and after an import nothing is selected, so
        // weld target=Ball failed "no mesh" on a scene full of mesh.
        if (op.contains("target") || op.contains("id")) {
            int ti = resolve_node(s, op);
            if (ti >= 0) s.selection = ti;
        }
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("weld: no mesh");
        float d = require_f(op, "distance", require_f(op, "amount", 0.001f));
        const MeshStats before = mesh_stats(*mesh);
        const size_t verts_before = mesh->positions.size();
        if (!weld_distance(*mesh, d)) {
            if (mutates) doc.undo_once();
            // Name the state, not just the refusal (#584): holes
            // present + nothing in range means the gap is wider
            // than the distance given.
            return fail("weld: nothing within distance " + std::to_string(d) +
                        " (" + std::to_string(before.boundary_edges) +
                        " boundary edges / holes present; increase 'distance' "
                        "to close them)");
        }
        s.vert_sel.clear();
        const MeshStats after = mesh_stats(*mesh);
        std::string msg = "welded to " + std::to_string(mesh->positions.size()) +
                          " verts";
        if (after.boundary_edges > 0)
            msg += "; warning: " + std::to_string(after.boundary_edges) +
                   " boundary edges (holes) remain";
        return {true,
                msg,
                {{"verts_before", static_cast<int>(verts_before)},
                 {"verts_after", static_cast<int>(mesh->positions.size())},
                 {"holes_before", before.boundary_edges},
                 {"holes_after", after.boundary_edges},
                 {"watertight", after.watertight()}}};
    }

    if (kind == "smooth") {
        if (op.contains("target") || op.contains("id")) {
            int ti = resolve_node(s, op);
            if (ti >= 0) s.selection = ti;
        }
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("smooth: no mesh");
        auto vs = current_verts(s, *mesh);
        float f = require_f(op, "factor", require_f(op, "amount", 0.5f));
        int it = 1;
        if (op.contains("iters") && op["iters"].is_number()) it = std::max(1, int(op["iters"].get<float>()));
        else if (op.contains("iterations") && op["iterations"].is_number())
            it = std::max(1, int(op["iterations"].get<float>()));
        const MeshStats before = mesh_stats(*mesh);
        if (!smooth_verts(*mesh, vs, f, it)) {
            if (mutates) doc.undo_once();
            return fail("smooth failed");
        }
        const MeshStats after = mesh_stats(*mesh);
        std::string msg = "smoothed " + std::to_string(vs.size()) + " verts";
        if (after.boundary_edges > before.boundary_edges)
            msg += "; warning: holes " + std::to_string(before.boundary_edges) +
                   " -> " + std::to_string(after.boundary_edges) +
                   " boundary edges";
        return {true,
                msg,
                {{"verts", static_cast<int>(vs.size())},
                 {"holes_before", before.boundary_edges},
                 {"holes_after", after.boundary_edges},
                 {"watertight", after.watertight()}}};
    }

    if (kind == "push") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("push: no mesh");
        auto vs = current_verts(s, *mesh);
        float a = require_f(op, "amount", 0.1f);
        if (!push_verts(*mesh, vs, a)) {
            if (mutates) doc.undo_once();
            return fail("push failed");
        }
        return ok("pushed " + std::to_string(vs.size()) + " verts");
    }

    if (kind == "sphere" || kind == "to_sphere") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("sphere: no mesh");
        auto vs = current_verts(s, *mesh);
        float f = require_f(op, "factor", require_f(op, "amount", 1.0f));
        if (!to_sphere(*mesh, vs, f)) {
            if (mutates) doc.undo_once();
            return fail("sphere failed");
        }
        return ok("to sphere");
    }

    if (kind == "flatten") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("flatten: no mesh");
        auto vs = current_verts(s, *mesh);
        Vec3 ax{0, 1, 0};
        parse_axis(require_str(op, "axis", "y"), ax);
        if (!flatten_verts(*mesh, vs, ax)) {
            if (mutates) doc.undo_once();
            return fail("flatten failed");
        }
        return ok("flattened");
    }

    if (kind == "randomize") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("randomize: no mesh");
        auto vs = current_verts(s, *mesh);
        float a = require_f(op, "amount", 0.05f);
        if (!randomize_verts(*mesh, vs, a)) {
            if (mutates) doc.undo_once();
            return fail("randomize failed");
        }
        return ok("randomized");
    }

    if (kind == "apply") {
        int i = resolve_node(s, op);
        if (i < 0) i = s.selection;
        if (i < 0) return fail("apply: no target");
        Node& n = s.nodes[i];
        if (n.type != NodeType::Mesh || n.mesh < 0) return fail("apply: not a mesh");
        Mesh& mesh = s.meshes[n.mesh];
        Mat4 R = euler_xyz(n.rotation_deg);
        Mat4 S = scale(n.scale);
        Mat4 X = mul(R, S);
        for (auto& p : mesh.positions) p = transform_point(X, p);
        mesh_sync_render(mesh);
        n.rotation_deg = {0, 0, 0};
        n.scale = {1, 1, 1};
        return ok("applied transform " + n.name);
    }

    if (kind == "bisect") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("bisect: no mesh");
        Vec3 ax{0, 1, 0};
        parse_axis(require_str(op, "axis", "y"), ax);
        float d = require_f(op, "distance", require_f(op, "offset", 0.0f));
        if (!bisect_mesh(*mesh, ax, d)) {
            if (mutates) doc.undo_once();
            return fail("bisect failed");
        }
        s.face_sel.clear();
        return ok("bisected " + std::to_string(mesh->faces.size()) + " faces");
    }

    if (kind == "snap") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("snap: no mesh");
        auto vs = current_verts(s, *mesh);
        float g = require_f(op, "grid", require_f(op, "amount", 0.1f));
        if (!snap_verts(*mesh, vs, g)) {
            if (mutates) doc.undo_once();
            return fail("snap failed");
        }
        return ok("snapped");
    }

    if (kind == "split") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("split: no mesh");
        if (s.face_sel.empty()) return fail("split: select faces");
        if (!split_region(*mesh, s.face_sel)) {
            if (mutates) doc.undo_once();
            return fail("split failed");
        }
        return ok("split region");
    }

    if (kind == "connect") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("connect: no mesh");
        if (s.vert_sel.size() < 2) return fail("connect: select 2 verts");
        if (!connect_verts(*mesh, s.vert_sel[0], s.vert_sel[1])) {
            if (mutates) doc.undo_once();
            return fail("connect: verts not on a face");
        }
        return ok("connected verts");
    }

    if (kind == "grow" || kind == "select_more") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("grow: no mesh");
        if (s.edit_mode == EditMode::Face || !s.face_sel.empty()) {
            s.face_sel = grow_faces(*mesh, s.face_sel);
            s.edit_mode = EditMode::Face;
            return ok("grew to " + std::to_string(s.face_sel.size()) + " faces");
        }
        if (s.edit_mode == EditMode::Edge || !s.edge_sel.empty()) {
            s.edge_sel = grow_edges(*mesh, s.edge_sel);
            s.edit_mode = EditMode::Edge;
            return ok("grew to " + std::to_string(s.edge_sel.size()) + " edges");
        }
        s.vert_sel = grow_verts(*mesh, s.vert_sel);
        s.edit_mode = EditMode::Vert;
        return ok("grew to " + std::to_string(s.vert_sel.size()) + " verts");
    }

    if (kind == "invert") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("invert: no mesh");
        if (s.edit_mode == EditMode::Face || !s.face_sel.empty()) {
            std::set<int> cur(s.face_sel.begin(), s.face_sel.end());
            s.face_sel.clear();
            for (int i = 0; i < int(mesh->faces.size()); ++i)
                if (!cur.count(i)) s.face_sel.push_back(i);
            s.edit_mode = EditMode::Face;
            return ok("inverted " + std::to_string(s.face_sel.size()) + " faces");
        }
        if (s.edit_mode == EditMode::Vert || !s.vert_sel.empty()) {
            std::set<uint32_t> cur(s.vert_sel.begin(), s.vert_sel.end());
            s.vert_sel.clear();
            for (uint32_t i = 0; i < mesh->positions.size(); ++i)
                if (!cur.count(i)) s.vert_sel.push_back(i);
            s.edit_mode = EditMode::Vert;
            return ok("inverted " + std::to_string(s.vert_sel.size()) + " verts");
        }
        return fail("invert: nothing selected");
    }

    if (kind == "linked") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("linked: no mesh");
        s.face_sel = linked_faces(*mesh, s.face_sel);
        s.edit_mode = EditMode::Face;
        return ok("linked " + std::to_string(s.face_sel.size()) + " faces");
    }

    if (kind == "move" || kind == "set_translation") {
        int i = resolve_node(s, op);
        if (i < 0) return fail("move: no target");
        s.nodes[i].translation = require_vec3(op, "translation", s.nodes[i].translation);
        return ok("moved " + s.nodes[i].name);
    }

    if (kind == "translate") {
        // Refuse rather than default to a zero delta. A missing or misspelled key
        // used to translate by nothing and still report success, which is the worst
        // possible answer: the caller is told the move happened and it did not.
        if (!op.contains("delta") && !op.contains("vec")) {
            return fail("translate: supply the movement as delta: [x, y, z]");
        }
        Vec3 d = op.contains("delta") ? require_vec3(op, "delta", {0, 0, 0})
                                       : require_vec3(op, "vec", {0, 0, 0});
        if (length(d) < 1e-9f) {
            return fail("translate: delta is zero, so there is nothing to move");
        }
        Mesh* mesh = s.selected_mesh();
        if (mesh && s.edit_mode != EditMode::Object) {
            std::vector<uint32_t> vs = s.vert_sel;
            if (vs.empty() && s.edit_mode == EditMode::Face) vs = verts_of_faces(*mesh, s.face_sel);
            if (vs.empty() && s.edit_mode == EditMode::Edge) {
                std::set<uint32_t> u;
                for (Edge e : s.edge_sel) {
                    u.insert(e.a);
                    u.insert(e.b);
                }
                vs.assign(u.begin(), u.end());
            }
            if (!vs.empty() && translate_verts(*mesh, vs, d))
                return ok("translated " + std::to_string(vs.size()) + " verts");
        }
        int i = resolve_node(s, op);
        if (i < 0) return fail("translate: no target");
        s.nodes[i].translation += d;
        return ok("translated " + s.nodes[i].name);
    }

    if (kind == "rotate" || kind == "set_rotation") {
        int i = resolve_node(s, op);
        if (i < 0) return fail("rotate: no target");
        if (op.contains("delta")) s.nodes[i].rotation_deg += require_vec3(op, "delta");
        else s.nodes[i].rotation_deg = require_vec3(op, "rotation", s.nodes[i].rotation_deg);
        return ok("rotated " + s.nodes[i].name);
    }

    if (kind == "scale" || kind == "set_scale") {
        int i = resolve_node(s, op);
        if (i < 0) return fail("scale: no target");
        s.nodes[i].scale = require_vec3(op, "scale", s.nodes[i].scale);
        return ok("scaled " + s.nodes[i].name);
    }

    if (kind == "color" || kind == "set_material") {
        int i = resolve_node(s, op);
        if (i < 0) return fail("material: no target");
        Node& n = s.nodes[i];
        if (n.material < 0) {
            n.material = add_material(s, {0.72f, 0.73f, 0.76f});
        }
        Material& m = s.materials[n.material];
        if (op.contains("albedo")) {
            // DSL-authored colours are sRGB display values, so an albedo
            // set through this op is recorded as sRGB and the exporters
            // convert it. Without this a colour set here and then
            // re-imported from glTF would be treated as linear twice.
            m.albedo = require_vec3(op, "albedo", m.albedo);
            m.albedo_space = ColorSpace::SRGB;
        }
        if (op.contains("roughness")) m.roughness = require_f(op, "roughness", m.roughness);
        if (op.contains("metallic")) m.metallic = require_f(op, "metallic", m.metallic);
        if (op.contains("emission")) m.emission = require_f(op, "emission", m.emission);
        // PBR core fields (v4.0 P5): opacity, alpha mode, double-sided,
        // normal scale, occlusion strength. Out-of-range values are
        // refused, not clamped: a material that silently means something
        // else is a lying material.
        if (op.contains("opacity")) {
            const float v = require_f(op, "opacity", m.opacity);
            if (v < 0.0f || v > 1.0f) {
                if (mutates) doc.undo_once();
                return fail("set_material: opacity must be 0..1, got " + std::to_string(v));
            }
            m.opacity = v;
        }
        if (op.contains("alpha_mode")) {
            const std::string v = require_str(op, "alpha_mode", "");
            if (v == "opaque") {
                m.alpha_mode = Material::AlphaMode::Opaque;
            } else if (v == "mask") {
                m.alpha_mode = Material::AlphaMode::Mask;
            } else if (v == "blend") {
                m.alpha_mode = Material::AlphaMode::Blend;
            } else {
                if (mutates) doc.undo_once();
                return fail("set_material: alpha_mode must be opaque, mask or blend, got '" +
                            v + "'");
            }
        }
        if (op.contains("alpha_cutoff")) {
            const float v = require_f(op, "alpha_cutoff", m.alpha_cutoff);
            if (v <= 0.0f || v >= 1.0f) {
                if (mutates) doc.undo_once();
                return fail("set_material: alpha_cutoff must be in (0, 1), got " +
                            std::to_string(v));
            }
            m.alpha_cutoff = v;
        }
        if (op.contains("double_sided") && op["double_sided"].is_boolean())
            m.double_sided = op["double_sided"].get<bool>();
        if (op.contains("normal_scale")) {
            const float v = require_f(op, "normal_scale", m.normal_scale);
            if (!(v > 0.0f)) {
                if (mutates) doc.undo_once();
                return fail("set_material: normal_scale must be > 0, got " + std::to_string(v));
            }
            m.normal_scale = v;
        }
        if (op.contains("occlusion_strength")) {
            const float v = require_f(op, "occlusion_strength", m.occlusion_strength);
            if (v < 0.0f || v > 1.0f) {
                if (mutates) doc.undo_once();
                return fail("set_material: occlusion_strength must be 0..1, got " +
                            std::to_string(v));
            }
            m.occlusion_strength = v;
        }
        // SSS (v2.0 P11 slice 2): slab transmission, 0 = opaque.
        // Out-of-range values are refused, not clamped: a material
        // that silently means something else is a lying material.
        if (op.contains("sss")) {
            const float v = require_f(op, "sss", m.sss);
            if (v < 0.0f || v > 1.0f) {
                if (mutates) doc.undo_once();
                return fail("set_material: sss must be 0..1, got " + std::to_string(v));
            }
            m.sss = v;
        }
        if (op.contains("sss_scale")) {
            const float v = require_f(op, "sss_scale", m.sss_scale);
            if (!(v > 0.0f)) {
                if (mutates) doc.undo_once();
                return fail("set_material: sss_scale must be > 0, got " + std::to_string(v));
            }
            m.sss_scale = v;
        }
        {
            std::string terr;
            if (!apply_transmission_fields(m, op, terr, "set_material")) {
                if (mutates) doc.undo_once();
                return fail(terr);
            }
        }
        // Feedback the sculpt builds burned iterations without
        // (#584): albedo multiplies the base-colour texture
        // (glTF baseColorFactor semantics), so a colour change on a
        // textured part tints rather than replaces — and on a shared
        // material it recolours every sibling using it. Say both.
        std::vector<std::string> warnings;
        if (op.contains("albedo") && m.tex_base_color >= 0 &&
            m.tex_base_color < static_cast<int>(s.textures.size())) {
            warnings.push_back(
                "material '" + m.name + "' has base_color texture '" +
                s.textures[static_cast<size_t>(m.tex_base_color)].name +
                "'; albedo multiplies the texture (tint), it does not "
                "replace it — set albedo white to see the texture as-is");
        }
        std::vector<std::string> shared;
        for (const Node& other : s.nodes)
            if (other.material == n.material && other.name != n.name)
                shared.push_back(other.name);
        if (!shared.empty()) {
            std::string list;
            for (size_t k = 0; k < shared.size() && k < 8; ++k)
                list += (k ? ", " : "") + shared[k];
            if (shared.size() > 8)
                list += ", +" + std::to_string(shared.size() - 8) + " more";
            warnings.push_back("material '" + m.name + "' is shared with " +
                               list + "; this change recolours them too");
        }
        std::string msg = "material " + n.name;
        for (const std::string& w : warnings) msg += "; warning: " + w;
        return {true,
                msg,
                {{"material", m.name},
                 {"warnings", warnings},
                 {"shared_with", shared},
                 {"has_base_color_texture", m.tex_base_color >= 0}}};
    }

    if (kind == "parent") {
        int i = resolve_node(s, op);
        if (i < 0) return fail("parent: no child");
        std::string p = require_str(op, "parent");
        if (p.empty() || p == "none") {
            s.nodes[i].parent = -1;
            return ok("unparented " + s.nodes[i].name);
        }
        int pi = s.find_node(p);
        if (pi < 0) return fail("parent not found");
        if (pi == i) return fail("cannot parent to self");
        s.nodes[i].parent = pi;
        return ok(s.nodes[i].name + " parented to " + s.nodes[pi].name);
    }

    if (kind == "lookat") {
        int i = resolve_node(s, op);
        if (i < 0 || s.nodes[i].type != NodeType::Camera) {
            i = ensure_default_camera(s);
        }
        Vec3 eye = require_vec3(op, "eye", s.nodes[i].translation);
        Vec3 center = require_vec3(op, "center", {0, 0, 0});
        s.nodes[i].type = NodeType::Camera;
        s.nodes[i].translation = eye;
        s.nodes[i].rotation_deg = camera_euler_from_forward(center - eye);
        s.active_camera = i;
        return ok("camera " + s.nodes[i].name + " aimed");
    }

    // frame: like lookat, but you name what to look at instead of doing the
    // arithmetic yourself. target=<name> | all | scene.
    if (kind == "frame" || kind == "focus") {
        int i = resolve_node(s, op);
        if (i < 0 || s.nodes[i].type != NodeType::Camera) i = ensure_default_camera(s);
        Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
        bool any = false;
        auto add = [&](Vec3 p) {
            lo.x = std::min(lo.x, p.x); lo.y = std::min(lo.y, p.y); lo.z = std::min(lo.z, p.z);
            hi.x = std::max(hi.x, p.x); hi.y = std::max(hi.y, p.y); hi.z = std::max(hi.z, p.z);
            any = true;
        };
        std::string tgt = require_str(op, "target", "");
        int only = tgt.empty() ? -1 : s.find_node(tgt);
        if (!tgt.empty() && only < 0) return fail("frame: no node '" + tgt + "'");
        for (int ni = 0; ni < int(s.nodes.size()); ++ni) {
            if (ni == i || s.nodes[ni].type != NodeType::Mesh) continue;
            if (only >= 0 && ni != only) continue;
            const Node& nd = s.nodes[ni];
            Mat4 W = s.world_matrix(ni);
            // Use the real mesh bounds, not just the pivot: a single object framed
            // by its pivot alone would put the camera inside the object.
            if (nd.mesh >= 0 && nd.mesh < int(s.meshes.size()) && !s.meshes[nd.mesh].positions.empty()) {
                const Mesh& mesh = s.meshes[nd.mesh];
                int lod = mesh.lod;
                if (lod > 0 && lod <= int(mesh.lods.size())) {
                    for (Vec3 p : mesh.lods[lod - 1].positions) add(transform_point(W, p));
                } else {
                    for (Vec3 p : mesh.positions) add(transform_point(W, p));
                }
            } else {
                add(nd.translation);
            }
        }
        if (!any) return fail("frame: nothing to frame");
        Vec3 center = (lo + hi) * 0.5f;
        float radius = std::max(0.25f, length(hi - center));
        float fov = s.nodes[i].fov_deg > 1.0f ? s.nodes[i].fov_deg : 50.0f;
        float margin = require_f(op, "margin", 1.35f);
        if (!finite(margin) || margin < 1.0f) margin = 1.35f;
        float dist = radius / std::tan(deg2rad(fov) * 0.5f) * margin;
        std::string ax = require_str(op, "axis", "iso");
        Vec3 dir = ax == "front" ? Vec3{0, 0, 1}
                 : ax == "side"  ? Vec3{1, 0, 0}
                 : ax == "top"   ? Vec3{0, 1, 0.001f}
                                 : normalize(Vec3{0.78f, 0.52f, 1.0f});
        Vec3 eye = center + normalize(dir) * dist;
        s.nodes[i].translation = eye;
        s.nodes[i].rotation_deg = camera_euler_from_forward(center - eye);
        s.active_camera = i;
        return ok("framed " + (only >= 0 ? s.nodes[only].name : std::string("scene")));
    }

    if (kind == "set_camera") {
        int i = resolve_node(s, op);
        if (i < 0) return fail("camera not found");
        s.active_camera = i;
        if (op.contains("fov")) s.nodes[i].fov_deg = require_f(op, "fov", 50);
        return ok("active camera " + s.nodes[i].name);
    }

    if (kind == "subdivide_surface" || kind == "subsurf" || kind == "catmull_clark") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("subsurf: no mesh");
        int levels = int(require_f(op, "levels", require_f(op, "amount", 1.0f)));
        size_t before = mesh->faces.size();
        if (!catmull_clark(*mesh, levels)) {
            if (mutates) doc.undo_once();
            return fail("subsurf: level count must be 1-4, got " + std::to_string(levels));
        }
        return ok("subdivided " + std::to_string(before) + " faces to " +
                  std::to_string(mesh->faces.size()) + ", " +
                  std::to_string(mesh->positions.size()) + " verts");
    }

    if (kind == "wireframe") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("wireframe: no mesh");
        float t = require_f(op, "thickness", require_f(op, "amount", 0.02f));
        size_t before = mesh->faces.size();
        if (!wireframe_mesh(*mesh, t)) {
            if (mutates) doc.undo_once();
            return fail("wireframe: mesh has no edges, or thickness is not positive");
        }
        return ok("wireframe " + std::to_string(before) + " faces to " +
                  std::to_string(mesh->faces.size()) + ", thickness " + std::to_string(t));
    }

    if (kind == "shrinkwrap") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("shrinkwrap: no mesh");
        int ti = resolve_node(s, op);
        if (ti < 0 || ti >= static_cast<int>(s.nodes.size()) ||
            s.nodes[static_cast<size_t>(ti)].mesh < 0)
            return fail("shrinkwrap: name a target mesh node");
        const Mesh& target = s.meshes[static_cast<size_t>(s.nodes[static_cast<size_t>(ti)].mesh)];
        if (&target == mesh) return fail("shrinkwrap: target is the same mesh");
        float w = require_f(op, "weight", 1.0f);
        if (!shrinkwrap_mesh(*mesh, target, w)) {
            if (mutates) doc.undo_once();
            return fail("shrinkwrap: nothing to wrap, or weight is not in (0, 1]");
        }
        return ok("shrinkwrapped " + std::to_string(mesh->positions.size()) + " verts onto " +
                  s.nodes[static_cast<size_t>(ti)].name + " at weight " + std::to_string(w));
    }

    if (kind == "symmetrize" || kind == "mirror_symmetry") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("symmetrize: no mesh");
        std::string ax = lower_copy(require_str(op, "axis", "x"));
        int axis = ax == "x" ? 0 : (ax == "y" ? 1 : (ax == "z" ? 2 : -1));
        if (axis < 0) return fail("symmetrize: axis must be x, y or z");
        size_t before = mesh->faces.size();
        if (!symmetrize_mesh(*mesh, axis)) {
            if (mutates) doc.undo_once();
            return fail("symmetrize: no face lies wholly on one side of the " + ax + " plane");
        }
        return ok("symmetrized across " + ax + ": " + std::to_string(before) + " faces to " +
                  std::to_string(mesh->faces.size()) + ", " +
                  std::to_string(mesh->positions.size()) + " verts");
    }

    if (kind == "boundary") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("boundary: no mesh");
        std::vector<int> b = boundary_faces(*mesh);
        return {true, std::to_string(b.size()) + " boundary faces of " +
                         std::to_string(mesh->faces.size()),
                {{"boundary_faces", b.size()}, {"total_faces", mesh->faces.size()}}};
    }

    if (kind == "extrude_individual") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("extrude_individual: no mesh");
        std::vector<int> faces = s.face_sel;
        if (faces.empty()) return fail("extrude_individual: select faces first");
        float amount = require_f(op, "amount", 0.0f);
        std::vector<int> ns;
        if (!extrude_individual(*mesh, faces, amount, ns)) {
            if (mutates) doc.undo_once();
            return fail("extrude_individual: amount must be non-zero");
        }
        s.face_sel = ns;
        return ok("extruded " + std::to_string(ns.size()) + " faces individually by " +
                  std::to_string(amount));
    }

    if (kind == "rotate_verts") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("rotate_verts: no mesh");
        std::vector<uint32_t> vs = current_verts(s, *mesh);
        Vec3 e = require_vec3(op, "rotation", {0, 0, 0});
        if (length(e) < 1e-9f) e = require_vec3(op, "delta", {0, 0, 0});
        if (!rotate_verts(*mesh, vs, e)) {
            if (mutates) doc.undo_once();
            return fail("rotate_verts: no vertices to rotate");
        }
        return ok("rotated " + std::to_string(vs.size()) + " verts by " +
                  std::to_string(e.x) + "," + std::to_string(e.y) + "," + std::to_string(e.z));
    }

    if (kind == "scale_verts") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("scale_verts: no mesh");
        std::vector<uint32_t> vs = current_verts(s, *mesh);
        Vec3 s3 = require_vec3(op, "scale", {1, 1, 1});
        if (op.contains("factor")) {
            float f = require_f(op, "factor", 1.0f);
            s3 = {f, f, f};
        }
        if (!scale_verts(*mesh, vs, s3)) {
            if (mutates) doc.undo_once();
            return fail("scale_verts: no vertices, or a scale component is zero");
        }
        return ok("scaled " + std::to_string(vs.size()) + " verts by " +
                  std::to_string(s3.x) + "," + std::to_string(s3.y) + "," + std::to_string(s3.z));
    }

    if (kind == "shear_verts") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("shear_verts: no mesh");
        std::vector<uint32_t> vs = current_verts(s, *mesh);
        std::string ax = lower_copy(require_str(op, "axis", "x"));
        Vec3 axis = ax == "y" ? Vec3{0, 1, 0} : (ax == "z" ? Vec3{0, 0, 1} : Vec3{1, 0, 0});
        float factor = require_f(op, "factor", require_f(op, "amount", 0.0f));
        if (!shear_verts(*mesh, vs, axis, factor)) {
            if (mutates) doc.undo_once();
            return fail("shear_verts: axis must be x, y or z and factor non-zero");
        }
        return ok("sheared " + std::to_string(vs.size()) + " verts along " + ax + " by " +
                  std::to_string(factor));
    }

    if (kind == "graph_create") {
        const std::string name = require_str(op, "name", "Graph");
        if (s.graph_named(name)) return fail("graph_create: a graph named '" + name + "' exists");
        NodeGraph g;
        g.name = name;
        s.graphs.push_back(std::move(g));
        return {true, "created graph '" + name + "'",
                {{"name", name}, {"index", static_cast<int>(s.graphs.size()) - 1}}};
    }

    if (kind == "graph_node") {
        const std::string gname = require_str(op, "graph", "");
        NodeGraph* g = s.graph_named(gname);
        if (!g) return fail("graph_node: no graph named '" + gname + "'");
        // Canonicalise legacy transform-node aliases (translate/rotate/
        // scale -> mesh_*) so the stored type is never the ambiguous name.
        const std::string type = graph_canonical_node_type(require_str(op, "type", ""));
        // A `group` node instantiates another graph, so its sockets are that
        // graph's exposed parameters rather than a static signature. It is
        // not in the registry, and a target graph with no parameters cannot
        // be instantiated — add one with graph_param first.
        if (type == "group") {
            const std::string target = require_str(op, "target", "");
            if (target.empty()) {
                return fail("graph_node: a group node needs 'target' naming the "
                            "graph it instantiates");
            }
            const std::vector<GraphParam> params = graph_group_params(s.graphs, target);
            if (params.empty()) {
                const NodeGraph* tgt = s.graph_named(target);
                if (!tgt) {
                    std::string known;
                    for (const NodeGraph& cand : s.graphs) {
                        if (!known.empty()) known += ", ";
                        known += cand.name;
                    }
                    return fail("graph_node: no graph named '" + target + "'" +
                                (known.empty() ? std::string()
                                              : " (graphs: " + known + ")"));
                }
                return fail("graph_node: graph '" + target +
                            "' exposes no parameters; add one with graph_param first");
            }
            GraphNode n;
            n.type = type;
            n.name = require_str(op, "name", type + "_" + std::to_string(g->nodes.size()));
            if (g->find_node(n.name) >= 0) {
                return fail("graph_node: '" + gname + "' already has a node named '" +
                            n.name + "'");
            }
            n.target_graph = target;
            n.x = int(require_f(op, "x", 0.0f));
            n.y = int(require_f(op, "y", 0.0f));
            for (const GraphParam& prm : params) {
                SockIn sock;
                sock.name = prm.name;
                sock.literal = prm.def;
                n.inputs.push_back(std::move(sock));
            }
            const int idx = static_cast<int>(g->nodes.size());
            g->nodes.push_back(std::move(n));
            return {true,
                    "added '" + g->nodes[static_cast<size_t>(idx)].name + "' (group over '" +
                        target + "') to '" + gname + "' as node " + std::to_string(idx),
                    {{"graph", gname},
                     {"node", g->nodes[static_cast<size_t>(idx)].name},
                     {"index", idx},
                     {"type", type},
                     {"target", target},
                     {"inputs", params.size()},
                     {"is_output", false}}};
        }
        const std::vector<std::pair<std::string, SockValue::Type>> spec = graph_node_inputs(type);
        if (spec.empty()) {
            std::string known;
            for (const std::string& t : graph_node_types()) {
                if (!known.empty()) known += ", ";
                known += t;
            }
            return fail("graph_node: unknown node type '" + type + "'. Known types: " + known);
        }
        GraphNode n;
        n.type = type;
        n.name = require_str(op, "name", type + "_" + std::to_string(g->nodes.size()));
        if (g->find_node(n.name) >= 0) {
            return fail("graph_node: '" + gname + "' already has a node named '" + n.name + "'");
        }
        n.x = int(require_f(op, "x", 0.0f));
        n.y = int(require_f(op, "y", 0.0f));
        // Seed every socket with the type's default, so a caller can set one value
        // and leave the rest alone, and so describe lists the full signature.
        for (const auto& sp : spec) {
            SockIn sock;
            sock.name = sp.first;
            sock.literal = graph_socket_default(type, sp.first);
            n.inputs.push_back(std::move(sock));
        }
        const int idx = static_cast<int>(g->nodes.size());
        g->nodes.push_back(std::move(n));
        if (type == "output" && g->output_node < 0) g->output_node = idx;
        return {true,
                "added '" + g->nodes[static_cast<size_t>(idx)].name + "' (" + type + ") to '" +
                    gname + "' as node " + std::to_string(idx),
                {{"graph", gname},
                 {"node", g->nodes[static_cast<size_t>(idx)].name},
                 {"index", idx},
                 {"type", type},
                 {"inputs", spec.size()},
                 {"is_output", g->output_node == idx}}};
    }

    if (kind == "graph_param") {
        const std::string gname = require_str(op, "graph", "");
        NodeGraph* g = s.graph_named(gname);
        if (!g) return fail("graph_param: no graph named '" + gname + "'");
        const std::string name = require_str(op, "name", "");
        if (name.empty()) return fail("graph_param: 'name' is required");
        for (const GraphParam& have : g->params) {
            if (have.name == name) {
                return fail("graph_param: graph '" + gname +
                            "' already exposes a parameter named '" + name + "'");
            }
        }
        const int ni = resolve_graph_node(*g, op);
        if (ni < 0) return fail("graph_param: " + graph_node_error(*g, op));
        const GraphNode* n = g->node_at(ni);
        const std::string socket = require_str(op, "socket", "");
        const SockIn* sock = nullptr;
        for (const SockIn& candidate : n->inputs) {
            if (candidate.name == socket) {
                sock = &candidate;
                break;
            }
        }
        if (!sock) {
            std::string known;
            for (const SockIn& candidate : n->inputs) {
                if (!known.empty()) known += ", ";
                known += candidate.name;
            }
            return fail("graph_param: node '" + n->name + "' has no input '" + socket +
                        "'" + (known.empty() ? std::string() : " (inputs: " + known + ")"));
        }
        SockValue::Type declared;
        if (!graph_declared_socket_type(s, *n, socket, declared)) {
            return fail("graph_param: node '" + n->name + "' has no declared input '" +
                        socket + "'");
        }
        if (declared == SockValue::Type::Mesh) {
            return fail("graph_param: socket '" + socket + "' of node '" + n->name +
                        "' is a mesh input, and a mesh cannot be a graph parameter");
        }
        // `type` is optional: when given it must match the socket's declared
        // type, and when absent the declared type is the parameter's type.
        if (op.contains("type") && op["type"].is_string()) {
            const std::string given = op["type"].get<std::string>();
            if (std::string(sock_type_name(declared)) != given) {
                return fail("graph_param: 'type' '" + given + "' does not match socket '" +
                            socket + "' of node '" + n->name + "', which takes a " +
                            sock_type_name(declared));
            }
        }
        // Default value: `value` when given (same JSON-type dispatch as
        // graph_set, numbers crossing float/int), else the socket's own
        // literal when it is the declared type. A socket whose literal was
        // mis-set to another type has no usable default, and the parameter
        // refuses to guess one.
        SockValue def;
        if (op.contains("value")) {
            const auto& jv = op["value"];
            if (jv.is_number()) def = SockValue::of_float(jv.get<float>());
            else if (jv.is_string()) def = SockValue::of_string(jv.get<std::string>());
            else if (jv.is_array() && jv.size() >= 3) {
                def = SockValue::of_vec3({jv[0].get<float>(), jv[1].get<float>(),
                                          jv[2].get<float>()});
            } else {
                if (mutates) doc.undo_once();
                return fail("graph_param: 'value' must be a number, a string, or 3 numbers");
            }
            if (declared == SockValue::Type::Int && def.type == SockValue::Type::Float) {
                def = SockValue::of_int(static_cast<int>(std::lround(def.f)));
            } else if (declared == SockValue::Type::Float &&
                       def.type == SockValue::Type::Int) {
                def = SockValue::of_float(static_cast<float>(def.i));
            }
            if (def.type != declared) {
                if (mutates) doc.undo_once();
                return fail(std::string("graph_param: 'value' is a ") +
                            sock_type_name(def.type) + " but socket '" + socket +
                            "' of node '" + n->name + "' takes a " +
                            sock_type_name(declared));
            }
        } else if (sock->literal.type == declared) {
            def = sock->literal;
        } else {
            if (mutates) doc.undo_once();
            return fail("graph_param: socket '" + socket + "' of node '" + n->name +
                        "' has no usable default (its stored value is a " +
                        sock_type_name(sock->literal.type) + ", not a " +
                        sock_type_name(declared) + "); supply 'value'");
        }
        GraphParam prm;
        prm.name = name;
        prm.type = declared;
        prm.def = def;
        prm.node = n->name;
        prm.socket = socket;
        g->params.push_back(std::move(prm));
        return {true,
                "exposed '" + name + "' (" + sock_type_name(declared) + ") on graph '" +
                    gname + "', driving '" + n->name + "." + socket + "'",
                {{"graph", gname},
                 {"name", name},
                 {"type", sock_type_name(declared)},
                 {"node", n->name},
                 {"socket", socket}}};
    }

    if (kind == "graph_set") {
        const std::string gname = require_str(op, "graph", "");
        NodeGraph* g = s.graph_named(gname);
        if (!g) return fail("graph_set: no graph named '" + gname + "'");
        const int ni = resolve_graph_node(*g, op);
        if (ni < 0) return fail("graph_set: " + graph_node_error(*g, op));
        GraphNode* n = g->node_at(ni);
        // Named "socket" rather than "input": the Python client rewrites any field
        // called "input" into an absolute path, because import and export use it as a
        // filename. Passing a socket name there silently arrived as
        // "/cwd/primitive" and no socket ever matched.
        const std::string input = require_str(op, "socket", "");
        SockIn* sock = nullptr;
        for (SockIn& candidate : n->inputs) {
            if (candidate.name == input) {
                sock = &candidate;
                break;
            }
        }
        if (!sock) {
            std::string known;
            for (const SockIn& candidate : n->inputs) {
                if (!known.empty()) known += ", ";
                known += candidate.name;
            }
            return fail("graph_set: node '" + n->name + "' has no input '" + input +
                        "'. It has: " + known);
        }
        // The literal is chosen by the JSON type, so a caller does not have to
        // spell out which variant of a numeric socket it means.
        SockValue v;
        if (op.contains("value")) {
            const auto& jv = op["value"];
            if (jv.is_number()) v = SockValue::of_float(jv.get<float>());
            else if (jv.is_string()) v = SockValue::of_string(jv.get<std::string>());
            else if (jv.is_array() && jv.size() >= 3) {
                v = SockValue::of_vec3({jv[0].get<float>(), jv[1].get<float>(),
                                        jv[2].get<float>()});
            } else {
                return fail("graph_set: 'value' must be a number, a string, or 3 numbers");
            }
        } else if (op.contains("vec3")) {
            v = SockValue::of_vec3(require_vec3(op, "vec3", {0, 0, 0}));
        } else if (op.contains("string")) {
            v = SockValue::of_string(require_str(op, "string", ""));
        } else if (op.contains("number")) {
            v = SockValue::of_float(require_f(op, "number", 0.0f));
        } else {
            return fail("graph_set: supply 'value', or one of vec3, string, number");
        }
        if (sock->linked()) sock->link_node = -1;  // an explicit value unlinks
        sock->literal = v;
        sock->literal_set = true;
        // Choosing the op an `op` node wraps creates its other sockets: the
        // socket set depends on the op, so the node is re-seeded here, and a
        // name the op table does not wrap is refused rather than leaving a
        // node whose sockets mean nothing.
        if (n->type == "op" && input == "op") {
            std::string rerr;
            if (!graph_op_reseed(*n, rerr)) {
                if (mutates) doc.undo_once();
                return fail("graph_set: " + rerr);
            }
        }
        return {true,
                "set '" + n->name + "'." + input + " to " +
                    (v.type == SockValue::Type::Vec3
                         ? ("(" + std::to_string(v.v.x) + ", " + std::to_string(v.v.y) + ", " +
                            std::to_string(v.v.z) + ")")
                         : (v.type == SockValue::Type::String ? v.s
                                                              : std::to_string(v.f))),
                {{"graph", gname}, {"node", n->name}, {"input", input},
                 {"linked", sock->linked()}}};
    }

    if (kind == "graph_link") {
        const std::string gname = require_str(op, "graph", "");
        NodeGraph* g = s.graph_named(gname);
        if (!g) return fail("graph_link: no graph named '" + gname + "'");
        const int to_i = resolve_graph_node(*g, op);
        if (to_i < 0) return fail("graph_link: " + graph_node_error(*g, op));
        const std::string from_name = require_str(op, "from", "");
        const int from_i = g->find_node(from_name);
        if (from_i < 0) {
            return fail("graph_link: no node named '" + from_name + "' in '" + gname + "'");
        }
        if (from_i == to_i) {
            return fail("graph_link: a node cannot be linked to itself ('" + from_name + "')");
        }
        GraphNode* to = g->node_at(to_i);
        GraphNode* from = g->node_at(from_i);
        // Named "socket" rather than "input": the Python client rewrites any field
        // called "input" into an absolute path, because import and export use it as a
        // filename. Passing a socket name there silently arrived as
        // "/cwd/primitive" and no socket ever matched.
        const std::string input = require_str(op, "socket", "");
        SockIn* sock = nullptr;
        for (SockIn& candidate : to->inputs) {
            if (candidate.name == input) {
                sock = &candidate;
                break;
            }
        }
        if (!sock) return fail("graph_link: node '" + to->name + "' has no input '" + input + "'");
        sock->link_node = from_i;
        sock->link_sock = int(require_f(op, "from_socket", 0.0f));
        return {true,
                "linked " + from->name + " -> " + to->name + "." + input,
                {{"graph", gname}, {"from", from->name}, {"to", to->name},
                 {"input", input}, {"socket", sock->link_sock}}};
    }

    if (kind == "graph_unlink") {
        const std::string gname = require_str(op, "graph", "");
        NodeGraph* g = s.graph_named(gname);
        if (!g) return fail("graph_unlink: no graph named '" + gname + "'");
        const int ni = resolve_graph_node(*g, op);
        if (ni < 0) return fail("graph_unlink: " + graph_node_error(*g, op));
        GraphNode* n = g->node_at(ni);
        // Named "socket" rather than "input": the Python client rewrites any field
        // called "input" into an absolute path, because import and export use it as a
        // filename. Passing a socket name there silently arrived as
        // "/cwd/primitive" and no socket ever matched.
        const std::string input = require_str(op, "socket", "");
        for (SockIn& candidate : n->inputs) {
            if (candidate.name == input) {
                if (!candidate.linked()) {
                    return fail("graph_unlink: '" + n->name + "." + input +
                                "' is not linked");
                }
                candidate.link_node = -1;
                candidate.literal_set = false;
                return {true, "unlinked " + n->name + "." + input + ", literal restored",
                        {{"graph", gname}, {"node", n->name}, {"input", input}}};
            }
        }
        return fail("graph_unlink: node '" + n->name + "' has no input '" + input + "'");
    }

    if (kind == "graph_delete_node") {
        const std::string gname = require_str(op, "graph", "");
        NodeGraph* g = s.graph_named(gname);
        if (!g) return fail("graph_delete_node: no graph named '" + gname + "'");
        const int ni = resolve_graph_node(*g, op);
        if (ni < 0) return fail("graph_delete_node: " + graph_node_error(*g, op));
        const std::string name = g->nodes[static_cast<size_t>(ni)].name;
        g->nodes.erase(g->nodes.begin() + ni);
        // Deleting shifts every later index, so links must be repaired or they
        // silently start feeding the wrong node.
        for (GraphNode& n : g->nodes) {
            for (SockIn& sk : n.inputs) {
                if (sk.link_node < 0) continue;
                if (sk.link_node == ni) {
                    sk.link_node = -1;
                } else if (sk.link_node > ni) {
                    sk.link_node -= 1;
                }
            }
        }
        if (g->output_node == ni) g->output_node = -1;
        else if (g->output_node > ni) g->output_node -= 1;
        return {true, "deleted '" + name + "' from '" + gname + "', links repaired",
                {{"graph", gname}, {"deleted", name}, {"nodes", g->nodes.size()}}};
    }

    if (kind == "graph_info") {
        const std::string gname = require_str(op, "graph", "");
        const NodeGraph* g = s.graph_named(gname);
        if (!g) return fail("graph_info: no graph named '" + gname + "'");
        nlohmann::json nodes = nlohmann::json::array();
        int link_count = 0;
        for (size_t i = 0; i < g->nodes.size(); ++i) {
            const GraphNode& n = g->nodes[i];
            nlohmann::json jn = nlohmann::json::object();
            jn["name"] = n.name;
            jn["type"] = n.type;
            jn["index"] = static_cast<int>(i);
            jn["x"] = n.x;
            jn["y"] = n.y;
            jn["inputs"] = nlohmann::json::array();
            for (const SockIn& sk : n.inputs) {
                nlohmann::json js = nlohmann::json::object();
                js["name"] = sk.name;
                if (sk.linked()) {
                    js["from"] = g->nodes[static_cast<size_t>(sk.link_node)].name;
                    ++link_count;
                } else if (sk.literal.type == SockValue::Type::Vec3) {
                    js["value"] = nlohmann::json::array(
                        {sk.literal.v.x, sk.literal.v.y, sk.literal.v.z});
                } else if (sk.literal.type == SockValue::Type::String) {
                    js["value"] = sk.literal.s;
                } else if (sk.literal.type == SockValue::Type::Int) {
                    js["value"] = sk.literal.i;
                } else {
                    js["value"] = sk.literal.f;
                }
                jn["inputs"].push_back(std::move(js));
            }
            nodes.push_back(std::move(jn));
        }
        nlohmann::json params = nlohmann::json::array();
        for (const GraphParam& prm : g->params) {
            nlohmann::json jp = nlohmann::json::object();
            jp["name"] = prm.name;
            jp["type"] = sock_type_name(prm.type);
            jp["node"] = prm.node;
            jp["socket"] = prm.socket;
            if (prm.def.type == SockValue::Type::Vec3) {
                jp["default"] = nlohmann::json::array({prm.def.v.x, prm.def.v.y, prm.def.v.z});
            } else if (prm.def.type == SockValue::Type::String) {
                jp["default"] = prm.def.s;
            } else if (prm.def.type == SockValue::Type::Int) {
                jp["default"] = prm.def.i;
            } else {
                jp["default"] = prm.def.f;
            }
            params.push_back(std::move(jp));
        }
        return {true,
                "'" + gname + "': " + std::to_string(g->nodes.size()) + " nodes, " +
                    std::to_string(link_count) + " links, " +
                    std::to_string(g->params.size()) + " parameters, output " +
                    (g->output_node >= 0 ? g->nodes[static_cast<size_t>(g->output_node)].name
                                         : std::string("none")),
                {{"graph", gname},
                 {"nodes", nodes},
                 {"params", params},
                 {"node_count", g->nodes.size()},
                 {"links", link_count},
                 {"output_node", g->output_node >= 0
                                      ? g->nodes[static_cast<size_t>(g->output_node)].name
                                      : std::string("none")}}};
    }

    if (kind == "graph_types") {
        nlohmann::json list = nlohmann::json::array();
        for (const std::string& t : graph_node_types()) {
            nlohmann::json jt = nlohmann::json::object();
            jt["type"] = t;
            nlohmann::json ins = nlohmann::json::array();
            for (const auto& sp : graph_node_inputs(t)) {
                nlohmann::json js = nlohmann::json::object();
                js["name"] = sp.first;
                js["type"] = sock_type_name(sp.second);
                ins.push_back(std::move(js));
            }
            jt["inputs"] = std::move(ins);
            if (t == "op") {
                // The op algebra: which Kilnz ops an `op` node can wrap,
                // and each one's parameters. The node's sockets are created
                // from this table when its `op` socket is set.
                nlohmann::json ops = nlohmann::json::array();
                for (const std::string& o : graph_op_names()) {
                    nlohmann::json jo = nlohmann::json::object();
                    jo["op"] = o;
                    nlohmann::json oins = nlohmann::json::array();
                    for (const auto& sp : graph_op_inputs(o)) {
                        nlohmann::json js = nlohmann::json::object();
                        js["name"] = sp.first;
                        js["type"] = sock_type_name(sp.second);
                        oins.push_back(std::move(js));
                    }
                    jo["inputs"] = std::move(oins);
                    ops.push_back(std::move(jo));
                }
                jt["ops"] = std::move(ops);
            }
            if (t == "group") {
                jt["note"] = "inputs come from the target graph's parameters "
                             "(graph_param); pass 'target' when creating the node";
            }
            list.push_back(std::move(jt));
        }
        return {true, std::to_string(list.size()) + " node types",
                {{"types", list}}};
    }

    if (kind == "graph_evaluate") {
        const std::string gname = require_str(op, "graph", "");
        const NodeGraph* g = s.graph_named(gname);
        if (!g) return fail("graph_evaluate: no graph named '" + gname + "'");
        int forced = -1;
        if (op.contains("node")) {
            forced = resolve_graph_node(*g, op);
            if (forced < 0) return fail("graph_evaluate: " + graph_node_error(*g, op));
        }
        const GraphResult r = evaluate_graph_in(s.graphs, *g, forced, &s);
        if (!r.ok) {
            std::string msg = "graph_evaluate: " + r.error;
            if (!r.failed_node.empty()) msg += " (at node '" + r.failed_node + "')";
            return fail(msg);
        }
        const std::string out_name = require_str(op, "name", gname + "_result");
        Mesh mesh = r.mesh;
        mesh.name = out_name;
        if (!mesh.name.empty()) mesh.name[0] = static_cast<char>(std::toupper(mesh.name[0]));
        s.meshes.push_back(std::move(mesh));
        const int mi = static_cast<int>(s.meshes.size()) - 1;
        Node n;
        n.type = NodeType::Mesh;
        n.name = out_name;
        n.mesh = mi;
        n.material = 0;
        const int ni = s.add_node(n);
        s.selection = ni;
        s.edit_mode = EditMode::Object;
        s.face_sel.clear();
        s.edge_sel.clear();
        s.vert_sel.clear();
        const MeshStats& st = r.stats;
        // One outcome row per node, so the caller can check each step of
        // the graph — what a node produced, not just what the output did.
        nlohmann::json outcomes = nlohmann::json::array();
        for (const GraphNodeOutcome& oc : r.node_outcomes) {
            nlohmann::json jo = nlohmann::json::object();
            jo["name"] = oc.name;
            jo["type"] = oc.type;
            jo["evaluated"] = oc.evaluated;
            if (!oc.evaluated) {
                outcomes.push_back(std::move(jo));
                continue;
            }
            jo["kind"] = oc.value_type;
            if (oc.value_type == "mesh") {
                jo["verts"] = oc.stats.verts;
                jo["triangles"] = oc.stats.faces;
                jo["volume"] = oc.volume;
                jo["watertight"] = oc.stats.watertight() && oc.stats.non_finite == 0;
                jo["boundary_edges"] = oc.stats.boundary_edges;
                jo["nonmanifold_edges"] = oc.stats.nonmanifold_edges;
                jo["degenerate_faces"] = oc.stats.degenerate_faces;
                if (oc.have_bounds) {
                    jo["bounds_min"] =
                        nlohmann::json::array({oc.bmin[0], oc.bmin[1], oc.bmin[2]});
                    jo["bounds_max"] =
                        nlohmann::json::array({oc.bmax[0], oc.bmax[1], oc.bmax[2]});
                }
            } else if (oc.value_type == "float") {
                jo["value"] = oc.f;
            } else if (oc.value_type == "int") {
                jo["value"] = oc.i;
            } else if (oc.value_type == "vec3") {
                jo["value"] = nlohmann::json::array({oc.v.x, oc.v.y, oc.v.z});
            } else if (oc.value_type == "string") {
                jo["value"] = oc.s;
            }
            outcomes.push_back(std::move(jo));
        }
        return {true,
                "graph '" + gname + "' evaluated " + std::to_string(r.nodes_evaluated) +
                    " nodes into '" + out_name + "': " + std::to_string(st.faces) +
                    " faces, " + std::to_string(st.verts) + " verts, " +
                    (st.watertight() ? "watertight" : "NOT watertight: " +
                        std::to_string(st.boundary_edges) + " boundary, " +
                        std::to_string(st.nonmanifold_edges) + " non-manifold") +
                    ", volume " + std::to_string(st.signed_volume),
                {{"graph", gname},
                 {"name", out_name},
                 {"nodes_evaluated", r.nodes_evaluated},
                 {"nodes", outcomes},
                 {"faces", st.faces},
                 {"verts", st.verts},
                 {"boundary_edges", st.boundary_edges},
                 {"nonmanifold_edges", st.nonmanifold_edges},
                 {"degenerate_faces", st.degenerate_faces},
                 {"non_finite_verts", st.non_finite},
                 {"watertight", st.watertight() && st.non_finite == 0},
                 {"surface_area", st.surface_area},
                 {"signed_volume", st.signed_volume}}};
    }

    if (kind == "graph_delete") {
        const std::string gname = require_str(op, "graph", "");
        const int gi = s.find_graph(gname);
        if (gi < 0) return fail("graph_delete: no graph named '" + gname + "'");
        s.graphs.erase(s.graphs.begin() + gi);
        return {true, "deleted graph '" + gname + "', " + std::to_string(s.graphs.size()) +
                         " remain",
                {{"deleted", gname}, {"remaining", s.graphs.size()}}};
    }

    // Material shader graphs (v4.0 P5). A shader graph is one material
    // expressed as nodes, evaluated to the same Material struct
    // `set_material` writes — see scene.hpp for the node registry.
    // Mutating ops push undo like any other; shader_eval and pbr_check
    // are read-only.
    if (kind == "shader_create") {
        const std::string name = require_str(op, "name", "Shader");
        if (s.shader_named(name)) return fail("shader_create: a shader named '" + name + "' exists");
        ShaderGraph g;
        g.name = name;
        s.shaders.push_back(std::move(g));
        return {true, "created shader '" + name + "'",
                {{"name", name}, {"index", static_cast<int>(s.shaders.size()) - 1}}};
    }

    if (kind == "shader_node") {
        const std::string gname = require_str(op, "graph", "");
        ShaderGraph* g = s.shader_named(gname);
        if (!g) return fail("shader_node: no shader named '" + gname + "'");
        const std::string type = require_str(op, "type", "");
        const std::vector<std::pair<std::string, SockValue>> spec = shader_node_inputs(type);
        if (spec.empty()) {
            std::string known;
            for (const std::string& t : shader_node_types()) {
                if (!known.empty()) known += ", ";
                known += t;
            }
            return fail("shader_node: unknown node type '" + type + "'. Known types: " + known);
        }
        ShaderNode n;
        n.type = type;
        n.name = require_str(op, "name", type + "_" + std::to_string(g->nodes.size()));
        if (g->find_node(n.name) >= 0) {
            return fail("shader_node: '" + gname + "' already has a node named '" + n.name + "'");
        }
        n.x = int(require_f(op, "x", 0.0f));
        n.y = int(require_f(op, "y", 0.0f));
        // Seed every socket with the type's default, so a caller can set one
        // value and leave the rest alone, and so describe lists the full
        // signature. The output node's sockets are the exception in
        // meaning, not in form: an untouched output socket keeps the base
        // material's value at evaluation (see shader_evaluate).
        for (const auto& sp : spec) {
            SockIn sock;
            sock.name = sp.first;
            sock.literal = sp.second;
            n.inputs.push_back(std::move(sock));
        }
        const int idx = static_cast<int>(g->nodes.size());
        g->nodes.push_back(std::move(n));
        return {true,
                "added '" + g->nodes[static_cast<size_t>(idx)].name + "' (" + type + ") to '" +
                    gname + "' as node " + std::to_string(idx),
                {{"graph", gname},
                 {"node", g->nodes[static_cast<size_t>(idx)].name},
                 {"index", idx},
                 {"type", type},
                 {"output_kind", shader_node_output_kind(type)},
                 {"inputs", spec.size()}}};
    }

    if (kind == "shader_set") {
        const std::string gname = require_str(op, "graph", "");
        ShaderGraph* g = s.shader_named(gname);
        if (!g) return fail("shader_set: no shader named '" + gname + "'");
        const int ni = resolve_shader_node(*g, op);
        if (ni < 0) return fail("shader_set: " + shader_node_error(*g, op));
        ShaderNode* n = g->node_at(ni);
        // Named "socket" rather than "input": the Python client rewrites any
        // field called "input" into an absolute path (see graph_set).
        const std::string input = require_str(op, "socket", "");
        SockIn* sock = nullptr;
        for (SockIn& candidate : n->inputs) {
            if (candidate.name == input) {
                sock = &candidate;
                break;
            }
        }
        if (!sock) {
            std::string known;
            for (const SockIn& candidate : n->inputs) {
                if (!known.empty()) known += ", ";
                known += candidate.name;
            }
            return fail("shader_set: node '" + n->name + "' has no input '" + input +
                        "'. It has: " + known);
        }
        // The literal is chosen by the JSON type, so a caller does not have to
        // spell out which variant of a numeric socket it means.
        SockValue v;
        if (op.contains("value")) {
            const auto& jv = op["value"];
            if (jv.is_number()) v = SockValue::of_float(jv.get<float>());
            else if (jv.is_string()) v = SockValue::of_string(jv.get<std::string>());
            else if (jv.is_array() && jv.size() >= 3) {
                v = SockValue::of_vec3({jv[0].get<float>(), jv[1].get<float>(),
                                        jv[2].get<float>()});
            } else {
                return fail("shader_set: 'value' must be a number, a string, or 3 numbers");
            }
        } else if (op.contains("vec3")) {
            v = SockValue::of_vec3(require_vec3(op, "vec3", {0, 0, 0}));
        } else if (op.contains("string")) {
            v = SockValue::of_string(require_str(op, "string", ""));
        } else if (op.contains("number")) {
            v = SockValue::of_float(require_f(op, "number", 0.0f));
        } else {
            return fail("shader_set: supply 'value', or one of vec3, string, number");
        }
        if (sock->linked()) sock->link_node = -1;  // an explicit value unlinks
        sock->literal = v;
        sock->literal_set = true;
        return {true,
                "set '" + n->name + "'." + input + " to " +
                    (v.type == SockValue::Type::Vec3
                         ? ("(" + std::to_string(v.v.x) + ", " + std::to_string(v.v.y) + ", " +
                            std::to_string(v.v.z) + ")")
                         : (v.type == SockValue::Type::String ? v.s
                                                              : std::to_string(v.f))),
                {{"graph", gname}, {"node", n->name}, {"input", input},
                 {"linked", sock->linked()}}};
    }

    if (kind == "shader_link") {
        const std::string gname = require_str(op, "graph", "");
        ShaderGraph* g = s.shader_named(gname);
        if (!g) return fail("shader_link: no shader named '" + gname + "'");
        const int to_i = resolve_shader_node(*g, op);
        if (to_i < 0) return fail("shader_link: " + shader_node_error(*g, op));
        const std::string from_name = require_str(op, "from", "");
        const int from_i = g->find_node(from_name);
        if (from_i < 0) {
            return fail("shader_link: no node named '" + from_name + "' in '" + gname + "'");
        }
        if (from_i == to_i) {
            return fail("shader_link: a node cannot be linked to itself ('" + from_name + "')");
        }
        ShaderNode* to = g->node_at(to_i);
        ShaderNode* from = g->node_at(from_i);
        const std::string input = require_str(op, "socket", "");
        SockIn* sock = nullptr;
        for (SockIn& candidate : to->inputs) {
            if (candidate.name == input) {
                sock = &candidate;
                break;
            }
        }
        if (!sock) return fail("shader_link: node '" + to->name + "' has no input '" + input + "'");
        // A link into the output node is type-checked at evaluation, like
        // every other link; checking here would need the source's output
        // kind, which the registry already records, but a linked value's
        // kind is what matters (a mix node outputs vec3 or float depending
        // on its inputs), so the check belongs to the evaluator.
        sock->link_node = from_i;
        sock->link_sock = int(require_f(op, "from_socket", 0.0f));
        return {true,
                "linked " + from->name + " -> " + to->name + "." + input,
                {{"graph", gname}, {"from", from->name}, {"to", to->name},
                 {"input", input}, {"socket", sock->link_sock}}};
    }

    if (kind == "shader_unlink") {
        const std::string gname = require_str(op, "graph", "");
        ShaderGraph* g = s.shader_named(gname);
        if (!g) return fail("shader_unlink: no shader named '" + gname + "'");
        const int ni = resolve_shader_node(*g, op);
        if (ni < 0) return fail("shader_unlink: " + shader_node_error(*g, op));
        ShaderNode* n = g->node_at(ni);
        const std::string input = require_str(op, "socket", "");
        for (SockIn& candidate : n->inputs) {
            if (candidate.name == input) {
                if (!candidate.linked()) {
                    return fail("shader_unlink: '" + n->name + "." + input +
                                "' is not linked");
                }
                candidate.link_node = -1;
                candidate.literal_set = false;
                return {true, "unlinked " + n->name + "." + input + ", literal restored",
                        {{"graph", gname}, {"node", n->name}, {"input", input}}};
            }
        }
        return fail("shader_unlink: node '" + n->name + "' has no input '" + input + "'");
    }

    if (kind == "shader_delete_node") {
        const std::string gname = require_str(op, "graph", "");
        ShaderGraph* g = s.shader_named(gname);
        if (!g) return fail("shader_delete_node: no shader named '" + gname + "'");
        const int ni = resolve_shader_node(*g, op);
        if (ni < 0) return fail("shader_delete_node: " + shader_node_error(*g, op));
        const std::string name = g->nodes[static_cast<size_t>(ni)].name;
        g->nodes.erase(g->nodes.begin() + ni);
        // Deleting shifts every later index, so links must be repaired or they
        // silently start feeding the wrong node.
        for (ShaderNode& n : g->nodes) {
            for (SockIn& sk : n.inputs) {
                if (sk.link_node < 0) continue;
                if (sk.link_node == ni) {
                    sk.link_node = -1;
                } else if (sk.link_node > ni) {
                    sk.link_node -= 1;
                }
            }
        }
        return {true, "deleted '" + name + "' from '" + gname + "', links repaired",
                {{"graph", gname}, {"deleted", name}, {"nodes", g->nodes.size()}}};
    }

    if (kind == "shader_delete") {
        const std::string gname = require_str(op, "graph", "");
        const int gi = s.find_shader(gname);
        if (gi < 0) return fail("shader_delete: no shader named '" + gname + "'");
        s.shaders.erase(s.shaders.begin() + gi);
        return {true, "deleted shader '" + gname + "', " + std::to_string(s.shaders.size()) +
                         " remain",
                {{"deleted", gname}, {"remaining", s.shaders.size()}}};
    }

    if (kind == "shader_report") {
        if (!op.contains("graph")) {
            nlohmann::json list = nlohmann::json::array();
            for (const ShaderGraph& g : s.shaders) {
                list.push_back({{"name", g.name},
                                {"nodes", static_cast<int>(g.nodes.size())}});
            }
            return {true,
                    std::to_string(s.shaders.size()) + " shader graph(s)",
                    {{"shaders", list}}};
        }
        const std::string gname = require_str(op, "graph", "");
        const ShaderGraph* g = s.shader_named(gname);
        if (!g) return fail("shader_report: no shader named '" + gname + "'");
        nlohmann::json nodes = nlohmann::json::array();
        for (const ShaderNode& n : g->nodes) {
            nlohmann::json jn = nlohmann::json::object();
            jn["name"] = n.name;
            jn["type"] = n.type;
            jn["output_kind"] = shader_node_output_kind(n.type);
            nlohmann::json sockets = nlohmann::json::array();
            for (const SockIn& sk : n.inputs) {
                nlohmann::json js = nlohmann::json::object();
                js["name"] = sk.name;
                if (sk.linked() && sk.link_node >= 0 &&
                    sk.link_node < static_cast<int>(g->nodes.size())) {
                    js["from"] = g->nodes[static_cast<size_t>(sk.link_node)].name;
                } else if (sk.literal.type == SockValue::Type::Vec3) {
                    js["value"] = nlohmann::json::array(
                        {sk.literal.v.x, sk.literal.v.y, sk.literal.v.z});
                } else if (sk.literal.type == SockValue::Type::String) {
                    js["value"] = sk.literal.s;
                } else if (sk.literal.type == SockValue::Type::Int) {
                    js["value"] = sk.literal.i;
                } else {
                    js["value"] = sk.literal.f;
                }
                js["set"] = sk.literal_set;
                sockets.push_back(std::move(js));
            }
            jn["sockets"] = std::move(sockets);
            nodes.push_back(std::move(jn));
        }
        return {true, "shader '" + gname + "': " + std::to_string(g->nodes.size()) + " node(s)",
                {{"graph", gname}, {"nodes", nodes}}};
    }

    // Evaluate a shader graph without writing anything: the base material
    // is the target node's current material when `target` names a node
    // with one, else a default material. Read-only — pushes no undo state.
    auto shader_eval_impl = [&](bool apply) -> OpResult {
        const std::string gname = require_str(op, "graph", "");
        const ShaderGraph* g = s.shader_named(gname);
        if (!g) {
            return fail(std::string(apply ? "shader_apply: " : "shader_eval: ") +
                        "no shader named '" + gname + "'");
        }
        const std::string verb = apply ? "shader_apply" : "shader_eval";
        Material base;
        Node* target_node = nullptr;
        if (op.contains("target") && op["target"].is_string()) {
            const int ti = s.find_node(op["target"].get<std::string>());
            if (ti < 0)
                return fail(verb + ": no node named '" + op["target"].get<std::string>() + "'");
            target_node = &s.nodes[ti];
            if (target_node->material >= 0 &&
                target_node->material < static_cast<int>(s.materials.size()))
                base = s.materials[target_node->material];
        }
        ShaderEvalResult r = shader_evaluate(s, *g, base);
        nlohmann::json outcomes = nlohmann::json::array();
        for (const ShaderNodeOutcome& oc : r.node_outcomes) {
            nlohmann::json jo = nlohmann::json::object();
            jo["name"] = oc.name;
            jo["type"] = oc.type;
            jo["evaluated"] = oc.evaluated;
            if (oc.evaluated && !oc.value_kind.empty()) {
                jo["kind"] = oc.value_kind;
                // Not named `kind`: the op-sync checker reads `kind == "..."`
                // in this file as op dispatch, and these are value types.
                const std::string& vk = oc.value_kind;
                if (vk == "float") jo["value"] = oc.f;
                if (vk == "vec3")
                    jo["value"] = nlohmann::json::array({oc.v.x, oc.v.y, oc.v.z});
                if (vk == "texture" || vk == "normal") {
                    jo["texture"] = oc.tex;
                    if (vk == "normal") jo["scale"] = oc.scale;
                }
            }
            outcomes.push_back(std::move(jo));
        }
        if (!r.ok) {
            if (apply && mutates) doc.undo_once();
            return {false,
                    verb + ": " + r.error,
                    {{"graph", gname},
                     {"failed_node", r.failed_node},
                     {"nodes", outcomes}}};
        }
        if (apply) {
            if (!target_node)
                return fail("shader_apply: a target node is required to write the material");
            if (target_node->material < 0) {
                target_node->material = add_material(s, {0.72f, 0.73f, 0.76f});
            }
            Material& m = s.materials[target_node->material];
            m = r.material;
            m.name = target_node->name;
            return {true,
                    "shader '" + gname + "' applied to '" + target_node->name + "'",
                    {{"graph", gname},
                     {"target", target_node->name},
                     {"material", material_to_json(s, m)},
                     {"nodes_evaluated", r.nodes_evaluated},
                     {"nodes", outcomes}}};
        }
        return {true,
                "shader '" + gname + "' evaluated " + std::to_string(r.nodes_evaluated) +
                    " node(s)",
                {{"graph", gname},
                 {"material", material_to_json(s, r.material)},
                 {"nodes_evaluated", r.nodes_evaluated},
                 {"nodes", outcomes}}};
    };

    if (kind == "shader_eval") {
        return shader_eval_impl(false);
    }

    if (kind == "shader_apply") {
        return shader_eval_impl(true);
    }

    // glTF 2.0 core PBR compliance (v4.0 P5): every material in the scene
    // (or the target node's material) checked against the core spec's
    // rules for the properties kiln holds — factors in range, textures
    // present, alpha mode consistent, normal scale and occlusion strength
    // in range — plus what the exporter will write for each material.
    // Read-only. Transmission extensions (KHR_materials_transmission /
    // _volume / _ior / _specular) are held since v5 slice 6 and checked
    // here too; other KHR_materials_* are reported as not held.
    if (kind == "pbr_check") {
        std::vector<int> mats;
        if (op.contains("target") && op["target"].is_string()) {
            const int ti = s.find_node(op["target"].get<std::string>());
            if (ti < 0)
                return fail("pbr_check: no node named '" + op["target"].get<std::string>() + "'");
            if (s.nodes[ti].material >= 0) mats.push_back(s.nodes[ti].material);
        } else {
            for (size_t i = 0; i < s.materials.size(); ++i) mats.push_back(static_cast<int>(i));
        }
        nlohmann::json rows = nlohmann::json::array();
        int failures = 0;
        for (int mi : mats) {
            const Material& m = s.materials[mi];
            std::vector<std::string> issues;
            auto in01 = [](float v) { return std::isfinite(v) && v >= 0.0f && v <= 1.0f; };
            if (!in01(m.roughness)) issues.push_back("roughness out of 0..1");
            if (!in01(m.metallic)) issues.push_back("metallic out of 0..1");
            if (!in01(m.emission)) issues.push_back("emission out of 0..1");
            if (!in01(m.opacity)) issues.push_back("opacity out of 0..1");
            if (m.alpha_mode == Material::AlphaMode::Mask &&
                !(m.alpha_cutoff > 0.0f && m.alpha_cutoff < 1.0f))
                issues.push_back("alpha_cutoff must be in (0, 1) for MASK");
            if (!(m.normal_scale > 0.0f) || !std::isfinite(m.normal_scale))
                issues.push_back("normal_scale must be > 0");
            if (!in01(m.occlusion_strength)) issues.push_back("occlusion_strength out of 0..1");
            if (!in01(m.transmission)) issues.push_back("transmission out of 0..1");
            if (!(m.thickness >= 0.0f) || !std::isfinite(m.thickness))
                issues.push_back("thickness must be >= 0");
            if (!(m.ior >= 1.0f && m.ior <= 3.0f)) issues.push_back("ior out of 1..3");
            if (!in01(m.specular_factor)) issues.push_back("specular_factor out of 0..1");
            if (!std::isfinite(m.albedo.x) || !std::isfinite(m.albedo.y) ||
                !std::isfinite(m.albedo.z) || m.albedo.x < 0.0f || m.albedo.x > 1.0f ||
                m.albedo.y < 0.0f || m.albedo.y > 1.0f || m.albedo.z < 0.0f || m.albedo.z > 1.0f)
                issues.push_back("albedo components out of 0..1");
            auto slot_ok = [&](int idx, const char* slot) {
                if (idx != -1 && (idx < 0 || idx >= static_cast<int>(s.textures.size())))
                    issues.push_back(std::string("texture slot '") + slot +
                                     "' names a texture that is not in the scene");
            };
            slot_ok(m.tex_base_color, "base_color");
            slot_ok(m.tex_metallic_roughness, "metallic_roughness");
            slot_ok(m.tex_normal, "normal");
            slot_ok(m.tex_occlusion, "occlusion");
            slot_ok(m.tex_emissive, "emissive");
            if (!issues.empty()) ++failures;
            nlohmann::json row = material_to_json(s, m);
            row["compliant"] = issues.empty();
            row["issues"] = issues;
            row["exports"] = {{"alphaMode",
                               m.alpha_mode == Material::AlphaMode::Mask
                                   ? "MASK"
                                   : (m.alpha_mode == Material::AlphaMode::Blend ? "BLEND"
                                                                                 : "OPAQUE")},
                              {"doubleSided", m.double_sided},
                              {"normalTexture_scale", m.normal_scale},
                              {"occlusionTexture_strength", m.occlusion_strength},
                              {"KHR_materials_transmission", m.transmission},
                              {"KHR_materials_volume_thickness", m.thickness},
                              {"KHR_materials_ior", m.ior}};
            rows.push_back(std::move(row));
        }
        return {true,
                std::to_string(mats.size() - failures) + " of " + std::to_string(mats.size()) +
                    " material(s) glTF 2.0 core compliant",
                {{"materials", rows},
                 {"checked", static_cast<int>(mats.size())},
                 {"compliant", static_cast<int>(mats.size()) - failures},
                 {"failed", failures}}};
    }

    if (kind == "clip_create") {
        const std::string name = require_str(op, "name", "Clip");
        if (s.clip_named(name)) return fail("clip_create: a clip named '" + name + "' exists");
        Clip c;
        c.name = name;
        c.fps = require_f(op, "fps", 24.0f);
        if (!(c.fps > 0.0f)) {
            return fail("clip_create: fps must be greater than 0, got " +
                        std::to_string(c.fps));
        }
        s.clips.push_back(std::move(c));
        s.active_clip = static_cast<int>(s.clips.size()) - 1;
        return {true, "created clip '" + name + "' at " + std::to_string(s.clips.back().fps) +
                         " fps and made it active",
                {{"name", name}, {"fps", s.clips.back().fps}, {"index", s.active_clip}}};
    }

    if (kind == "clip_list") {
        nlohmann::json list = nlohmann::json::array();
        for (size_t i = 0; i < s.clips.size(); ++i) {
            const Clip& c = s.clips[i];
            nlohmann::json e = nlohmann::json::object();
            e["name"] = c.name;
            e["fps"] = c.fps;
            e["tracks"] = c.track_count();
            e["keys"] = c.key_count();
            e["start"] = c.start();
            e["end"] = c.end();
            e["active"] = static_cast<int>(i) == s.active_clip;
            list.push_back(std::move(e));
        }
        return {true, std::to_string(s.clips.size()) + " clips, active " +
                         (s.active() ? s.active()->name : std::string("none")),
                {{"clips", list},
                 {"count", s.clips.size()},
                 {"active_clip", s.active() ? s.active()->name : std::string("none")}}};
    }

    if (kind == "clip_set") {
        const std::string name = require_str(op, "name", "");
        const int idx = s.find_clip(name);
        if (idx < 0) return fail("clip_set: no clip named '" + name + "'");
        s.active_clip = idx;
        return {true, "active clip is now '" + s.clips[static_cast<size_t>(idx)].name + "'",
                {{"name", name}, {"index", idx},
                 {"keys", s.clips[static_cast<size_t>(idx)].key_count()}}};
    }

    if (kind == "clip_delete") {
        const std::string name = require_str(op, "name", "");
        const int idx = s.find_clip(name);
        if (idx < 0) return fail("clip_delete: no clip named '" + name + "'");
        s.clips.erase(s.clips.begin() + idx);
        if (s.active_clip >= static_cast<int>(s.clips.size())) {
            s.active_clip = static_cast<int>(s.clips.size()) - 1;
        }
        if (s.active_clip < 0) s.active_clip = s.clips.empty() ? -1 : 0;
        return {true, "deleted clip '" + name + "', " + std::to_string(s.clips.size()) +
                         " remain",
                {{"deleted", name}, {"remaining", s.clips.size()}}};
    }

    if (kind == "key") {
        Clip* c = s.active();
        if (!c) {
            return fail("key: no active clip. Create one with clip_create first.");
        }
        const int ni = resolve_node(s, op);
        if (ni < 0) return fail("key: no target node");
        const std::string node_name = s.nodes[static_cast<size_t>(ni)].name;
        const int frame = int(require_f(op, "frame", float(s.frame)));

        // `channel` names what is being keyed. When it is absent, key whatever the
        // op actually supplies, which keeps simple calls short.
        std::vector<Channel> channels;
        if (op.contains("channel")) {
            const std::string ch = require_str(op, "channel", "location");
            if (ch == "location" || ch == "translation") channels.push_back(Channel::Location);
            else if (ch == "rotation") channels.push_back(Channel::Rotation);
            else if (ch == "scale") channels.push_back(Channel::Scale);
            else {
                return fail("key: unknown channel '" + ch +
                            "'; use location, rotation or scale");
            }
        } else {
            if (op.contains("translation") || op.contains("location"))
                channels.push_back(Channel::Location);
            if (op.contains("rotation")) channels.push_back(Channel::Rotation);
            if (op.contains("scale")) channels.push_back(Channel::Scale);
        }
        if (channels.empty()) {
            return fail("key: supply a value to key, as translation, rotation or scale");
        }

        std::string mode = require_str(op, "interp", "linear");
        Interp interp = Interp::Linear;
        if (!parse_interp(mode, interp)) {
            return fail("key: unknown interpolation '" + mode +
                        "'; use step, linear or bezier");
        }
        Ease ease = Ease::None;
        if (op.contains("ease") &&
            !parse_ease(require_str(op, "ease", "none"), ease)) {
            return fail("key: unknown easing '" + require_str(op, "ease", "") +
                        "'; use ease_eval with no arguments to list them");
        }

        int written = 0;
        int replaced = 0;
        for (Channel ch : channels) {
            Vec3 value{0, 0, 0};
            if (ch == Channel::Location) value = require_vec3(op, "translation", {0, 0, 0});
            else if (ch == Channel::Rotation) value = require_vec3(op, "rotation", {0, 0, 0});
            else value = require_vec3(op, "scale", {1, 1, 1});

            Track* t = c->track_for(node_name, ch);
            if (!t) {
                Track fresh;
                fresh.node = node_name;
                fresh.channel = ch;
                c->tracks.push_back(std::move(fresh));
                t = &c->tracks.back();
            }
            // Re-keying the same frame must overwrite, not append a duplicate:
            // two keys on one frame make the bracket search ambiguous.
            bool found = false;
            for (Keyframe& k : t->keys) {
                if (k.frame == frame) {
                    k.value = value;
                    k.interp = interp;
                    k.ease = ease;
                    if (op.contains("in_tan"))
                        k.in_tan = require_vec3(op, "in_tan", k.in_tan);
                    if (op.contains("out_tan"))
                        k.out_tan = require_vec3(op, "out_tan", k.out_tan);
                    found = true;
                    ++replaced;
                    break;
                }
            }
            if (!found) {
                Keyframe k;
                k.frame = frame;
                k.value = value;
                k.interp = interp;
                k.ease = ease;
                if (op.contains("in_tan")) k.in_tan = require_vec3(op, "in_tan", {});
                if (op.contains("out_tan")) k.out_tan = require_vec3(op, "out_tan", {});
                t->keys.push_back(k);
            }
            ++written;
        }
        c->sort_keys();
        return {true,
                "keyed " + std::to_string(written) + " channel(s) of '" + node_name +
                    "' at frame " + std::to_string(frame) + " in clip '" + c->name + "'" +
                    (replaced ? " (" + std::to_string(replaced) + " replaced)" : ""),
                {{"clip", c->name},
                 {"node", node_name},
                 {"frame", frame},
                 {"channels", written},
                 {"replaced", replaced},
                 {"keys", c->key_count()},
                 {"interp", mode},
                 {"ease", ease_name(ease)}}};
    }

    if (kind == "retarget") {
        const std::string from = require_str(op, "clip", "");
        const int idx = s.find_clip(from);
        if (idx < 0) return fail("retarget: no clip named '" + from + "'");
        Clip* c = &s.clips[static_cast<size_t>(idx)];
        // Optional name map, for mocap whose joint names differ from the
        // rig's: {"LeftUpLeg": "UpperLeg.L"} renames the tracks before the
        // name match, so a clip is not dropped wholesale for naming.
        int mapped = 0;
        if (op.contains("map") && op["map"].is_object()) {
            for (auto it = op["map"].begin(); it != op["map"].end(); ++it) {
                if (!it.value().is_string()) continue;
                const std::string dst = it.value().get<std::string>();
                for (Track& t : c->tracks)
                    if (t.node == it.key()) {
                        t.node = dst;
                        ++mapped;
                    }
            }
        }
        const int before = c->track_count();
        int dropped = 0;
        if (!retarget_clip(*c, s, &dropped)) {
            return fail("retarget: no track of clip '" + from +
                        "' matched a bone, or the scene has no bones");
        }
        return {true,
                "retargeted '" + from + "': " + std::to_string(before - dropped) +
                    " of " + std::to_string(before) + " tracks matched bones, " +
                    std::to_string(dropped) + " dropped" +
                    (mapped > 0 ? ", " + std::to_string(mapped) + " track(s) renamed by map" : ""),
                {{"clip", from},
                 {"tracks_before", before},
                 {"tracks_after", c->track_count()},
                 {"dropped", dropped},
                 {"mapped", mapped},
                 {"keys", c->key_count()}}};
    }

    if (kind == "frame_at" || kind == "set_frame") {
        const int f = int(require_f(op, "frame", float(s.frame)));
        const int driven = apply_frame(s, f);
        // Constraints compose with the clip: the clip moves the bones, then
        // the constraints pull their targets back to their sources. A scene
        // with no constraints pays nothing here.
        int skipped = 0;
        const int constrained = apply_constraints(s, &skipped);
        if (driven == 0) {
            const Clip* c = s.active();
            if (!c && s.nla_strips.empty() && s.drivers.empty()) {
                return fail("set_frame: no active clip. Create one with "
                            "clip_create, then key something with the key op.");
            }
            return fail("set_frame: nothing drives a node at frame " +
                        std::to_string(f) +
                        " (active clip empty, no NLA strip covers it, "
                        "no driver applied)");
        }
        const Clip* c = s.active();
        return {true,
                "frame " + std::to_string(s.frame) + " applied: " +
                    std::to_string(driven) + " channel(s) driven" +
                    (c ? " by clip '" + c->name + "' (" +
                             std::to_string(c->key_count()) + " keys, range " +
                             std::to_string(c->start()) + ".." +
                             std::to_string(c->end()) + ")"
                       : std::string(" (no active clip)")) +
                    (s.nla_strips.empty()
                         ? ""
                         : ", " + std::to_string(s.nla_strips.size()) +
                               " NLA strip(s) in the stack") +
                    (s.drivers.empty()
                         ? ""
                         : ", " + std::to_string(s.drivers.size()) + " driver(s)"),
                {{"frame", s.frame},
                 {"clip", c ? c->name : std::string("none")},
                 {"tracks", c ? c->track_count() : 0},
                 {"driven", driven},
                 {"keys", c ? c->key_count() : 0},
                 {"start", c ? c->start() : f},
                 {"end", c ? c->end() : f},
                 {"fps", c ? c->fps : 24.0f},
                 {"nla_strips", s.nla_strips.size()},
                 {"drivers", s.drivers.size()},
                 {"constraints", constrained},
                 {"constraints_skipped", skipped}}};
    }

    // Animation, all of it (v4.0 P6): f-curve editing, easing,
    // drivers, NLA layering, baking and path motion planning. The
    // clip/key/interp core, procedural gaits and goal motion plans
    // already existed (Pillar 3, Family I); these ops are the gaps.
    if (kind == "ease_eval") {
        if (!op.contains("ease")) {
            nlohmann::json names = nlohmann::json::array();
            for (int i = 0; i <= 27; ++i)
                names.push_back(ease_name(static_cast<Ease>(i)));
            return {true,
                    std::to_string(names.size()) +
                        " easings (sine/quad/cubic/quart/expo/circ/back/"
                        "bounce/elastic, each in/out/inout, plus none)",
                    {{"easings", names}, {"count", names.size()}}};
        }
        Ease ease = Ease::None;
        if (!parse_ease(require_str(op, "ease", ""), ease))
            return fail("ease_eval: unknown easing '" +
                        require_str(op, "ease", "") + "'");
        const double u = require_f(op, "u", 0.5f);
        if (!(u >= 0.0 && u <= 1.0))
            return fail("ease_eval: u must be between 0 and 1, got " +
                        std::to_string(u));
        return {true,
                std::string(ease_name(ease)) + "(" + std::to_string(u) + ") = " +
                    std::to_string(ease_apply(ease, u)),
                {{"ease", ease_name(ease)},
                 {"u", u},
                 {"value", ease_apply(ease, u)}}};
    }

    if (kind == "curve_report") {
        const std::string clip_name = require_str(op, "clip", "");
        const Clip* c = clip_name.empty() ? s.active() : s.clip_named(clip_name);
        if (!c)
            return fail("curve_report: no clip '" +
                        (clip_name.empty() ? std::string("(active)") : clip_name) + "'");
        const std::string node_filter = require_str(op, "target", "");
        nlohmann::json tracks = nlohmann::json::array();
        for (const Track& t : c->tracks) {
            if (!node_filter.empty() && t.node != node_filter) continue;
            if (op.contains("channel")) {
                Channel want = Channel::Location;
                if (!parse_channel(require_str(op, "channel", ""), want))
                    return fail("curve_report: unknown channel '" +
                                require_str(op, "channel", "") + "'");
                if (t.channel != want) continue;
            }
            nlohmann::json keys = nlohmann::json::array();
            for (const Keyframe& k : t.keys) {
                keys.push_back({{"frame", k.frame},
                                {"value", vec3_arr(k.value)},
                                {"interp", interp_name(k.interp)},
                                {"ease", ease_name(k.ease)},
                                {"in_tan", vec3_arr(k.in_tan)},
                                {"out_tan", vec3_arr(k.out_tan)}});
            }
            nlohmann::json row = {{"node", t.node},
                                  {"channel", channel_name(t.channel)},
                                  {"keys", keys}};
            if (op.contains("frame")) {
                const int f = int(require_f(op, "frame", float(s.frame)));
                std::vector<std::pair<std::string, AnimSample>> samples;
                sample_clip_full(*c, f, samples);
                for (const auto& kv : samples) {
                    if (kv.first != t.node) continue;
                    row["sample_frame"] = f;
                    row["sample"] = vec3_arr(t.channel == Channel::Location
                                                 ? kv.second.location
                                                 : t.channel == Channel::Rotation
                                                       ? kv.second.rotation_deg
                                                       : kv.second.scale);
                }
            }
            tracks.push_back(std::move(row));
        }
        return {true,
                "clip '" + c->name + "': " + std::to_string(tracks.size()) +
                    " curve(s), " + std::to_string(c->key_count()) + " keys, range " +
                    std::to_string(c->start()) + ".." + std::to_string(c->end()),
                {{"clip", c->name},
                 {"fps", c->fps},
                 {"start", c->start()},
                 {"end", c->end()},
                 {"tracks", tracks}}};
    }

    if (kind == "curve_edit") {
        const std::string clip_name = require_str(op, "clip", "");
        Clip* c = clip_name.empty() ? s.active()
                                    : const_cast<Clip*>(s.clip_named(clip_name));
        if (!c)
            return fail("curve_edit: no clip '" +
                        (clip_name.empty() ? std::string("(active)") : clip_name) + "'");
        const std::string node_name = require_str(op, "target", "");
        Channel channel = Channel::Location;
        if (!parse_channel(require_str(op, "channel", "location"), channel))
            return fail("curve_edit: unknown channel '" +
                        require_str(op, "channel", "") + "'");
        Track* t = c->track_for(node_name, channel);
        if (!t)
            return fail("curve_edit: clip '" + c->name + "' has no " +
                        channel_name(channel) + " curve for '" + node_name + "'");
        const std::string action = lower_copy(require_str(op, "action", ""));
        const int frame = int(require_f(op, "frame", float(s.frame)));
        auto find_key = [&](int f) -> Keyframe* {
            for (Keyframe& k : t->keys)
                if (k.frame == f) return &k;
            return nullptr;
        };
        if (action == "delete" || action == "delete_key") {
            const size_t before = t->keys.size();
            t->keys.erase(std::remove_if(t->keys.begin(), t->keys.end(),
                                         [&](const Keyframe& k) {
                                             return k.frame == frame;
                                         }),
                          t->keys.end());
            if (t->keys.size() == before)
                return fail("curve_edit: no key at frame " + std::to_string(frame) +
                            " on '" + node_name + "' " + channel_name(channel));
            if (t->keys.empty()) {
                c->tracks.erase(std::remove_if(c->tracks.begin(), c->tracks.end(),
                                               [&](const Track& tr) {
                                                   return tr.node == node_name &&
                                                          tr.channel == channel;
                                               }),
                                c->tracks.end());
            }
            return {true,
                    "deleted key at frame " + std::to_string(frame) + " from '" +
                        node_name + "' " + channel_name(channel),
                    {{"clip", c->name},
                     {"node", node_name},
                     {"channel", channel_name(channel)},
                     {"deleted_frame", frame},
                     {"keys", c->key_count()}}};
        }
        if (action == "move" || action == "move_key") {
            Keyframe* k = find_key(frame);
            if (!k)
                return fail("curve_edit: no key at frame " + std::to_string(frame));
            const int to = int(require_f(op, "to_frame", float(frame)));
            if (to != frame && find_key(to))
                return fail("curve_edit: a key already exists at frame " +
                            std::to_string(to) + "; delete it first");
            k->frame = to;
            c->sort_keys();
            return {true,
                    "moved key " + std::to_string(frame) + " -> " +
                        std::to_string(to) + " on '" + node_name + "' " +
                        channel_name(channel),
                    {{"clip", c->name},
                     {"node", node_name},
                     {"channel", channel_name(channel)},
                     {"from_frame", frame},
                     {"to_frame", to},
                     {"keys", c->key_count()}}};
        }
        if (action == "set_value" || action == "set_interp" || action == "set_ease" ||
            action == "set_tangents") {
            Keyframe* k = find_key(frame);
            if (!k)
                return fail("curve_edit: no key at frame " + std::to_string(frame));
            if (action == "set_value") {
                if (!op.contains("value"))
                    return fail("curve_edit set_value needs 'value' [x, y, z]");
                k->value = require_vec3(op, "value", k->value);
            } else if (action == "set_interp") {
                if (!parse_interp(require_str(op, "interp", ""), k->interp))
                    return fail("curve_edit: unknown interpolation '" +
                                require_str(op, "interp", "") + "'");
            } else if (action == "set_ease") {
                if (!parse_ease(require_str(op, "ease", ""), k->ease))
                    return fail("curve_edit: unknown easing '" +
                                require_str(op, "ease", "") + "'");
            } else {
                if (op.contains("in_tan"))
                    k->in_tan = require_vec3(op, "in_tan", k->in_tan);
                if (op.contains("out_tan"))
                    k->out_tan = require_vec3(op, "out_tan", k->out_tan);
                if (k->interp != Interp::Bezier) k->interp = Interp::Bezier;
            }
            return {true,
                    action + " on '" + node_name + "' " + channel_name(channel) +
                        " key at frame " + std::to_string(frame),
                    {{"clip", c->name},
                     {"node", node_name},
                     {"channel", channel_name(channel)},
                     {"frame", frame},
                     {"value", vec3_arr(k->value)},
                     {"interp", interp_name(k->interp)},
                     {"ease", ease_name(k->ease)},
                     {"in_tan", vec3_arr(k->in_tan)},
                     {"out_tan", vec3_arr(k->out_tan)}}};
        }
        if (action == "scale_time" || action == "offset_time") {
            const double factor = require_f(op, "factor", 1.0f);
            const int anchor = int(require_f(op, "anchor", float(c->start())));
            const int offset = int(require_f(op, "offset", 0.0f));
            if (action == "scale_time" && !(factor > 0.0))
                return fail("curve_edit scale_time: factor must be > 0, got " +
                            std::to_string(factor));
            // Compute first, refuse on collision, then apply: a
            // half-retimed curve is worse than a refused edit.
            std::vector<int> frames;
            std::set<int> seen;
            for (const Keyframe& k : t->keys) {
                const int nf = action == "scale_time"
                                   ? anchor + static_cast<int>(std::llround(
                                                  (k.frame - anchor) * factor))
                                   : k.frame + offset;
                if (!seen.insert(nf).second)
                    return fail("curve_edit " + action +
                                ": two keys would land on frame " +
                                std::to_string(nf) + "; refused, curve unchanged");
                frames.push_back(nf);
            }
            for (size_t i = 0; i < t->keys.size(); ++i) t->keys[i].frame = frames[i];
            c->sort_keys();
            return {true,
                    action + " on '" + node_name + "' " + channel_name(channel) +
                        ": " + std::to_string(frames.size()) + " keys retimed",
                    {{"clip", c->name},
                     {"node", node_name},
                     {"channel", channel_name(channel)},
                     {"action", action},
                     {"keys", c->key_count()},
                     {"start", c->start()},
                     {"end", c->end()}}};
        }
        return fail("curve_edit: unknown action '" + action +
                    "'; use delete, move, set_value, set_interp, set_ease, "
                    "set_tangents, scale_time or offset_time");
    }

    if (kind == "driver_add") {
        Driver d;
        d.name = require_str(op, "name", "");
        d.source_node = require_str(op, "source", "");
        d.target_node = require_str(op, "target", "");
        if (d.name.empty()) return fail("driver_add needs 'name'");
        for (const Driver& e : s.drivers)
            if (e.name == d.name)
                return fail("driver_add: a driver named '" + d.name + "' exists");
        if (!parse_channel(require_str(op, "source_channel", "location"),
                           d.source_channel))
            return fail("driver_add: unknown source_channel '" +
                        require_str(op, "source_channel", "") + "'");
        if (!parse_channel(require_str(op, "target_channel", "location"),
                           d.target_channel))
            return fail("driver_add: unknown target_channel '" +
                        require_str(op, "target_channel", "") + "'");
        if (!parse_axis(op, "source_axis", d.source_axis) ||
            !parse_axis(op, "target_axis", d.target_axis))
            return fail("driver_add: axis must be x, y or z");
        const Node* src = s.node_by_name(d.source_node);
        const Node* dst = s.node_by_name(d.target_node);
        if (!src) return fail("driver_add: no source node '" + d.source_node + "'");
        if (!dst) return fail("driver_add: no target node '" + d.target_node + "'");
        if (src->type == NodeType::Bone && d.source_channel == Channel::Scale)
            return fail("driver_add: bone '" + d.source_node +
                        "' has no pose scale to drive from");
        if (dst->type == NodeType::Bone && d.target_channel == Channel::Scale)
            return fail("driver_add: bone '" + d.target_node +
                        "' has no pose scale to drive");
        d.mode = lower_copy(require_str(op, "mode", "linear"));
        if (d.mode != "linear" && d.mode != "square" && d.mode != "sqrt" &&
            d.mode != "sine" && d.mode != "abs")
            return fail("driver_add: unknown mode '" + d.mode +
                        "'; use linear, square, sqrt, sine or abs");
        d.scale = require_f(op, "scale", 1.0f);
        d.offset = require_f(op, "offset", 0.0f);
        if (op.contains("min_value") || op.contains("max_value")) {
            d.clamp = true;
            d.min_value = require_f(op, "min_value", -1.0e30f);
            d.max_value = require_f(op, "max_value", 1.0e30f);
            if (d.min_value > d.max_value)
                return fail("driver_add: min_value is above max_value");
        }
        d.enabled = !op.contains("enabled") || op["enabled"].get<bool>();
        if (driver_creates_cycle(s, d))
            return fail("driver_add: '" + d.name +
                        "' would close a dependency cycle (" + d.source_node + " " +
                        channel_name(d.source_channel) + "." +
                        axis_name(d.source_axis) + " -> " + d.target_node + " " +
                        channel_name(d.target_channel) + "." +
                        axis_name(d.target_axis) + ")");
        s.drivers.push_back(d);
        return {true,
                "driver '" + d.name + "': " + d.target_node + " " +
                    channel_name(d.target_channel) + "." + axis_name(d.target_axis) +
                    " = " + d.mode + "(" + d.source_node + " " +
                    channel_name(d.source_channel) + "." + axis_name(d.source_axis) +
                    ")",
                {{"driver", driver_json(s.drivers.back())},
                 {"drivers", s.drivers.size()}}};
    }

    if (kind == "driver_remove") {
        const std::string name = require_str(op, "name", "");
        const size_t before = s.drivers.size();
        s.drivers.erase(std::remove_if(s.drivers.begin(), s.drivers.end(),
                                       [&](const Driver& d) {
                                           return d.name == name;
                                       }),
                        s.drivers.end());
        if (s.drivers.size() == before)
            return fail("driver_remove: no driver named '" + name + "'");
        return {true, "removed driver '" + name + "'",
                {{"removed", name}, {"drivers", s.drivers.size()}}};
    }

    if (kind == "driver_report") {
        nlohmann::json list = nlohmann::json::array();
        for (const Driver& d : s.drivers) list.push_back(driver_json(d));
        return {true, std::to_string(s.drivers.size()) + " driver(s)",
                {{"drivers", list}, {"count", s.drivers.size()}}};
    }

    if (kind == "driver_eval") {
        int skipped = 0;
        const int applied = apply_drivers(s, &skipped);
        return {true,
                "applied " + std::to_string(applied) + " driver(s)" +
                    (skipped ? ", " + std::to_string(skipped) + " skipped" : ""),
                {{"applied", applied}, {"skipped", skipped}}};
    }

    if (kind == "nla_add") {
        NlaStrip st;
        st.name = require_str(op, "name", "");
        st.clip = require_str(op, "clip", "");
        if (st.name.empty()) return fail("nla_add needs 'name'");
        for (const NlaStrip& e : s.nla_strips)
            if (e.name == st.name)
                return fail("nla_add: a strip named '" + st.name + "' exists");
        if (!s.clip_named(st.clip))
            return fail("nla_add: no clip '" + st.clip + "'");
        st.start = int(require_f(op, "start", 1.0f));
        st.repeat = require_f(op, "repeat", 1.0f);
        st.weight = require_f(op, "weight", 1.0f);
        st.fade_in = int(require_f(op, "fade_in", 0.0f));
        st.fade_out = int(require_f(op, "fade_out", 0.0f));
        const std::string blend = lower_copy(require_str(op, "blend", "replace"));
        if (blend == "additive") st.additive = true;
        else if (blend != "replace")
            return fail("nla_add: blend must be replace or additive, got '" +
                        blend + "'");
        if (!(st.repeat > 0.0))
            return fail("nla_add: repeat must be > 0, got " +
                        std::to_string(st.repeat));
        if (st.weight < 0.0 || st.weight > 1.0)
            return fail("nla_add: weight must be between 0 and 1, got " +
                        std::to_string(st.weight));
        if (st.fade_in < 0 || st.fade_out < 0)
            return fail("nla_add: fades must be >= 0 frames");
        st.enabled = !op.contains("enabled") || op["enabled"].get<bool>();
        s.nla_strips.push_back(st);
        return {true,
                "NLA strip '" + st.name + "' (" + st.clip + ") at frames " +
                    std::to_string(st.start) + ".." +
                    std::to_string(nla_strip_end(s, st)) + ", weight " +
                    std::to_string(st.weight) + ", " + blend,
                {{"strip", strip_json(s, s.nla_strips.back())},
                 {"strips", s.nla_strips.size()}}};
    }

    if (kind == "nla_remove") {
        const std::string name = require_str(op, "name", "");
        const size_t before = s.nla_strips.size();
        s.nla_strips.erase(std::remove_if(s.nla_strips.begin(), s.nla_strips.end(),
                                          [&](const NlaStrip& st) {
                                              return st.name == name;
                                          }),
                           s.nla_strips.end());
        if (s.nla_strips.size() == before)
            return fail("nla_remove: no strip named '" + name + "'");
        return {true, "removed NLA strip '" + name + "'",
                {{"removed", name}, {"strips", s.nla_strips.size()}}};
    }

    if (kind == "nla_set") {
        const std::string name = require_str(op, "name", "");
        NlaStrip* st = nullptr;
        for (NlaStrip& e : s.nla_strips)
            if (e.name == name) st = &e;
        if (!st) return fail("nla_set: no strip named '" + name + "'");
        if (op.contains("start")) st->start = int(require_f(op, "start", st->start));
        if (op.contains("repeat")) {
            const double r = require_f(op, "repeat", 1.0f);
            if (!(r > 0.0)) return fail("nla_set: repeat must be > 0");
            st->repeat = r;
        }
        if (op.contains("weight")) {
            const double w = require_f(op, "weight", 1.0f);
            if (w < 0.0 || w > 1.0)
                return fail("nla_set: weight must be between 0 and 1");
            st->weight = w;
        }
        if (op.contains("fade_in"))
            st->fade_in = std::max(0, int(require_f(op, "fade_in", 0.0f)));
        if (op.contains("fade_out"))
            st->fade_out = std::max(0, int(require_f(op, "fade_out", 0.0f)));
        if (op.contains("blend")) {
            const std::string blend = lower_copy(require_str(op, "blend", ""));
            if (blend == "additive") st->additive = true;
            else if (blend == "replace") st->additive = false;
            else return fail("nla_set: blend must be replace or additive");
        }
        if (op.contains("enabled")) st->enabled = op["enabled"].get<bool>();
        if (op.contains("move")) {
            const int to = int(require_f(op, "move", 0.0f));
            if (to < 0 || to >= static_cast<int>(s.nla_strips.size()))
                return fail("nla_set: move index out of range");
            const NlaStrip copy = *st;
            s.nla_strips.erase(std::remove_if(s.nla_strips.begin(),
                                              s.nla_strips.end(),
                                              [&](const NlaStrip& e) {
                                                  return e.name == name;
                                              }),
                               s.nla_strips.end());
            s.nla_strips.insert(s.nla_strips.begin() + to, copy);
            st = &s.nla_strips[static_cast<size_t>(to)];
        }
        return {true, "NLA strip '" + name + "' updated",
                {{"strip", strip_json(s, *st)}, {"strips", s.nla_strips.size()}}};
    }

    if (kind == "nla_report") {
        nlohmann::json list = nlohmann::json::array();
        for (const NlaStrip& st : s.nla_strips) {
            nlohmann::json row = strip_json(s, st);
            if (op.contains("frame")) {
                const int f = int(require_f(op, "frame", float(s.frame)));
                int local = f;
                row["influence_at_frame"] = nla_strip_influence(s, st, f, &local);
                row["local_frame"] = local;
            }
            list.push_back(std::move(row));
        }
        return {true, std::to_string(s.nla_strips.size()) + " NLA strip(s)",
                {{"strips", list}, {"count", s.nla_strips.size()}}};
    }

    if (kind == "anim_bake") {
        const std::string name = require_str(op, "name", "");
        if (name.empty()) return fail("anim_bake needs 'name' for the baked clip");
        if (s.clip_named(name))
            return fail("anim_bake: a clip named '" + name + "' exists");
        const std::string source = lower_copy(require_str(op, "source", "stack"));
        const Clip* src_clip = nullptr;
        if (source == "clip") {
            const std::string cn = require_str(op, "clip", "");
            src_clip = cn.empty() ? s.active() : s.clip_named(cn);
            if (!src_clip) return fail("anim_bake: no source clip");
        } else if (source != "stack" && source != "nla") {
            return fail("anim_bake: source must be stack or clip, got '" +
                        source + "'");
        }
        int start = int(require_f(op, "start", 0.0f));
        int end = int(require_f(op, "end", 0.0f));
        if (!op.contains("start") || !op.contains("end")) {
            if (src_clip) {
                start = src_clip->start();
                end = src_clip->end();
            } else {
                start = s.active() ? s.active()->start() : 1;
                end = s.active() ? s.active()->end() : 1;
                for (const NlaStrip& st : s.nla_strips) {
                    start = std::min(start, st.start);
                    end = std::max(end, nla_strip_end(s, st));
                }
            }
        }
        const int step = int(require_f(op, "step", 1.0f));
        if (step < 1) return fail("anim_bake: step must be >= 1");
        if (end < start) return fail("anim_bake: end is before start");
        if ((end - start) / step > 10000)
            return fail("anim_bake: range too large to bake (over 10000 keys "
                        "per track)");
        const bool with_drivers =
            op.contains("drivers") && op["drivers"].is_boolean() &&
            op["drivers"].get<bool>();
        Clip baked;
        baked.name = name;
        baked.fps = src_clip ? src_clip->fps
                             : (s.active() ? s.active()->fps : 24.0f);
        int frames_baked = 0;
        int driver_applied = 0;
        for (int f = start; f <= end; f += step) {
            std::vector<std::pair<std::string, AnimSample>> samples;
            if (src_clip) sample_clip_full(*src_clip, f, samples);
            else sample_animation(s, f, samples);
            if (with_drivers) driver_applied += apply_drivers_to_samples(s, samples, nullptr);
            for (const auto& kv : samples) {
                auto put = [&](Channel ch, bool has, Vec3 v) {
                    if (!has) return;
                    Track* t = baked.track_for(kv.first, ch);
                    if (!t) {
                        Track fresh;
                        fresh.node = kv.first;
                        fresh.channel = ch;
                        baked.tracks.push_back(std::move(fresh));
                        t = &baked.tracks.back();
                    }
                    Keyframe k;
                    k.frame = f;
                    k.value = v;
                    k.interp = Interp::Linear;
                    t->keys.push_back(k);
                };
                put(Channel::Location, kv.second.has_location, kv.second.location);
                put(Channel::Rotation, kv.second.has_rotation, kv.second.rotation_deg);
                put(Channel::Scale, kv.second.has_scale, kv.second.scale);
            }
            ++frames_baked;
            if (f == end) break;
            if (f + step > end && op.contains("end")) {
                // Always land a key on the exact end frame.
                f = end - step;
            }
        }
        if (baked.tracks.empty())
            return fail("anim_bake: nothing sampled in frames " +
                        std::to_string(start) + ".." + std::to_string(end) +
                        "; no clip created");
        baked.sort_keys();
        const int tracks = baked.track_count();
        const int keys = baked.key_count();
        s.clips.push_back(std::move(baked));
        return {true,
                "baked " + source + " frames " + std::to_string(start) + ".." +
                    std::to_string(end) + " into clip '" + name + "' (" +
                    std::to_string(tracks) + " tracks, " + std::to_string(keys) +
                    " keys" +
                    (with_drivers ? ", drivers applied " +
                                        std::to_string(driver_applied) + " time(s)"
                                  : "") +
                    ")",
                {{"clip", name},
                 {"source", source},
                 {"start", start},
                 {"end", end},
                 {"step", step},
                 {"frames_baked", frames_baked},
                 {"tracks", tracks},
                 {"keys", keys},
                 {"drivers_applied", driver_applied}}};
    }

    if (kind == "motion_path") {
        const std::string target = require_str(op, "target", "");
        const Node* node = s.node_by_name(target);
        if (!node) return fail("motion_path: no node '" + target + "'");
        const std::string clip_name = require_str(op, "name", "path");
        if (s.clip_named(clip_name))
            return fail("motion_path: a clip named '" + clip_name + "' exists");
        if (!op.contains("waypoints") || !op["waypoints"].is_array() ||
            op["waypoints"].size() < 2)
            return fail("motion_path needs 'waypoints': at least two [x, y, z] "
                        "points");
        std::vector<Vec3> waypoints;
        for (const auto& w : op["waypoints"]) {
            if (!w.is_array() || w.size() < 3)
                return fail("motion_path: every waypoint must be [x, y, z]");
            waypoints.push_back({w[0].get<float>(), w[1].get<float>(),
                                 w[2].get<float>()});
        }
        const bool closed =
            op.contains("closed") && op["closed"].is_boolean() &&
            op["closed"].get<bool>();
        for (size_t i = 1; i < waypoints.size(); ++i)
            if (length(waypoints[i] - waypoints[i - 1]) < 1e-9f)
                return fail("motion_path: waypoint " + std::to_string(i) +
                            " duplicates the previous one");
        if (closed && length(waypoints.back() - waypoints.front()) < 1e-9f)
            return fail("motion_path: closed path must not repeat the first "
                        "waypoint at the end; the wrap closes it");
        const int frames = int(require_f(op, "frames", 48.0f));
        if (frames < 2 || frames > 960)
            return fail("motion_path: frames must be between 2 and 960, got " +
                        std::to_string(frames));
        const int start = int(require_f(op, "start", 1.0f));
        Ease ease = Ease::None;
        if (op.contains("ease") &&
            !parse_ease(require_str(op, "ease", "none"), ease))
            return fail("motion_path: unknown easing '" +
                        require_str(op, "ease", "") + "'");
        const bool face =
            !op.contains("face_direction") ||
            (op["face_direction"].is_boolean() &&
             op["face_direction"].get<bool>());
        const bool is_bone = node->type == NodeType::Bone;
        Vec3 rest_world{0, 0, 0};
        if (is_bone) {
            if (node->parent >= 0 &&
                s.nodes[static_cast<size_t>(node->parent)].type == NodeType::Bone)
                return fail("motion_path: bone '" + target +
                            "' is not a root bone; path the rig root so the "
                            "location keys are world offsets");
            const Mat4 rest = s.rest_matrix(s.find_node(target));
            rest_world = {rest.m[12], rest.m[13], rest.m[14]};
        }
        Vec3 probe_pos, probe_tan;
        double path_length = 0.0;
        if (!motion_path_sample(waypoints, closed, 0.0, probe_pos, probe_tan,
                                path_length))
            return fail("motion_path: waypoints form a zero-length path");
        Clip clip;
        clip.name = clip_name;
        clip.fps = require_f(op, "fps", 24.0f);
        if (!(clip.fps > 0.0f)) return fail("motion_path: fps must be > 0");
        Track loc;
        loc.node = target;
        loc.channel = Channel::Location;
        Track rot;
        rot.node = target;
        rot.channel = Channel::Rotation;
        double prev_yaw = 0.0;
        bool have_yaw = false;
        Vec3 prev_pos{0, 0, 0};
        double min_step = 1e30, max_step = 0.0;
        Vec3 first_pos{0, 0, 0}, last_pos{0, 0, 0};
        for (int i = 0; i < frames; ++i) {
            const double u_raw =
                frames == 1 ? 0.0 : static_cast<double>(i) / (frames - 1);
            const double u = ease_apply(ease, u_raw);
            Vec3 pos, tan;
            double len = 0.0;
            motion_path_sample(waypoints, closed, u, pos, tan, len);
            if (i == 0) first_pos = pos;
            last_pos = pos;
            if (i > 0) {
                const double d = length(pos - prev_pos);
                min_step = std::min(min_step, d);
                max_step = std::max(max_step, d);
            }
            prev_pos = pos;
            Keyframe k;
            k.frame = start + i;
            k.value = is_bone ? pos - rest_world : pos;
            k.interp = Interp::Linear;
            loc.keys.push_back(k);
            if (face) {
                double yaw = std::atan2(static_cast<double>(tan.x),
                                        static_cast<double>(tan.z)) *
                             180.0 / 3.14159265358979323846;
                if (have_yaw) {
                    while (yaw - prev_yaw > 180.0) yaw -= 360.0;
                    while (yaw - prev_yaw < -180.0) yaw += 360.0;
                }
                prev_yaw = yaw;
                have_yaw = true;
                Keyframe rk;
                rk.frame = start + i;
                rk.value = {0.0f, static_cast<float>(yaw), 0.0f};
                rk.interp = Interp::Linear;
                rot.keys.push_back(rk);
            }
        }
        clip.tracks.push_back(std::move(loc));
        if (face) clip.tracks.push_back(std::move(rot));
        const int keys = clip.key_count();
        s.clips.push_back(std::move(clip));
        s.active_clip = static_cast<int>(s.clips.size()) - 1;
        return {true,
                "motion_path: '" + target + "' follows " +
                    std::to_string(waypoints.size()) + " waypoints over " +
                    std::to_string(frames) + " frames in clip '" + clip_name +
                    "' (path length " + std::to_string(path_length) + ")",
                {{"clip", clip_name},
                 {"target", target},
                 {"frames", frames},
                 {"start", start},
                 {"end", start + frames - 1},
                 {"waypoints", waypoints.size()},
                 {"closed", closed},
                 {"ease", ease_name(ease)},
                 {"face_direction", face},
                 {"path_length", path_length},
                 {"first_position", vec3_arr(first_pos)},
                 {"last_position", vec3_arr(last_pos)},
                 {"min_step", frames > 1 ? min_step : 0.0},
                 {"max_step", max_step},
                 {"keys", keys}}};
    }

    // -- Curves, text, metaballs, volumes, clouds (v4.0 P8) --------
    if (kind == "text_create") {
        const std::string text = require_str(op, "text", "");
        if (text.empty())
            return fail("text_create needs 'text': the string to build");
        std::string font = require_str(op, "font", "");
        if (font.empty()) font = text_default_font();
        if (font.empty())
            return fail("text_create: no TrueType font found on this host "
                        "(looked for DejaVu/Liberation/Noto); pass 'font' "
                        "with a .ttf path");
        const std::string name = require_str(op, "name", "Text");
        if (s.find_node(name) >= 0)
            return fail("text_create: a node named '" + name + "' exists");
        const double size = require_f(op, "size", 1.0f);
        const double depth = require_f(op, "depth", 0.2f);
        Mesh mesh;
        TextStats stats;
        std::string err;
        if (!text_build_mesh(text, font, size, depth, mesh, stats, err))
            return fail("text_create: " + err);
        const int ni = add_mesh_node(s, std::move(mesh), name);
        return {true,
                "text_create: '" + s.nodes[size_t(ni)].name + "' from \"" +
                    text + "\" in " + font + " (" +
                    std::to_string(stats.triangles) + " triangles, advance " +
                    std::to_string(stats.advance) + ")",
                {{"node", s.nodes[size_t(ni)].name},
                 {"font", stats.font_path},
                 {"glyphs", stats.glyphs},
                 {"missing_glyphs", stats.missing},
                 {"advance", stats.advance},
                 {"cap_height", stats.cap_height},
                 {"triangles", stats.triangles},
                 {"volume", stats.volume},
                 {"watertight", stats.watertight},
                 {"local_min", vec3_arr(stats.lo)},
                 {"local_max", vec3_arr(stats.hi)}}};
    }

    if (kind == "metaball_create") {
        MetaballSet set;
        set.name = require_str(op, "name", "Metaballs");
        for (const auto& existing : s.metaballs)
            if (existing.name == set.name)
                return fail("metaball_create: a set named '" + set.name +
                            "' exists");
        set.threshold = require_f(op, "threshold", 0.5f);
        if (op.contains("balls")) {
            if (!op["balls"].is_array())
                return fail("metaball_create: 'balls' must be an array of "
                            "{center, radius, strength}");
            for (const auto& jb : op["balls"]) {
                if (!jb.is_object())
                    return fail("metaball_create: every ball must be an "
                                "object {center, radius, strength}");
                Metaball b;
                b.center = require_vec3(jb, "center", {0, 0, 0});
                b.radius = require_f(jb, "radius", 1.0f);
                b.strength = require_f(jb, "strength", 1.0f);
                set.balls.push_back(b);
            }
        }
        std::string err;
        if (!metaball_validate(set, err))
            return fail("metaball_create: " + err);
        const int count = int(set.balls.size());
        const float threshold = set.threshold;
        const std::string name = set.name;
        s.metaballs.push_back(std::move(set));
        return {true,
                "metaball_create: set '" + name + "' with " +
                    std::to_string(count) + " balls at threshold " +
                    std::to_string(threshold),
                {{"name", name}, {"balls", count}, {"threshold", threshold}}};
    }

    if (kind == "metaball_add") {
        const std::string name = require_str(op, "set", "");
        MetaballSet* set = nullptr;
        for (auto& existing : s.metaballs)
            if (existing.name == name) set = &existing;
        if (!set)
            return fail("metaball_add: no metaball set '" + name + "'");
        Metaball b;
        b.center = require_vec3(op, "center", {0, 0, 0});
        b.radius = require_f(op, "radius", 1.0f);
        b.strength = require_f(op, "strength", 1.0f);
        MetaballSet probe = *set;
        probe.balls.push_back(b);
        std::string err;
        if (!metaball_validate(probe, err))
            return fail("metaball_add: " + err);
        set->balls.push_back(b);
        return {true,
                "metaball_add: set '" + name + "' now has " +
                    std::to_string(set->balls.size()) + " balls",
                {{"name", name},
                 {"balls", static_cast<int>(set->balls.size())},
                 {"center", vec3_arr(b.center)},
                 {"radius", b.radius},
                 {"strength", b.strength}}};
    }

    if (kind == "metaball_field") {
        const std::string name = require_str(op, "set", "");
        const MetaballSet* set = nullptr;
        for (const auto& existing : s.metaballs)
            if (existing.name == name) set = &existing;
        if (!set)
            return fail("metaball_field: no metaball set '" + name + "'");
        if (!op.contains("point"))
            return fail("metaball_field needs 'point': [x, y, z]");
        const Vec3 p = require_vec3(op, "point", {0, 0, 0});
        const double f = metaball_field(*set, p);
        const Vec3 grad = metaball_gradient(*set, p);
        return {true,
                "metaball_field: '" + name + "' at " + fmt_vec3(p) + " = " +
                    std::to_string(f) + " (threshold " +
                    std::to_string(set->threshold) + ")",
                {{"name", name},
                 {"point", vec3_arr(p)},
                 {"field", f},
                 {"threshold", set->threshold},
                 {"inside", f >= set->threshold},
                 {"gradient", vec3_arr(grad)}}};
    }

    if (kind == "metaball_polygonize") {
        const std::string name = require_str(op, "set", "");
        const MetaballSet* set = nullptr;
        for (const auto& existing : s.metaballs)
            if (existing.name == name) set = &existing;
        if (!set)
            return fail("metaball_polygonize: no metaball set '" + name + "'");
        const std::string node_name = require_str(op, "name", name);
        if (s.find_node(node_name) >= 0)
            return fail("metaball_polygonize: a node named '" + node_name +
                        "' exists");
        const int resolution = int(require_f(op, "resolution", 64.0f));
        if (resolution < 8 || resolution > 192)
            return fail("metaball_polygonize: resolution must be 8..192, "
                        "got " +
                        std::to_string(resolution));
        Mesh mesh;
        bool clipped = false;
        std::string err;
        if (!metaball_polygonize(*set, resolution, mesh, clipped, err))
            return fail("metaball_polygonize: " + err);
        const MeshStats ms = mesh_stats(mesh);
        const int ni = add_mesh_node(s, std::move(mesh), node_name);
        return {true,
                "metaball_polygonize: '" + s.nodes[size_t(ni)].name +
                    "' from set '" + name + "' (" +
                    std::to_string(ms.faces) + " triangles, volume " +
                    std::to_string(std::fabs(ms.signed_volume)) + ")",
                {{"node", s.nodes[size_t(ni)].name},
                 {"set", name},
                 {"resolution", resolution},
                 {"triangles", ms.faces},
                 {"verts", ms.verts},
                 {"volume", std::fabs(ms.signed_volume)},
                 {"surface_area", ms.surface_area},
                 {"watertight", ms.watertight()},
                 {"boundary_edges", ms.boundary_edges},
                 {"clipped_by_bounds", clipped}}};
    }

    if (kind == "cloud_create") {
        CloudVolume c;
        c.name = require_str(op, "name", "Cloud");
        for (const auto& existing : s.clouds)
            if (existing.name == c.name)
                return fail("cloud_create: a cloud named '" + c.name +
                            "' exists");
        c.center = require_vec3(op, "center", {0, 0, 0});
        c.size = require_vec3(op, "size", {2, 2, 2});
        c.density = require_f(op, "density", 1.0f);
        c.albedo = require_vec3(op, "albedo", {1, 1, 1});
        c.g = require_f(op, "g", 0.0f);
        c.noise = require_f(op, "noise", 1.0f);
        c.coverage = require_f(op, "coverage", 0.0f);
        c.frequency = require_f(op, "frequency", 1.0f);
        c.octaves = int(require_f(op, "octaves", 4.0f));
        c.seed = int(require_f(op, "seed", 1.0f));
        c.falloff = require_f(op, "falloff", 0.25f);
        std::string err;
        if (!cloud_validate(c, err)) return fail("cloud_create: " + err);
        const double mean = cloud_mean_density(c);
        const std::string name = c.name;
        const float density = c.density;
        s.clouds.push_back(std::move(c));
        return {true,
                "cloud_create: '" + name + "' density " +
                    std::to_string(density) + ", measured mean density " +
                    std::to_string(mean),
                {{"name", name},
                 {"density", density},
                 {"mean_density", mean}}};
    }

    if (kind == "cloud_density") {
        const std::string name = require_str(op, "cloud", "");
        const CloudVolume* cloud = nullptr;
        for (const auto& existing : s.clouds)
            if (existing.name == name) cloud = &existing;
        if (!cloud)
            return fail("cloud_density: no cloud '" + name + "'");
        if (!op.contains("point"))
            return fail("cloud_density needs 'point': [x, y, z]");
        const Vec3 p = require_vec3(op, "point", {0, 0, 0});
        const float sigma = cloud_density(*cloud, p);
        return {true,
                "cloud_density: '" + name + "' at " + fmt_vec3(p) +
                    " sigma_t = " + std::to_string(sigma),
                {{"name", name},
                 {"point", vec3_arr(p)},
                 {"density", sigma}}};
    }

    if (kind == "cloud_report") {
        const std::string name = require_str(op, "cloud", "");
        const CloudVolume* cloud = nullptr;
        for (const auto& existing : s.clouds)
            if (existing.name == name) cloud = &existing;
        if (!cloud) return fail("cloud_report: no cloud '" + name + "'");
        const CloudVolume& c = *cloud;
        const double mean = cloud_mean_density(c);
        // Optical depth through the centre along each axis, and the
        // transmittance it implies: the numbers a render will show.
        nlohmann::json axes = nlohmann::json::object();
        const char* axis_names[3] = {"x", "y", "z"};
        for (int a = 0; a < 3; ++a) {
            Vec3 dir{0, 0, 0};
            if (a == 0) dir.x = 1.0f;
            else if (a == 1) dir.y = 1.0f;
            else dir.z = 1.0f;
            const Vec3 origin = c.center - dir * 100.0f;
            const float tau = cloud_optical_depth(c, origin, dir, 200.0f, 256);
            axes[axis_names[a]] = {{"optical_depth", tau},
                                   {"transmittance", std::exp(-double(tau))}};
        }
        return {true,
                "cloud_report: '" + name + "' mean density " +
                    std::to_string(mean) + ", centre optical depth x/y/z " +
                    std::to_string(axes["x"]["optical_depth"].get<float>()) +
                    "/" +
                    std::to_string(axes["y"]["optical_depth"].get<float>()) +
                    "/" +
                    std::to_string(axes["z"]["optical_depth"].get<float>()),
                {{"name", name},
                 {"center", vec3_arr(c.center)},
                 {"size", vec3_arr(c.size)},
                 {"density", c.density},
                 {"mean_density", mean},
                 {"noise", c.noise},
                 {"coverage", c.coverage},
                 {"axes", axes}}};
    }

    if (kind == "curve_measure") {
        const std::string name = require_str(op, "curve", "");
        const int ci = find_curve(s, name);
        if (ci < 0) return fail("curve_measure: no curve '" + name + "'");
        const NurbsCurve& c = s.curves[size_t(ci)];
        const double length = curve_arc_length(c);
        Vec3 lo, hi;
        curve_bounds(c, lo, hi);
        return {true,
                "curve_measure: '" + name + "' length " +
                    std::to_string(length) + (c.closed ? " (closed)" : ""),
                {{"curve", name},
                 {"length", length},
                 {"closed", c.closed},
                 {"degree", c.degree},
                 {"points", static_cast<int>(c.points.size())},
                 {"bounds_min", vec3_arr(lo)},
                 {"bounds_max", vec3_arr(hi)}}};
    }

    if (kind == "curve_mesh") {
        const std::string name = require_str(op, "curve", "");
        const int ci = find_curve(s, name);
        if (ci < 0) return fail("curve_mesh: no curve '" + name + "'");
        const std::string node_name = require_str(op, "name", name);
        if (s.find_node(node_name) >= 0)
            return fail("curve_mesh: a node named '" + node_name + "' exists");
        const double radius = require_f(op, "radius", 0.1f);
        const int sides = int(require_f(op, "sides", 16.0f));
        const int stations = int(require_f(op, "stations", 64.0f));
        Mesh mesh;
        double length = 0.0;
        std::string err;
        if (!curve_tube_mesh(s.curves[size_t(ci)], radius, sides, stations,
                             mesh, length, err))
            return fail("curve_mesh: " + err);
        const MeshStats ms = mesh_stats(mesh);
        const bool closed = s.curves[size_t(ci)].closed;
        const int ni = add_mesh_node(s, std::move(mesh), node_name);
        return {true,
                "curve_mesh: '" + s.nodes[size_t(ni)].name + "' tube along '" +
                    name + "' (length " + std::to_string(length) + ", " +
                    std::to_string(ms.faces) + " triangles)",
                {{"node", s.nodes[size_t(ni)].name},
                 {"curve", name},
                 {"radius", radius},
                 {"sides", sides},
                 {"stations", stations},
                 {"closed", closed},
                 {"length", length},
                 {"triangles", ms.faces},
                 {"volume", std::fabs(ms.signed_volume)},
                 {"watertight", ms.watertight()}}};
    }


    // -- Physics (v4.0 P12) ------------------------------------------
    if (kind == "physics_field") {
        ForceField f;
        f.kind = lower_copy(require_str(op, "kind", "gravity"));
        std::string err;
        DVec3 point{0, 0, 0}, velocity{0, 0, 0};
        if (!phys_vec3(op, "vector", f.vector, f.vector, err) ||
            !phys_vec3(op, "center", f.center, f.center, err) ||
            !phys_vec3(op, "axis", f.axis, f.axis, err) ||
            !phys_num(op, "strength", f.strength, f.strength, err) ||
            !phys_num(op, "radius", f.radius, f.radius, err) ||
            !phys_vec3(op, "point", point, point, err) ||
            !phys_vec3(op, "velocity", velocity, velocity, err))
            return fail("physics_field: " + err);
        if (!force_field_validate(f, err))
            return fail("physics_field: " + err);
        const DVec3 a = force_field_accel(f, point, velocity);
        return {true,
                "physics_field: " + f.kind + " acceleration at " +
                    fmt_vec3(point.to_vec3()) + " = " +
                    fmt_vec3(a.to_vec3()),
                {{"kind", f.kind},
                 {"point", dvec3_arr(point)},
                 {"velocity", dvec3_arr(velocity)},
                 {"acceleration", dvec3_arr(a)},
                 {"magnitude", dlen(a)}}};
    }

    if (kind == "physics_rigid") {
        std::string err;
        RigidSpec spec;
        double num = 0;
        if (!phys_vec3(op, "gravity", spec.gravity, spec.gravity, err) ||
            !phys_num(op, "dt", spec.dt, spec.dt, err) ||
            !phys_num(op, "steps", spec.steps, num, err))
            return fail("physics_rigid: " + err);
        spec.steps = static_cast<int>(num);
        if (!phys_num(op, "sample_every", 0, num, err))
            return fail("physics_rigid: " + err);
        spec.sample_every = static_cast<int>(num);
        if (!phys_num(op, "solver_iterations", spec.solver_iterations, num,
                      err))
            return fail("physics_rigid: " + err);
        spec.solver_iterations = static_cast<int>(num);
        if (!parse_force_fields(op, spec.fields, err) ||
            !parse_phys_planes(op, spec.planes, err))
            return fail("physics_rigid: " + err);
        bool ground = true;
        if (!phys_bool(op, "ground", true, ground, err))
            return fail("physics_rigid: " + err);
        if (ground && spec.planes.empty()) {
            PhysPlane p;
            double rest = 0.5, fric = 0.5;
            if (!phys_num(op, "ground_restitution", rest, rest, err) ||
                !phys_num(op, "ground_friction", fric, fric, err))
                return fail("physics_rigid: " + err);
            p.restitution = rest;
            p.friction = fric;
            spec.planes.push_back(p);
        }
        if (op.contains("bodies")) {
            if (!op["bodies"].is_array())
                return fail("physics_rigid: 'bodies' must be an array");
            for (const auto& jb : op["bodies"]) {
                if (!jb.is_object())
                    return fail("physics_rigid: every body must be an object");
                RigidBody b;
                b.name = require_str(jb, "name", "");
                b.shape = lower_copy(require_str(jb, "shape", "sphere"));
                DVec3 euler{0, 0, 0};
                if (!phys_vec3(jb, "position", b.position, b.position, err) ||
                    !phys_vec3(jb, "velocity", b.velocity, b.velocity, err) ||
                    !phys_vec3(jb, "angular_velocity", b.angular_velocity,
                               b.angular_velocity, err) ||
                    !phys_vec3(jb, "rotation", euler, euler, err) ||
                    !phys_vec3(jb, "half_extents", b.half_extents,
                               b.half_extents, err) ||
                    !phys_num(jb, "mass", b.mass, b.mass, err) ||
                    !phys_num(jb, "radius", b.radius, b.radius, err) ||
                    !phys_num(jb, "restitution", b.restitution,
                              b.restitution, err) ||
                    !phys_num(jb, "friction", b.friction, b.friction, err) ||
                    !phys_num(jb, "linear_damping", b.linear_damping,
                              b.linear_damping, err) ||
                    !phys_num(jb, "angular_damping", b.angular_damping,
                              b.angular_damping, err) ||
                    !phys_bool(jb, "static", false, b.is_static, err))
                    return fail("physics_rigid: " + err);
                b.orientation = dquat_from_euler_deg(euler);
                spec.bodies.push_back(b);
            }
        } else {
            RigidBody b;
            b.name = "Ball";
            b.position = {0, 2, 0};
            spec.bodies.push_back(b);
        }
        if (op.contains("constraints")) {
            if (!op["constraints"].is_array())
                return fail("physics_rigid: 'constraints' must be an array");
            auto body_index = [&](const nlohmann::json& jc, const char* k,
                                  int dflt) {
                if (!jc.contains(k)) return dflt;
                if (jc[k].is_number_integer()) return jc[k].get<int>();
                if (jc[k].is_string()) {
                    for (size_t i = 0; i < spec.bodies.size(); ++i)
                        if (spec.bodies[i].name == jc[k].get<std::string>())
                            return static_cast<int>(i);
                }
                return -2;
            };
            for (const auto& jc : op["constraints"]) {
                if (!jc.is_object())
                    return fail(
                        "physics_rigid: every constraint must be an object");
                RigidConstraint c;
                c.kind = lower_copy(require_str(jc, "kind", "distance"));
                c.a = body_index(jc, "a", -1);
                c.b = body_index(jc, "b", -1);
                if (c.a == -2 || c.b == -2)
                    return fail("physics_rigid: constraint names an "
                                "unknown body");
                if (!phys_vec3(jc, "anchor", c.anchor, c.anchor, err) ||
                    !phys_num(jc, "rest_length", c.rest_length,
                              c.rest_length, err) ||
                    !phys_num(jc, "stiffness", c.stiffness, c.stiffness,
                              err) ||
                    !phys_num(jc, "damping", c.damping, c.damping, err))
                    return fail("physics_rigid: " + err);
                spec.constraints.push_back(c);
            }
        }
        const std::string bake_clip = require_str(op, "bake_clip", "");
        double fps = 24.0;
        if (!phys_num(op, "fps", fps, fps, err) || !(fps > 0.0))
            return fail("physics_rigid: fps must be positive");
        bool apply_final = false;
        if (!phys_bool(op, "apply", false, apply_final, err))
            return fail("physics_rigid: " + err);
        if (!bake_clip.empty()) {
            if (s.clip_named(bake_clip))
                return fail("physics_rigid: a clip named '" + bake_clip +
                            "' exists");
            if (spec.sample_every <= 0)
                spec.sample_every =
                    std::max(1, static_cast<int>(std::llround(
                                    1.0 / (fps * spec.dt))));
        }
        RigidResult result;
        if (!rigid_simulate(spec, result, err))
            return fail("physics_rigid: " + err);
        nlohmann::json bodies = nlohmann::json::array();
        for (const RigidBody& b : result.bodies) {
            bodies.push_back(
                {{"name", b.name},
                 {"shape", b.shape},
                 {"position", dvec3_arr(b.position)},
                 {"velocity", dvec3_arr(b.velocity)},
                 {"rotation", dvec3_arr(dquat_to_euler_deg(b.orientation))},
                 {"angular_velocity", dvec3_arr(b.angular_velocity)},
                 {"speed", dlen(b.velocity)}});
        }
        nlohmann::json data = {{"bodies", bodies},
                               {"steps", spec.steps},
                               {"dt", spec.dt},
                               {"time", spec.steps * spec.dt},
                               {"contacts", result.contacts},
                               {"max_penetration", result.max_penetration},
                               {"energy_initial", result.energy_initial},
                               {"energy_final", result.energy_final},
                               {"momentum_initial", result.momentum_initial},
                               {"momentum_final", result.momentum_final}};
        if (spec.sample_every > 0 && bake_clip.empty()) {
            nlohmann::json samples = nlohmann::json::array();
            for (const RigidSample& sample : result.samples) {
                nlohmann::json positions = nlohmann::json::array();
                for (const DVec3& p : sample.positions)
                    positions.push_back(dvec3_arr(p));
                samples.push_back({{"step", sample.step},
                                   {"time", sample.time},
                                   {"positions", positions}});
            }
            data["samples"] = samples;
        }
        if (!bake_clip.empty() || apply_final) {
            // Create mesh nodes for bodies that have none, so the
            // baked clip drives real geometry in an export.
            for (size_t i = 0; i < spec.bodies.size(); ++i) {
                const RigidBody& b = spec.bodies[i];
                if (s.find_node(b.name) >= 0) continue;
                Mesh mesh = b.shape == "box"
                                ? make_primitive(
                                      PrimType::Cube,
                                      (b.half_extents * 2.0).to_vec3(), 1)
                                : make_primitive(
                                      PrimType::Sphere,
                                      Vec3{static_cast<float>(b.radius * 2),
                                           static_cast<float>(b.radius * 2),
                                           static_cast<float>(b.radius * 2)},
                                      24);
                mesh.smooth = b.shape != "box";
                const int ni = add_mesh_node(s, std::move(mesh), b.name);
                s.nodes[static_cast<size_t>(ni)].translation =
                    b.position.to_vec3();
            }
            if (apply_final) {
                for (const RigidBody& b : result.bodies) {
                    const int ni = s.find_node(b.name);
                    if (ni < 0) continue;
                    s.nodes[static_cast<size_t>(ni)].translation =
                        b.position.to_vec3();
                    s.nodes[static_cast<size_t>(ni)].rotation_deg =
                        dquat_to_euler_deg(b.orientation).to_vec3();
                }
            }
            if (!bake_clip.empty()) {
                Clip clip;
                clip.name = bake_clip;
                clip.fps = static_cast<float>(fps);
                for (size_t i = 0; i < spec.bodies.size(); ++i) {
                    Track loc, rot;
                    loc.node = spec.bodies[i].name;
                    loc.channel = Channel::Location;
                    rot.node = spec.bodies[i].name;
                    rot.channel = Channel::Rotation;
                    for (const RigidSample& sample : result.samples) {
                        const int frame = 1 + static_cast<int>(std::llround(
                                                  sample.time * fps));
                        Keyframe lk, rk;
                        lk.frame = frame;
                        lk.value = sample.positions[i].to_vec3();
                        rk.frame = frame;
                        rk.value = sample.euler_deg[i].to_vec3();
                        loc.keys.push_back(lk);
                        rot.keys.push_back(rk);
                    }
                    clip.tracks.push_back(std::move(loc));
                    clip.tracks.push_back(std::move(rot));
                }
                clip.sort_keys();
                data["bake_clip"] = bake_clip;
                data["bake_tracks"] = clip.track_count();
                data["bake_keys"] = clip.key_count();
                s.clips.push_back(std::move(clip));
            }
        }
        return {true,
                "physics_rigid: " + std::to_string(spec.bodies.size()) +
                    " bodies, " + std::to_string(spec.steps) + " steps, " +
                    std::to_string(result.contacts) + " contact impulses",
                data};
    }

    if (kind == "physics_cloth") {
        std::string err;
        ClothSpec spec;
        double num = 0;
        if (!phys_num(op, "nx", spec.nx, num, err))
            return fail("physics_cloth: " + err);
        spec.nx = static_cast<int>(num);
        if (!phys_num(op, "ny", spec.ny, num, err))
            return fail("physics_cloth: " + err);
        spec.ny = static_cast<int>(num);
        if (!phys_num(op, "spacing", spec.spacing, spec.spacing, err) ||
            !phys_vec3(op, "origin", spec.origin, spec.origin, err) ||
            !phys_vec3(op, "axis_u", spec.axis_u, spec.axis_u, err) ||
            !phys_vec3(op, "axis_v", spec.axis_v, spec.axis_v, err) ||
            !phys_vec3(op, "gravity", spec.gravity, spec.gravity, err) ||
            !phys_num(op, "dt", spec.dt, spec.dt, err) ||
            !phys_num(op, "damping", spec.damping, spec.damping, err) ||
            !phys_num(op, "thickness", spec.thickness, spec.thickness,
                      err) ||
            !parse_force_fields(op, spec.fields, err) ||
            !parse_colliders(op, spec.colliders, err) ||
            !parse_pins(op, spec.pins, err))
            return fail("physics_cloth: " + err);
        if (!phys_num(op, "steps", spec.steps, num, err))
            return fail("physics_cloth: " + err);
        spec.steps = static_cast<int>(num);
        if (!phys_num(op, "iterations", spec.iterations, num, err))
            return fail("physics_cloth: " + err);
        spec.iterations = static_cast<int>(num);
        if (!phys_num(op, "sample_every", 0, num, err))
            return fail("physics_cloth: " + err);
        spec.sample_every = static_cast<int>(num);
        const std::string pin_edge =
            lower_copy(require_str(op, "pin_edge", ""));
        if (!pin_edge.empty()) {
            if (pin_edge == "top") {
                for (int i = 0; i < spec.nx; ++i) spec.pins.push_back(i);
            } else if (pin_edge == "corners") {
                spec.pins.push_back(0);
                spec.pins.push_back(spec.nx - 1);
            } else if (pin_edge != "none") {
                return fail("physics_cloth: pin_edge must be top, corners "
                            "or none");
            }
        }
        bool ground = false;
        if (!phys_bool(op, "ground", false, ground, err))
            return fail("physics_cloth: " + err);
        if (ground) {
            PhysCollider c;
            c.kind = "plane";
            spec.colliders.push_back(c);
        }
        const std::string node_name = require_str(op, "node", "");
        const std::string bake_clip = require_str(op, "bake_clip", "");
        double fps = 24.0;
        if (!phys_num(op, "fps", fps, fps, err) || !(fps > 0.0))
            return fail("physics_cloth: fps must be positive");
        if (!bake_clip.empty() && node_name.empty())
            return fail("physics_cloth: bake_clip needs 'node' for the "
                        "cloth mesh");
        if (!node_name.empty() && s.find_node(node_name) >= 0)
            return fail("physics_cloth: a node named '" + node_name +
                        "' exists");
        if (!bake_clip.empty() && s.clip_named(bake_clip))
            return fail("physics_cloth: a clip named '" + bake_clip +
                        "' exists");
        if (!bake_clip.empty() && spec.sample_every <= 0)
            spec.sample_every =
                std::max(1, static_cast<int>(std::llround(1.0 / (fps * spec.dt))));
        PbdResult result;
        if (!cloth_simulate(spec, result, err))
            return fail("physics_cloth: " + err);
        nlohmann::json data = {
            {"particles", spec.nx * spec.ny},
            {"constraints", result.constraints},
            {"steps", spec.steps},
            {"dt", spec.dt},
            {"max_constraint_error", result.max_constraint_error},
            {"mean_speed", result.mean_speed},
            {"max_speed", result.max_speed},
            {"centroid", dvec3_arr(result.centroid)},
            {"bounds_min", dvec3_arr(result.bounds_min)},
            {"bounds_max", dvec3_arr(result.bounds_max)},
            {"min_collider_clearance", result.min_collider_clearance}};
        nlohmann::json positions = nlohmann::json::array();
        for (const DVec3& p : result.positions)
            positions.push_back(dvec3_arr(p));
        data["positions"] = positions;
        if (!node_name.empty()) {
            std::vector<std::vector<uint32_t>> faces;
            for (int j = 0; j + 1 < spec.ny; ++j)
                for (int i = 0; i + 1 < spec.nx; ++i) {
                    const uint32_t a = static_cast<uint32_t>(j * spec.nx + i);
                    const uint32_t b = a + 1;
                    const uint32_t c = a + static_cast<uint32_t>(spec.nx);
                    const uint32_t d = c + 1;
                    faces.push_back({a, c, b});
                    faces.push_back({b, c, d});
                }
            if (!bake_clip.empty()) {
                if (!bake_vertex_samples(s, node_name, bake_clip, fps,
                                         spec.sample_every, spec.dt,
                                         result.samples, result.sample_steps,
                                         faces, true, err))
                    return fail("physics_cloth: " + err);
                data["bake_clip"] = bake_clip;
                data["bake_samples"] =
                    static_cast<int>(result.samples.size());
            } else {
                Mesh mesh;
                for (const DVec3& p : result.positions)
                    mesh.positions.push_back(p.to_vec3());
                for (const auto& f : faces) {
                    Face face;
                    face.v = f;
                    mesh.faces.push_back(std::move(face));
                }
                mesh.smooth = true;
                mesh_sync_render(mesh);
                add_mesh_node(s, std::move(mesh), node_name);
            }
            data["node"] = node_name;
        }
        return {true,
                "physics_cloth: " + std::to_string(spec.nx * spec.ny) +
                    " particles, max constraint error " +
                    std::to_string(result.max_constraint_error) +
                    ", mean speed " + std::to_string(result.mean_speed),
                data};
    }

    if (kind == "physics_soft") {
        std::string err;
        SoftSpec spec;
        double num = 0;
        const std::string target = require_str(op, "target", "");
        std::vector<std::vector<uint32_t>> faces;
        if (!target.empty()) {
            const int ni = s.find_node(target);
            if (ni < 0)
                return fail("physics_soft: no node '" + target + "'");
            const Node& node = s.nodes[static_cast<size_t>(ni)];
            if (node.mesh < 0 ||
                node.mesh >= static_cast<int>(s.meshes.size()))
                return fail("physics_soft: '" + target + "' has no mesh");
            const Mesh& mesh = s.meshes[static_cast<size_t>(node.mesh)];
            // World-space vertices: node translation/rotation/scale
            // applied, so the simulation runs where the mesh sits.
            const Mat4 world = s.world_matrix(ni);
            for (const Vec3& p : mesh.positions)
                spec.positions.push_back(DVec3(transform_point(world, p)));
            for (const Face& f : mesh.faces) faces.push_back(f.v);
        } else {
            double radius = 0.5;
            DVec3 center{0, 1, 0};
            if (!phys_num(op, "radius", radius, radius, err) ||
                !phys_vec3(op, "center", center, center, err))
                return fail("physics_soft: " + err);
            if (!(radius > 0.0))
                return fail("physics_soft: radius must be positive");
            Mesh sphere = make_primitive(
                PrimType::Sphere,
                Vec3{static_cast<float>(radius * 2),
                     static_cast<float>(radius * 2),
                     static_cast<float>(radius * 2)},
                16);
            for (const Vec3& p : sphere.positions)
                spec.positions.push_back(DVec3(p) + center);
            for (const Face& f : sphere.faces) faces.push_back(f.v);
        }
        spec.faces = faces;
        if (!phys_num(op, "pressure", spec.pressure, spec.pressure, err) ||
            !phys_num(op, "volume_stiffness", spec.volume_stiffness,
                      spec.volume_stiffness, err) ||
            !phys_num(op, "edge_stiffness", spec.edge_stiffness,
                      spec.edge_stiffness, err) ||
            !phys_vec3(op, "gravity", spec.gravity, spec.gravity, err) ||
            !phys_num(op, "dt", spec.dt, spec.dt, err) ||
            !phys_num(op, "damping", spec.damping, spec.damping, err) ||
            !phys_num(op, "thickness", spec.thickness, spec.thickness,
                      err) ||
            !parse_force_fields(op, spec.fields, err) ||
            !parse_colliders(op, spec.colliders, err) ||
            !parse_pins(op, spec.pins, err))
            return fail("physics_soft: " + err);
        if (!phys_num(op, "steps", spec.steps, num, err))
            return fail("physics_soft: " + err);
        spec.steps = static_cast<int>(num);
        if (!phys_num(op, "iterations", spec.iterations, num, err))
            return fail("physics_soft: " + err);
        spec.iterations = static_cast<int>(num);
        if (!phys_num(op, "sample_every", 0, num, err))
            return fail("physics_soft: " + err);
        spec.sample_every = static_cast<int>(num);
        bool ground = true;
        if (!phys_bool(op, "ground", true, ground, err))
            return fail("physics_soft: " + err);
        if (ground) {
            bool has_plane = false;
            for (const PhysCollider& c : spec.colliders)
                has_plane = has_plane || "plane" == c.kind;
            if (!has_plane) {
                PhysCollider c;
                c.kind = "plane";
                spec.colliders.push_back(c);
            }
        }
        const std::string node_name = require_str(op, "node", "");
        const std::string bake_clip = require_str(op, "bake_clip", "");
        double fps = 24.0;
        if (!phys_num(op, "fps", fps, fps, err) || !(fps > 0.0))
            return fail("physics_soft: fps must be positive");
        if (!bake_clip.empty() && node_name.empty())
            return fail("physics_soft: bake_clip needs 'node' for the "
                        "soft mesh");
        if (!node_name.empty() && s.find_node(node_name) >= 0)
            return fail("physics_soft: a node named '" + node_name +
                        "' exists");
        if (!bake_clip.empty() && s.clip_named(bake_clip))
            return fail("physics_soft: a clip named '" + bake_clip +
                        "' exists");
        if (!bake_clip.empty() && spec.sample_every <= 0)
            spec.sample_every =
                std::max(1, static_cast<int>(std::llround(1.0 / (fps * spec.dt))));
        PbdResult result;
        if (!soft_simulate(spec, result, err))
            return fail("physics_soft: " + err);
        const double volume_ratio =
            result.volume_initial != 0.0
                ? result.volume_final / result.volume_initial
                : 0.0;
        nlohmann::json data = {
            {"vertices", static_cast<int>(spec.positions.size())},
            {"constraints", result.constraints},
            {"steps", spec.steps},
            {"dt", spec.dt},
            {"volume_initial", result.volume_initial},
            {"volume_final", result.volume_final},
            {"volume_ratio", volume_ratio},
            {"max_constraint_error", result.max_constraint_error},
            {"mean_speed", result.mean_speed},
            {"max_speed", result.max_speed},
            {"centroid", dvec3_arr(result.centroid)},
            {"bounds_min", dvec3_arr(result.bounds_min)},
            {"bounds_max", dvec3_arr(result.bounds_max)},
            {"min_collider_clearance", result.min_collider_clearance}};
        if (!node_name.empty()) {
            if (!bake_clip.empty()) {
                if (!bake_vertex_samples(s, node_name, bake_clip, fps,
                                         spec.sample_every, spec.dt,
                                         result.samples, result.sample_steps,
                                         faces, true, err))
                    return fail("physics_soft: " + err);
                data["bake_clip"] = bake_clip;
                data["bake_samples"] =
                    static_cast<int>(result.samples.size());
            } else {
                Mesh mesh;
                for (const DVec3& p : result.positions)
                    mesh.positions.push_back(p.to_vec3());
                for (const auto& f : faces) {
                    Face face;
                    face.v = f;
                    mesh.faces.push_back(std::move(face));
                }
                mesh.smooth = true;
                mesh_sync_render(mesh);
                add_mesh_node(s, std::move(mesh), node_name);
            }
            data["node"] = node_name;
        }
        return {true,
                "physics_soft: volume ratio " + std::to_string(volume_ratio) +
                    ", max edge strain " +
                    std::to_string(result.max_constraint_error),
                data};
    }

    if (kind == "physics_particles") {
        std::string err;
        ParticleSpec spec;
        double num = 0;
        if (!phys_vec3(op, "origin", spec.origin, spec.origin, err) ||
            !phys_vec3(op, "direction", spec.direction, spec.direction,
                       err) ||
            !phys_num(op, "speed", spec.speed, spec.speed, err) ||
            !phys_num(op, "speed_spread", spec.speed_spread,
                      spec.speed_spread, err) ||
            !phys_num(op, "spread_deg", spec.spread_deg, spec.spread_deg,
                      err) ||
            !phys_num(op, "rate", spec.rate, spec.rate, err) ||
            !phys_num(op, "lifetime", spec.lifetime, spec.lifetime, err) ||
            !phys_num(op, "lifetime_spread", spec.lifetime_spread,
                      spec.lifetime_spread, err) ||
            !phys_vec3(op, "gravity", spec.gravity, spec.gravity, err) ||
            !phys_num(op, "drag", spec.drag, spec.drag, err) ||
            !phys_num(op, "restitution", spec.restitution,
                      spec.restitution, err) ||
            !phys_num(op, "friction", spec.friction, spec.friction, err) ||
            !phys_num(op, "dt", spec.dt, spec.dt, err) ||
            !parse_force_fields(op, spec.fields, err) ||
            !parse_phys_planes(op, spec.planes, err))
            return fail("physics_particles: " + err);
        if (!phys_num(op, "burst", spec.burst, num, err))
            return fail("physics_particles: " + err);
        spec.burst = static_cast<int>(num);
        if (!phys_num(op, "steps", spec.steps, num, err))
            return fail("physics_particles: " + err);
        spec.steps = static_cast<int>(num);
        if (!phys_num(op, "max_particles", spec.max_particles, num, err))
            return fail("physics_particles: " + err);
        spec.max_particles = static_cast<int>(num);
        if (!phys_num(op, "sample_every", 0, num, err))
            return fail("physics_particles: " + err);
        spec.sample_every = static_cast<int>(num);
        if (!phys_num(op, "seed", 1, num, err))
            return fail("physics_particles: " + err);
        spec.seed = static_cast<uint64_t>(static_cast<int64_t>(num));
        bool ground = false;
        if (!phys_bool(op, "ground", false, ground, err))
            return fail("physics_particles: " + err);
        if (ground && spec.planes.empty()) {
            PhysPlane p;
            p.restitution = spec.restitution;
            p.friction = spec.friction;
            spec.planes.push_back(p);
        }
        const std::string bake_clip = require_str(op, "bake_clip", "");
        const std::string node_prefix =
            require_str(op, "node_prefix", "Particle");
        double fps = 24.0;
        double particle_size = 0.03;
        if (!phys_num(op, "fps", fps, fps, err) || !(fps > 0.0) ||
            !phys_num(op, "particle_size", particle_size, particle_size,
                      err) ||
            !(particle_size > 0.0))
            return fail("physics_particles: fps and particle_size must "
                        "be positive");
        if (!bake_clip.empty()) {
            if (s.clip_named(bake_clip))
                return fail("physics_particles: a clip named '" + bake_clip +
                            "' exists");
            spec.record_history = true;
            if (spec.sample_every <= 0)
                spec.sample_every = std::max(
                    1, static_cast<int>(std::llround(1.0 / (fps * spec.dt))));
            const double expected =
                spec.burst + spec.rate * spec.dt * spec.steps;
            if (expected > 256)
                return fail("physics_particles: bake_clip is capped at "
                            "256 particle nodes; lower rate/burst/steps");
        }
        ParticleResult result;
        if (!particles_simulate(spec, result, err))
            return fail("physics_particles: " + err);
        nlohmann::json data = {{"emitted", result.emitted},
                               {"alive", result.alive},
                               {"dead", result.dead},
                               {"steps", spec.steps},
                               {"dt", spec.dt},
                               {"seed", static_cast<int64_t>(spec.seed)},
                               {"hash", result.hash},
                               {"mean_position",
                                dvec3_arr(result.mean_position)},
                               {"bounds_min", dvec3_arr(result.bounds_min)},
                               {"bounds_max", dvec3_arr(result.bounds_max)}};
        if (!result.alive_samples.empty()) {
            nlohmann::json alive = nlohmann::json::array();
            for (const auto& kv : result.alive_samples)
                alive.push_back({{"step", kv.first}, {"alive", kv.second}});
            data["alive_samples"] = alive;
        }
        nlohmann::json positions = nlohmann::json::array();
        const size_t cap = std::min<size_t>(result.positions.size(), 4096);
        for (size_t i = 0; i < cap; ++i)
            positions.push_back(dvec3_arr(result.positions[i]));
        data["positions"] = positions;
        data["positions_returned"] = static_cast<int>(cap);
        if (!bake_clip.empty()) {
            Clip clip;
            clip.name = bake_clip;
            clip.fps = static_cast<float>(fps);
            for (size_t i = 0; i < result.history.size(); ++i) {
                const std::string name =
                    node_prefix + "_" + std::to_string(i);
                if (s.find_node(name) >= 0)
                    return fail("physics_particles: a node named '" + name +
                                "' exists");
                Mesh mesh = make_primitive(
                    PrimType::Sphere,
                    Vec3{static_cast<float>(particle_size * 2),
                         static_cast<float>(particle_size * 2),
                         static_cast<float>(particle_size * 2)},
                    8);
                mesh.smooth = true;
                const int ni = add_mesh_node(s, std::move(mesh), name);
                s.nodes[static_cast<size_t>(ni)].translation =
                    spec.origin.to_vec3();
                Track loc, scale;
                loc.node = name;
                loc.channel = Channel::Location;
                scale.node = name;
                scale.channel = Channel::Scale;
                for (size_t k = 0; k < result.history_steps.size(); ++k) {
                    const int frame =
                        1 + static_cast<int>(std::llround(
                                result.history_steps[k] * spec.dt * fps));
                    Keyframe lk, sk;
                    lk.frame = frame;
                    lk.value = result.history[i][k].to_vec3();
                    sk.frame = frame;
                    const float alive_scale =
                        result.history_alive[i][k] ? 1.0f : 0.0f;
                    sk.value = {alive_scale, alive_scale, alive_scale};
                    loc.keys.push_back(lk);
                    scale.keys.push_back(sk);
                }
                clip.tracks.push_back(std::move(loc));
                clip.tracks.push_back(std::move(scale));
            }
            clip.sort_keys();
            data["bake_clip"] = bake_clip;
            data["bake_tracks"] = clip.track_count();
            data["bake_keys"] = clip.key_count();
            s.clips.push_back(std::move(clip));
        }
        return {true,
                "physics_particles: emitted " +
                    std::to_string(result.emitted) + ", alive " +
                    std::to_string(result.alive) + ", hash " + result.hash,
                data};
    }


    if (kind == "ik" || kind == "ik_two_bone") {
        int i = resolve_node(s, op);
        if (i < 0 || i >= static_cast<int>(s.nodes.size()) ||
            s.nodes[static_cast<size_t>(i)].type != NodeType::Bone)
            return fail("ik: target must be a bone");
        Vec3 target = require_vec3(op, "target", {0, 0, 0});
        if (op.contains("at")) target = require_vec3(op, "at", target);
        if (length(target) < 1e-9f) return fail("ik: needs a 'target' or 'at' position");
        std::string tn = s.nodes[static_cast<size_t>(i)].name;
        if (!ik_two_bone(s, i, target)) {
            if (mutates) doc.undo_once();
            return fail("ik: " + tn + " needs a parent and grandparent bone, and non-zero lengths");
        }
        return ok("solved two-bone IK for " + tn + " toward " + std::to_string(target.x) + "," +
                  std::to_string(target.y) + "," + std::to_string(target.z));
    }

    if (kind == "import_obj") {
        std::string path = require_str(op, "path");
        if (path.empty()) return fail("import_obj needs 'path'");
        size_t nodes_before = s.nodes.size();
        size_t meshes_before = s.meshes.size();
        ObjImportNotes notes;
        std::string err;
        if (!import_obj(s, path, err, notes)) {
            s.nodes.resize(nodes_before);
            s.meshes.resize(meshes_before);
            return fail("import_obj failed: " + err);
        }
        if (op.value("replace", false)) {
            s.next_id = 1;
            s.selection = -1;
            s.active_camera = -1;
        }
        std::string msg = "imported " + path + ": " + std::to_string(notes.meshes) + " meshes, " +
                          std::to_string(notes.faces) + " faces, " +
                          std::to_string(notes.vertices) + " verts";
        nlohmann::json data = {{"meshes", notes.meshes},
                               {"faces", notes.faces},
                               {"vertices", notes.vertices},
                               {"had_uvs", notes.had_uvs},
                               {"had_normals", notes.had_normals}};
        return {true, msg, data};
    }

    if (kind == "texture_import") {
        std::string path = require_str(op, "path");
        if (path.empty()) return fail("texture_import needs 'path'");
        const std::string role = require_str(op, "role", "normal");
        const int cap = texture_budget_cap(role);
        if (cap < 0) {
            if (mutates) doc.undo_once();
            return fail("texture_import: unknown texture role '" + role +
                        "'; known: hero, normal, modular, small");
        }
        if (op.contains("slot") &&
            texture_slot_canonical(require_str(op, "slot", "base_color")).empty()) {
            if (mutates) doc.undo_once();
            return fail("texture_import: unknown texture slot '" + require_str(op, "slot") + "'");
        }
        if ((op.contains("material") || op.contains("target") || op.contains("name")) &&
            !op.contains("material") && resolve_node(s, op) < 0) {
            if (mutates) doc.undo_once();
            return fail("texture_import: no target node");
        }
        std::vector<uint8_t> bytes;
        std::string err;
        if (!read_file_bytes(path, bytes, err)) {
            if (mutates) doc.undo_once();
            return fail("texture_import failed: " + err);
        }
        std::string mime;
        int w = 0, h = 0;
        if (!parse_image_dimensions(bytes, mime, w, h)) {
            if (mutates) doc.undo_once();
            return fail("texture_import: " + path +
                        " is not a PNG or JPEG file (dimensions could not be read)");
        }
        if (std::max(w, h) > cap) {
            if (mutates) doc.undo_once();
            return fail("texture_import: " + std::to_string(w) + "x" + std::to_string(h) +
                        " exceeds the " + role + " texture budget of " + std::to_string(cap) +
                        "px");
        }
        std::string name = require_str(op, "name", "");
        if (name.empty()) {
            name = path.substr(path.find_last_of('/') == std::string::npos
                                   ? 0
                                   : path.find_last_of('/') + 1);
            const size_t dot = name.find_last_of('.');
            if (dot != std::string::npos) name = name.substr(0, dot);
        }
        Texture tex;
        tex.name = unique_texture_name(s, name);
        tex.mime_type = mime;
        tex.bytes = std::move(bytes);
        tex.source = path;
        tex.width = w;
        tex.height = h;
        s.textures.push_back(std::move(tex));
        const int ti = static_cast<int>(s.textures.size()) - 1;
        nlohmann::json data = {{"texture", ti},
                               {"name", s.textures[static_cast<size_t>(ti)].name},
                               {"width", w},
                               {"height", h},
                               {"mime", mime}};
        if (op.contains("material") || op.contains("target")) {
            const int mi = resolve_material_for_texture(s, op);
            if (mi < 0) {
                if (mutates) doc.undo_once();
                return fail("texture_import: no material to assign the texture to");
            }
            const std::string slot = require_str(op, "slot", "base_color");
            const int texcoord = static_cast<int>(require_f(op, "texcoord", 0.0f));
            if (!set_material_texture_slot(s.materials[static_cast<size_t>(mi)], slot, ti,
                                           texcoord)) {
                if (mutates) doc.undo_once();
                return fail("texture_import: unknown texture slot '" + slot + "'");
            }
            data["slot"] = texture_slot_canonical(slot);
            data["material"] = s.materials[static_cast<size_t>(mi)].name;
            data["warnings"] = texture_assignment_warnings(
                s, mi, texture_slot_canonical(slot));
        }
        std::string msg = "imported texture '" +
                          s.textures[static_cast<size_t>(ti)].name + "' " +
                          std::to_string(w) + "x" + std::to_string(h) + " " + mime;
        if (data.contains("warnings"))
            for (const auto& wj : data["warnings"])
                msg += "; warning: " + wj.get<std::string>();
        return {true, msg, data};
    }

    if (kind == "texture_create") {
        const std::string kind_name = lower_copy(require_str(op, "kind", "checker"));
        if (kind_name != "checker" && kind_name != "gradient" && kind_name != "noise") {
            if (mutates) doc.undo_once();
            return fail("texture_create: unknown kind '" + kind_name +
                        "'; known: checker, gradient, noise");
        }
        if (op.contains("slot") &&
            texture_slot_canonical(require_str(op, "slot", "base_color")).empty()) {
            if (mutates) doc.undo_once();
            return fail("texture_create: unknown texture slot '" + require_str(op, "slot") + "'");
        }
        const std::string role = require_str(op, "role", "normal");
        const int cap = texture_budget_cap(role);
        if (cap < 0) {
            if (mutates) doc.undo_once();
            return fail("texture_create: unknown texture role '" + role +
                        "'; known: hero, normal, modular, small");
        }
        const int size = static_cast<int>(require_f(op, "size", 256.0f));
        if (size < 1 || size > cap) {
            if (mutates) doc.undo_once();
            return fail("texture_create: size " + std::to_string(size) + " is outside 1.." +
                        std::to_string(cap) + " for role '" + role + "'");
        }
        Vec3 a{1, 1, 1}, b{0, 0, 0};
        float alpha_a = 1.0f, alpha_b = 1.0f;
        if (op.contains("colors") && op["colors"].is_array() && op["colors"].size() >= 2) {
            // colours arrive as [[r,g,b],[r,g,b]] (a 4th component is
            // alpha, v9 slice 1 hair-card masks); read positionally.
            const auto& cs = op["colors"];
            if (cs[0].is_array() && cs[0].size() >= 3) {
                a = {cs[0][0].get<float>(), cs[0][1].get<float>(), cs[0][2].get<float>()};
                if (cs[0].size() >= 4) alpha_a = cs[0][3].get<float>();
            }
            if (cs[1].is_array() && cs[1].size() >= 3) {
                b = {cs[1][0].get<float>(), cs[1][1].get<float>(), cs[1][2].get<float>()};
                if (cs[1].size() >= 4) alpha_b = cs[1][3].get<float>();
            }
        } else {
            a = colour_from_op(op, "color_a", a);
            b = colour_from_op(op, "color_b", b);
        }
        std::string err;
        std::vector<uint8_t> bytes;
        int noise_seed = 0, noise_octaves = 4;
        float noise_frequency = 4.0f;
        std::string noise_mode = "fbm";
        if (kind_name == "checker") {
            const int cells = static_cast<int>(require_f(op, "cells", 8.0f));
            bytes = make_checker_png(size, a, b, cells, err, alpha_a, alpha_b);
        } else if (kind_name == "noise") {
            // Procedural noise texture (v2.0 P10 slice 2): fBm value noise
            // through the a -> b ramp, deterministic for a given seed.
            noise_seed = static_cast<int>(require_f(op, "seed", 0.0f));
            noise_octaves = static_cast<int>(require_f(op, "octaves", 4.0f));
            noise_frequency = require_f(op, "frequency", 4.0f);
            noise_mode = lower_copy(require_str(op, "mode", "fbm"));
            bytes = make_noise_png(size, a, b, noise_seed, noise_octaves, noise_frequency,
                                   noise_mode, err);
        } else {
            bytes = make_gradient_png(size, a, b, err, alpha_a, alpha_b);
        }
        if (bytes.empty()) {
            if (mutates) doc.undo_once();
            return fail("texture_create failed: " + err);
        }
        std::string mime;
        int w = 0, h = 0;
        if (!parse_image_dimensions(bytes, mime, w, h)) {
            if (mutates) doc.undo_once();
            return fail("texture_create: the generated PNG did not parse back");
        }
        Texture tex;
        tex.name = unique_texture_name(s, require_str(op, "name", "Texture"));
        tex.mime_type = mime;
        tex.bytes = std::move(bytes);
        tex.width = w;
        tex.height = h;
        s.textures.push_back(std::move(tex));
        const int ti = static_cast<int>(s.textures.size()) - 1;
        nlohmann::json data = {{"texture", ti},
                               {"name", s.textures[static_cast<size_t>(ti)].name},
                               {"kind", kind_name},
                               {"size", size},
                               {"width", w},
                               {"height", h}};
        if (kind_name == "noise") {
            data["seed"] = noise_seed;
            data["octaves"] = noise_octaves;
            data["frequency"] = noise_frequency;
            data["mode"] = noise_mode;
        }
        if (op.contains("material") || op.contains("target")) {
            const int mi = resolve_material_for_texture(s, op);
            if (mi < 0) {
                if (mutates) doc.undo_once();
                return fail("texture_create: no material to assign the texture to");
            }
            const std::string slot = require_str(op, "slot", "base_color");
            const int texcoord = static_cast<int>(require_f(op, "texcoord", 0.0f));
            if (!set_material_texture_slot(s.materials[static_cast<size_t>(mi)], slot, ti,
                                           texcoord)) {
                if (mutates) doc.undo_once();
                return fail("texture_create: unknown texture slot '" + slot + "'");
            }
            data["slot"] = texture_slot_canonical(slot);
            data["material"] = s.materials[static_cast<size_t>(mi)].name;
            data["warnings"] = texture_assignment_warnings(
                s, mi, texture_slot_canonical(slot));
        }
        std::string msg = "created " + kind_name + " texture '" +
                          s.textures[static_cast<size_t>(ti)].name + "' " +
                          std::to_string(w) + "x" + std::to_string(h);
        if (data.contains("warnings"))
            for (const auto& wj : data["warnings"])
                msg += "; warning: " + wj.get<std::string>();
        return {true, msg, data};
    }

    if (kind == "set_texture") {
        int ti = -1;
        if (op.contains("texture") && op["texture"].is_number_integer()) {
            ti = op["texture"].get<int>();
        } else if (op.contains("texture") && op["texture"].is_string()) {
            const std::string want = op["texture"].get<std::string>();
            for (size_t i = 0; i < s.textures.size(); ++i)
                if (s.textures[i].name == want) ti = static_cast<int>(i);
        }
        if (ti < 0 || ti >= static_cast<int>(s.textures.size())) {
            if (mutates) doc.undo_once();
            return fail("set_texture: no such texture '" +
                        (op.contains("texture") && op["texture"].is_string()
                             ? op["texture"].get<std::string>()
                             : std::string("?")) +
                        "'");
        }
        const std::string slot = require_str(op, "slot", "base_color");
        if (texture_slot_canonical(slot).empty()) {
            if (mutates) doc.undo_once();
            return fail("set_texture: unknown texture slot '" + slot + "'");
        }
        const int mi = resolve_material_for_texture(s, op);
        if (mi < 0) {
            if (mutates) doc.undo_once();
            return fail("set_texture: no target node or material");
        }
        Material& mat = s.materials[static_cast<size_t>(mi)];
        const int texcoord = op.contains("texcoord")
                                 ? static_cast<int>(require_f(op, "texcoord", 0.0f))
                                 : mat.texcoord;
        if (!set_material_texture_slot(mat, slot, ti, texcoord)) {
            if (mutates) doc.undo_once();
            return fail("set_texture: unknown texture slot '" + slot + "'");
        }
        const std::vector<std::string> warnings =
            texture_assignment_warnings(s, mi, texture_slot_canonical(slot));
        std::string msg = "texture '" +
                          s.textures[static_cast<size_t>(ti)].name + "' set as " +
                          texture_slot_canonical(slot) + " on material '" +
                          mat.name + "'";
        for (const std::string& w : warnings) msg += "; warning: " + w;
        return {true,
                msg,
                {{"texture", ti},
                 {"name", s.textures[static_cast<size_t>(ti)].name},
                 {"slot", texture_slot_canonical(slot)},
                 {"material", mat.name},
                 {"texcoord", mat.texcoord},
                 {"warnings", warnings}}};
    }

    // v4.5 kernel ops: the three repairs Family F used to report as
    // unfixable (normal_strength, over_budget_materials /
    // over_budget_textures / shader_variant_explosion /
    // material_slots_over) because the kernel had no op for them.
    if (kind == "normal_strength") {
        std::string err;
        const int mi = resolve_existing_material(s, op, err);
        if (mi < 0) {
            if (mutates) doc.undo_once();
            return fail("normal_strength: " + err);
        }
        Material& mat = s.materials[static_cast<size_t>(mi)];
        // Copy the name: fail paths call doc.undo_once(), which
        // restores the scene and invalidates `mat`/`tex` references;
        // building the message from them afterwards is UB (exposed
        // by the slice 15 Scene layout change).
        const std::string mat_name = mat.name;
        const bool has_scale = op.contains("scale");
        const bool has_target = op.contains("target_mean_deg");
        if (has_scale == has_target) {
            if (mutates) doc.undo_once();
            return fail("normal_strength: give exactly one of 'scale' (absolute "
                        "normal_scale) or 'target_mean_deg' (solve the scale from "
                        "the map)");
        }
        // Measure the effective strength at a given scale when the map
        // is a decodable PNG; null when there is nothing to measure.
        auto measure_at = [&](double scale) -> nlohmann::json {
            if (mat.tex_normal < 0 ||
                mat.tex_normal >= static_cast<int>(s.textures.size()))
                return nullptr;
            const Texture& tex = s.textures[static_cast<size_t>(mat.tex_normal)];
            if (tex.mime_type == "image/jpeg") return nullptr;
            NormalStrength ns;
            std::string merr;
            if (!measure_normal_strength(tex.bytes, scale, ns, merr)) return nullptr;
            return ns.mean_deg;
        };
        const float before = mat.normal_scale;
        const nlohmann::json mean_before = measure_at(before);
        double solved = 0.0;
        if (has_scale) {
            const float v = require_f(op, "scale", 0.0f);
            if (!(v > 0.0f) || !finite(v)) {
                if (mutates) doc.undo_once();
                return fail("normal_strength: scale must be > 0, got " +
                            std::to_string(v));
            }
            solved = v;
        } else {
            const double target = require_f(op, "target_mean_deg", 0.0f);
            if (!(target > 0.0) || !(target < 90.0)) {
                if (mutates) doc.undo_once();
                return fail("normal_strength: target_mean_deg must be in (0, 90), "
                            "got " +
                            std::to_string(target));
            }
            if (mat.tex_normal < 0 ||
                mat.tex_normal >= static_cast<int>(s.textures.size())) {
                if (mutates) doc.undo_once();
                return fail("normal_strength: material '" + mat_name +
                            "' has no normal map to solve a scale from; use "
                            "'scale' to set normal_scale directly");
            }
            const Texture& tex = s.textures[static_cast<size_t>(mat.tex_normal)];
            const std::string tex_name = tex.name;
            if (tex.mime_type == "image/jpeg") {
                if (mutates) doc.undo_once();
                return fail("normal_strength: normal map '" + tex_name +
                            "' is JPEG, which kiln cannot decode; use 'scale' "
                            "to set normal_scale directly");
            }
            NormalStrength map_ns;
            std::string merr;
            if (!measure_normal_strength(tex.bytes, 1.0, map_ns, merr)) {
                if (mutates) doc.undo_once();
                return fail("normal_strength: cannot measure normal map '" +
                            tex_name + "': " + merr);
            }
            if (map_ns.mean_deg <= 0.0) {
                if (mutates) doc.undo_once();
                return fail("normal_strength: normal map '" + tex_name +
                            "' is flat (mean deviation 0 deg); scaling cannot "
                            "create detail that is not in the map");
            }
            // Effective mean deviation rises monotonically with scale,
            // so bisection on the shared measurement solves it exactly.
            auto mean_at = [&](double scale) {
                NormalStrength ns;
                std::string e;
                measure_normal_strength(tex.bytes, scale, ns, e);
                return ns.mean_deg;
            };
            if (mean_at(1e-6) > target) {
                // Texels pointing into the surface (nz < 0) stay at
                // 90 deg no matter how far XY is scaled down, so the
                // effective mean has a floor scaling cannot cross.
                if (mutates) doc.undo_once();
                return fail("normal_strength: even at scale ~0 the effective "
                            "mean deviation of '" +
                            tex_name + "' is " + std::to_string(mean_at(1e-6)) +
                            " deg (texels pointing into the surface cannot be "
                            "scaled flat); target " + std::to_string(target) +
                            " deg is unreachable by scaling");
            }
            if (mean_at(kMaxSolvedNormalScale) < target) {
                const double approx =
                    std::tan(target * 3.141592653589793 / 180.0) /
                    std::tan(map_ns.mean_deg * 3.141592653589793 / 180.0);
                if (mutates) doc.undo_once();
                return fail("normal_strength: reaching " + std::to_string(target) +
                            " deg from a " + std::to_string(map_ns.mean_deg) +
                            " deg map needs scale ~" + std::to_string(approx) +
                            ", over the honest cap of " +
                            std::to_string(kMaxSolvedNormalScale) +
                            "; the map is too flat to strengthen by scaling");
            }
            double lo = 1e-6, hi = kMaxSolvedNormalScale;
            for (int it = 0; it < 60; ++it) {
                const double mid = 0.5 * (lo + hi);
                if (mean_at(mid) < target) lo = mid;
                else hi = mid;
            }
            solved = 0.5 * (lo + hi);
        }
        mat.normal_scale = static_cast<float>(solved);
        return {true,
                "normal strength on material '" + mat.name + "': normal_scale " +
                    std::to_string(before) + " -> " + std::to_string(mat.normal_scale),
                {{"material", mat.name},
                 {"normal_scale_before", before},
                 {"normal_scale", mat.normal_scale},
                 {"mean_deg_before", mean_before},
                 {"mean_deg", measure_at(mat.normal_scale)}}};
    }

    if (kind == "material_merge") {
        const std::string into_name = require_str(op, "into", "");
        const std::string from_name = require_str(op, "from", "");
        if (into_name.empty() || from_name.empty()) {
            if (mutates) doc.undo_once();
            return fail("material_merge: 'into' and 'from' material names are "
                        "required");
        }
        const int into_idx = find_material(s, into_name);
        const int from_idx = find_material(s, from_name);
        if (into_idx < 0 || from_idx < 0) {
            if (mutates) doc.undo_once();
            return fail("material_merge: no material named '" +
                        (into_idx < 0 ? into_name : from_name) + "'");
        }
        if (into_idx == from_idx) {
            if (mutates) doc.undo_once();
            return fail("material_merge: cannot merge material '" + into_name +
                        "' into itself");
        }
        const int materials_before = static_cast<int>(s.materials.size());
        Material& into = s.materials[static_cast<size_t>(into_idx)];
        const Material from = s.materials[static_cast<size_t>(from_idx)];
        // Semantics (documented in RPC.md): `into` wins every scalar and
        // PBR property. Texture slots are the one adoption rule: a slot
        // empty on `into` adopts `from`'s texture, a filled slot keeps
        // its own. texcoord follows `into`, unless `into` had no slots
        // at all and adopted some — then it takes `from`'s, so the
        // adopted maps read the UV set they were authored against.
        const char* slot_names[5] = {"base_color", "metallic_roughness", "normal",
                                     "occlusion", "emissive"};
        int* into_slots[5] = {&into.tex_base_color, &into.tex_metallic_roughness,
                              &into.tex_normal, &into.tex_occlusion,
                              &into.tex_emissive};
        const int from_slots[5] = {from.tex_base_color, from.tex_metallic_roughness,
                                   from.tex_normal, from.tex_occlusion,
                                   from.tex_emissive};
        bool into_had_slot = false;
        for (int k = 0; k < 5; ++k)
            if (*into_slots[k] >= 0) into_had_slot = true;
        nlohmann::json adopted = nlohmann::json::array();
        std::set<int> orphan_candidates;
        for (int k = 0; k < 5; ++k) {
            if (from_slots[k] < 0) continue;
            if (*into_slots[k] < 0) {
                *into_slots[k] = from_slots[k];
                adopted.push_back(slot_names[k]);
            } else {
                orphan_candidates.insert(from_slots[k]);
            }
        }
        if (!into_had_slot && !adopted.empty()) into.texcoord = from.texcoord;
        // Nodes using `from` move to `into`; indices above the removed
        // material shift down by one.
        const int new_into = into_idx > from_idx ? into_idx - 1 : into_idx;
        int reassigned = 0;
        for (Node& n : s.nodes) {
            if (n.material == from_idx) {
                n.material = new_into;
                ++reassigned;
            } else if (n.material > from_idx) {
                --n.material;
            }
        }
        s.materials.erase(s.materials.begin() + from_idx);
        const std::vector<std::string> removed =
            drop_unreferenced_textures(s, orphan_candidates);
        nlohmann::json removed_json = nlohmann::json::array();
        for (const std::string& name : removed) removed_json.push_back(name);
        return {true,
                "merged material '" + from_name + "' into '" + into_name + "' (" +
                    std::to_string(reassigned) + " nodes reassigned)",
                {{"into", into_name},
                 {"from", from_name},
                 {"materials_before", materials_before},
                 {"materials_after", static_cast<int>(s.materials.size())},
                 {"nodes_reassigned", reassigned},
                 {"slots_adopted", adopted},
                 {"textures_removed", removed_json}}};
    }

    if (kind == "slot_clear") {
        std::string err;
        const int mi = resolve_existing_material(s, op, err);
        if (mi < 0) {
            if (mutates) doc.undo_once();
            return fail("slot_clear: " + err);
        }
        const std::string slot = require_str(op, "slot", "");
        const std::string canonical = texture_slot_canonical(slot);
        if (canonical.empty()) {
            if (mutates) doc.undo_once();
            return fail("slot_clear: unknown texture slot '" + slot + "'");
        }
        Material& mat = s.materials[static_cast<size_t>(mi)];
        const int was = clear_material_texture_slot(mat, canonical);
        nlohmann::json cleared = nullptr;
        nlohmann::json texture_removed = nullptr;
        if (was >= 0 && was < static_cast<int>(s.textures.size())) {
            cleared = s.textures[static_cast<size_t>(was)].name;
            const std::vector<std::string> removed =
                drop_unreferenced_textures(s, {was});
            if (!removed.empty()) texture_removed = removed[0];
        }
        return {true,
                was >= 0 ? "cleared " + canonical + " slot on material '" + mat.name +
                               "'"
                         : canonical + " slot on material '" + mat.name +
                               "' was already empty",
                {{"material", mat.name},
                 {"slot", canonical},
                 {"was_set", was >= 0},
                 {"cleared", cleared},
                 {"texture_removed", texture_removed}}};
    }

    if (kind == "uv_box") {
        // The documented `target` was ignored: this read the selection, so
        // uv_box on "Src" silently UV'd whichever node was selected last.
        // Resolve the target like the other UV ops (selection is the
        // fallback when no target is given).
        std::string err;
        Mesh* mesh = resolve_modifier_mesh(s, op, err);
        if (!mesh) {
            if (mutates) doc.undo_once();
            return fail("uv_box: " + err);
        }
        const float scale = require_f(op, "scale", 1.0f);
        if (!(scale > 0.0f)) {
            if (mutates) doc.undo_once();
            return fail("uv_box: scale must be positive, got " + std::to_string(scale));
        }
        if (!apply_uv_box(*mesh, scale)) {
            if (mutates) doc.undo_once();
            return fail("uv_box: could not generate UVs for " + mesh->name);
        }
        return {true,
                "box UVs on " + mesh->name + " at scale " + std::to_string(scale),
                {{"mesh", mesh->name}, {"scale", scale}, {"has_uvs", mesh->has_uv}}};
    }

    if (kind == "uv_planar") {
        // Same fix as uv_box: the documented `target` was ignored and the
        // selection was used instead.
        std::string err;
        Mesh* mesh = resolve_modifier_mesh(s, op, err);
        if (!mesh) {
            if (mutates) doc.undo_once();
            return fail("uv_planar: " + err);
        }
        const std::string axis = lower_copy(require_str(op, "axis", "z"));
        if (axis != "x" && axis != "y" && axis != "z") {
            if (mutates) doc.undo_once();
            return fail("uv_planar: axis must be x, y or z, got '" + axis + "'");
        }
        const float scale = require_f(op, "scale", 1.0f);
        if (!(scale > 0.0f)) {
            if (mutates) doc.undo_once();
            return fail("uv_planar: scale must be positive, got " + std::to_string(scale));
        }
        if (!apply_uv_planar(*mesh, axis, scale)) {
            if (mutates) doc.undo_once();
            return fail("uv_planar: could not generate UVs for " + mesh->name);
        }
        return {true,
                "planar UVs on " + mesh->name + " along " + axis + " at scale " +
                    std::to_string(scale),
                {{"mesh", mesh->name},
                 {"axis", axis},
                 {"scale", scale},
                 {"has_uvs", mesh->has_uv}}};
    }

    // -- UV unwrap + texture baking (v2.0 P10 slice 1) --------------------
    //
    // uv_unwrap replaces box/planar projection with a real seam-based
    // unwrap (LSCM per chart, shelf-packed into [0,1]^2) and reports the
    // measured distortion per chart, so an agent can judge the unwrap
    // without rendering anything. texture_bake resamples a source texture
    // through UV space into a new texture in the scene store, which the
    // existing exporters then carry like any other texture.
    if (kind == "uv_unwrap") {
        std::string err;
        Mesh* mesh = resolve_modifier_mesh(s, op, err);
        if (!mesh) {
            if (mutates) doc.undo_once();
            return fail("uv_unwrap: " + err);
        }
        // Seams: "auto" (default), "none" (boundary only), or an explicit
        // list of [a, b] vertex pairs.
        bool auto_seams = true;
        std::vector<Edge> seams;
        if (op.contains("seams")) {
            if (op["seams"].is_string()) {
                const std::string mode = lower_copy(op["seams"].get<std::string>());
                if (mode == "auto") {
                    auto_seams = true;
                } else if (mode == "none") {
                    auto_seams = false;
                } else {
                    if (mutates) doc.undo_once();
                    return fail("uv_unwrap: unknown seams mode '" + mode +
                                "'; known: auto, none, or a list of [a, b] pairs");
                }
            } else if (op["seams"].is_array()) {
                auto_seams = false;
                for (const auto& je : op["seams"]) {
                    if (!je.is_array() || je.size() < 2 || !je[0].is_number_integer() ||
                        !je[1].is_number_integer()) {
                        if (mutates) doc.undo_once();
                        return fail("uv_unwrap: each seam must be an [a, b] vertex pair");
                    }
                    seams.push_back(make_edge(je[0].get<uint32_t>(), je[1].get<uint32_t>()));
                }
            } else {
                if (mutates) doc.undo_once();
                return fail("uv_unwrap: 'seams' must be \"auto\", \"none\", or a list of "
                            "[a, b] pairs");
            }
        }
        const double padding = require_f(op, "padding", 0.01f);
        UnwrapResult r = apply_uv_unwrap(*mesh, seams, auto_seams, padding);
        if (!r.ok) {
            if (mutates) doc.undo_once();
            return fail("uv_unwrap: " + r.error);
        }
        nlohmann::json data = uv_quality_json(r.quality);
        data["mesh"] = mesh->name;
        data["seams"] = r.seam_edges;
        data["seam_mode"] = auto_seams ? "auto" : "explicit";
        data["cg_iterations"] = r.cg_iterations;
        data["cg_residual"] = r.cg_residual;
        data["atlas_scale"] = r.atlas_scale;
        return {true,
                "unwrapped " + mesh->name + " into " +
                    std::to_string(r.quality.charts.size()) + " chart(s)",
                data};
    }

    if (kind == "uv_report") {
        std::string err;
        Mesh* mesh = resolve_modifier_mesh(s, op, err);
        if (!mesh) return fail("uv_report: " + err);
        UvQuality q = uv_quality(*mesh);
        if (!q.ok) return fail("uv_report: " + q.error);
        nlohmann::json data = uv_quality_json(q);
        data["mesh"] = mesh->name;
        data["seam_edges"] = static_cast<int>(mesh->uv_seams.size());
        return {true, "UV report for " + mesh->name, data};
    }

    // render_pathtrace: the path tracer (v2.0 P11 slice 1). Renders the
    // scene to a PNG file. Read-only: it changes nothing in the scene,
    // so it is on the non-mutating list above and pushes no undo state.
    // The seed is read as a double, not through require_f: a float
    // would silently round any seed above 2^24 and two different seeds
    // would render the same image.
    if (kind == "render_pathtrace") {
        const std::string path = require_str(op, "path", "");
        if (path.empty()) return fail("render_pathtrace needs 'path'");
        if (path.size() < 4 || path.substr(path.size() - 4) != ".png")
            return fail("render_pathtrace: path must end in '.png', got '" + path + "'");
        PathTraceSettings st;
        st.width = static_cast<int>(require_f(op, "width", 320.0f));
        st.height = static_cast<int>(require_f(op, "height", 180.0f));
        st.samples = static_cast<int>(require_f(op, "samples", 16.0f));
        st.bounces = static_cast<int>(require_f(op, "bounces", 4.0f));
        st.exposure = require_f(op, "exposure", 1.0f);
        // Render passes (v2.0 P11 slice 2): comma-separated names from
        // diffuse, specular, emission, shadow, depth, written next to
        // the main image as <stem>_<pass>.png. `depth_far` is the
        // distance a depth-pass value of 1.0 stands for.
        st.passes = require_str(op, "passes", "");
        st.depth_far = require_f(op, "depth_far", 10.0f);
        double seed_f = 0.0;
        if (op.contains("seed") && op["seed"].is_number()) seed_f = op["seed"].get<double>();
        if (st.width < 8 || st.width > 1024)
            return fail("render_pathtrace: width must be 8..1024, got " + std::to_string(st.width));
        if (st.height < 8 || st.height > 1024)
            return fail("render_pathtrace: height must be 8..1024, got " + std::to_string(st.height));
        if (st.samples < 1 || st.samples > 1024)
            return fail("render_pathtrace: samples must be 1..1024, got " + std::to_string(st.samples));
        if (st.bounces < 0 || st.bounces > 16)
            return fail("render_pathtrace: bounces must be 0..16, got " + std::to_string(st.bounces));
        if (st.exposure <= 0.0f || st.exposure > 64.0f)
            return fail("render_pathtrace: exposure must be > 0 and <= 64");
        if (st.depth_far < 0.1f || st.depth_far > 1000.0f)
            return fail("render_pathtrace: depth_far must be 0.1..1000, got " +
                        std::to_string(st.depth_far));
        if (seed_f < 0.0 || seed_f > 9007199254740992.0)
            return fail("render_pathtrace: seed must be 0..2^53");
        st.seed = static_cast<uint64_t>(seed_f);
        Preview img;
        PathTraceStats stats;
        PathTracePasses passes;
        std::string err;
        if (!render_pathtrace(s, st, img, stats, err, &passes))
            return fail("render_pathtrace: " + err);
        std::vector<uint8_t> png;
        if (!encode_png(img, png, err)) return fail("render_pathtrace: " + err);
        std::ofstream f(path, std::ios::binary);
        if (!f) return fail("render_pathtrace: cannot write " + path);
        f.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
        if (!f) return fail("render_pathtrace: write failed for " + path);
        nlohmann::json pass_list = nlohmann::json::array();
        const std::string stem = path.substr(0, path.size() - 4);
        for (const auto& [name, pimg] : passes.images) {
            const std::string ppath = stem + "_" + name + ".png";
            std::vector<uint8_t> ppng;
            if (!encode_png(pimg, ppng, err)) return fail("render_pathtrace: " + err);
            std::ofstream pf(ppath, std::ios::binary);
            if (!pf) return fail("render_pathtrace: cannot write " + ppath);
            pf.write(reinterpret_cast<const char*>(ppng.data()),
                     static_cast<std::streamsize>(ppng.size()));
            if (!pf) return fail("render_pathtrace: write failed for " + ppath);
            pass_list.push_back({{"name", name}, {"path", ppath}});
        }
        return {true,
                "pathtraced " + std::to_string(stats.width) + "x" + std::to_string(stats.height) +
                    " at " + std::to_string(stats.samples) + " samples, " +
                    std::to_string(stats.bounces) + " bounces, seed " + std::to_string(stats.seed) +
                    " to " + path,
                {{"path", path},
                 {"width", stats.width},
                 {"height", stats.height},
                 {"samples", stats.samples},
                 {"bounces", stats.bounces},
                 {"seed", stats.seed},
                 {"exposure", stats.exposure},
                 {"triangles", stats.triangles},
                 {"hit_fraction", stats.hit_fraction},
                 {"mean", {stats.mean.x, stats.mean.y, stats.mean.z}},
                 {"seconds", stats.seconds},
                 {"bytes", static_cast<int>(png.size())},
                 {"texture_warnings", texture_sampling_warnings(s)},
                 {"passes", std::move(pass_list)}}};
    }

    // -- render environment + fog (v2.0 P11 slice 2) -----------------
    //
    // The environment is scene state, not a render parameter: it
    // lives in Scene::env, survives save/load, undo and the journal,
    // and every render after it is set uses it. Fog is the same:
    // Scene::fog, one homogeneous density for the whole scene.

    if (kind == "env_set") {
        const std::string mode = lower_copy(require_str(op, "mode", "sky"));
        if (mode == "none") {
            s.env = Environment{};
            return {true, "environment cleared", {{"enabled", false}}};
        }
        if (mode != "sky" && mode != "texture") {
            if (mutates) doc.undo_once();
            return fail("env_set: mode must be sky, texture or none, got '" + mode + "'");
        }
        Environment e;
        e.enabled = true;
        e.mode = mode;
        e.intensity = require_f(op, "intensity", 1.0f);
        if (e.intensity < 0.0f) {
            if (mutates) doc.undo_once();
            return fail("env_set: intensity must be >= 0, got " + std::to_string(e.intensity));
        }
        if (mode == "sky") {
            e.zenith = require_vec3(op, "zenith", {0.35f, 0.55f, 0.9f});
            e.horizon = require_vec3(op, "horizon", {0.85f, 0.9f, 1.0f});
            e.ground = require_vec3(op, "ground", {0.25f, 0.22f, 0.2f});
        } else {
            const std::string tname = require_str(op, "texture", "");
            if (tname.empty()) {
                if (mutates) doc.undo_once();
                return fail("env_set: texture mode needs 'texture'");
            }
            int ti = -1;
            for (int i = 0; i < static_cast<int>(s.textures.size()); ++i) {
                if (s.textures[static_cast<size_t>(i)].name == tname) {
                    ti = i;
                    break;
                }
            }
            if (ti < 0) {
                if (mutates) doc.undo_once();
                return fail("env_set: no texture '" + tname + "'");
            }
            if (s.textures[static_cast<size_t>(ti)].mime_type != "image/png") {
                if (mutates) doc.undo_once();
                return fail("env_set: texture '" + tname + "' is " +
                            s.textures[static_cast<size_t>(ti)].mime_type +
                            ", not image/png (kiln has no JPEG decoder)");
            }
            e.tex = ti;
        }
        s.env = e;
        return {true,
                "environment set (" + mode + ")",
                {{"enabled", true},
                 {"mode", mode},
                 {"intensity", e.intensity},
                 {"texture", e.tex >= 0 ? s.textures[static_cast<size_t>(e.tex)].name
                                        : std::string()}}};
    }

    if (kind == "fog_set") {
        const float density = require_f(op, "density", 0.0f);
        if (density < 0.0f || density > 100.0f) {
            if (mutates) doc.undo_once();
            return fail("fog_set: density must be 0..100, got " + std::to_string(density));
        }
        const float g = require_f(op, "g", 0.0f);
        if (g < -1.0f || g > 1.0f) {
            if (mutates) doc.undo_once();
            return fail("fog_set: g must be -1..1, got " + std::to_string(g));
        }
        Fog f;
        f.enabled = density > 0.0f;
        f.density = density;
        f.albedo = require_vec3(op, "albedo", {1.0f, 1.0f, 1.0f});
        f.g = g;
        s.fog = f;
        return {true,
                f.enabled ? "fog set" : "fog cleared",
                {{"enabled", f.enabled},
                 {"density", f.density},
                 {"albedo", {f.albedo.x, f.albedo.y, f.albedo.z}},
                 {"g", f.g}}};
    }

    // render_compose: sum render passes back into an image (v2.0 P11
    // slice 2). Read-only: it reads PNG files and writes one, and
    // changes nothing in the scene, so it is on the non-mutating
    // list above and pushes no undo state.
    if (kind == "render_compose") {
        const std::string path = require_str(op, "path", "");
        if (path.empty()) return fail("render_compose needs 'path'");
        if (path.size() < 4 || path.substr(path.size() - 4) != ".png")
            return fail("render_compose: path must end in '.png', got '" + path + "'");
        std::vector<std::pair<std::string, std::vector<uint8_t>>> passes;
        std::vector<std::string> used;
        for (const char* name : {"diffuse", "specular", "emission"}) {
            if (!op.contains(name)) continue;
            const std::string ppath = require_str(op, name, "");
            std::ifstream in(ppath, std::ios::binary);
            if (!in) return fail(std::string("render_compose: cannot read pass '") + name +
                                 "' at " + ppath);
            std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)),
                                       std::istreambuf_iterator<char>());
            passes.emplace_back(name, std::move(bytes));
            used.push_back(name);
        }
        if (passes.empty())
            return fail("render_compose needs at least one of diffuse, specular, emission");
        std::vector<uint8_t> png;
        std::string err;
        if (!compose_passes(passes, png, err)) return fail("render_compose: " + err);
        std::ofstream f(path, std::ios::binary);
        if (!f) return fail("render_compose: cannot write " + path);
        f.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
        if (!f) return fail("render_compose: write failed for " + path);
        return {true,
                "composed " + std::to_string(used.size()) + " pass(es) to " + path,
                {{"path", path}, {"passes", used}, {"bytes", static_cast<int>(png.size())}}};
    }

    // render_denoise: bilateral denoise of a PNG (v2.0 P11 slice 2).
    // Read-only, same as render_compose.
    if (kind == "render_denoise") {
        const std::string path = require_str(op, "path", "");
        if (path.empty()) return fail("render_denoise needs 'path'");
        std::string out_path = require_str(op, "out", "");
        if (out_path.empty()) {
            if (path.size() < 4 || path.substr(path.size() - 4) != ".png")
                return fail("render_denoise: path must end in '.png', got '" + path + "'");
            out_path = path.substr(0, path.size() - 4) + "_denoised.png";
        }
        if (out_path.size() < 4 || out_path.substr(out_path.size() - 4) != ".png")
            return fail("render_denoise: out must end in '.png', got '" + out_path + "'");
        const int radius = static_cast<int>(require_f(op, "radius", 2.0f));
        const float sigma_space = require_f(op, "sigma_space", 1.5f);
        const float sigma_color = require_f(op, "sigma_color", 0.1f);
        std::ifstream in(path, std::ios::binary);
        if (!in) return fail("render_denoise: cannot read " + path);
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)),
                                   std::istreambuf_iterator<char>());
        std::vector<uint8_t> png;
        DenoiseStats stats;
        std::string err;
        if (!denoise_png(bytes, radius, sigma_space, sigma_color, png, stats, err))
            return fail("render_denoise: " + err);
        std::ofstream f(out_path, std::ios::binary);
        if (!f) return fail("render_denoise: cannot write " + out_path);
        f.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
        if (!f) return fail("render_denoise: write failed for " + out_path);
        return {true,
                "denoised " + path + " to " + out_path,
                {{"path", out_path},
                 {"noise_before", stats.noise_before},
                 {"noise_after", stats.noise_after},
                 {"mean_abs_change", stats.mean_abs_change},
                 {"bytes", static_cast<int>(png.size())}}};
    }

    // light_bake: bake direct diffuse radiance into a texture (v2.0
    // P11 slice 2). This closes the Pillar 4 deferral: the path
    // tracer is the engine, and now the bake pass exists. The bake
    // is direct light only (punctual lights with shadows and fog
    // attenuation, plus environment irradiance) — no indirect
    // bounces — and the baked texture is stored sRGB-encoded in the
    // scene texture store, like texture_bake's output. `path` is
    // optional: when given, the baked PNG is also written there.
    if (kind == "light_bake") {
        std::string err;
        Mesh* target = resolve_modifier_mesh(s, op, err);
        if (!target) {
            if (mutates) doc.undo_once();
            return fail("light_bake: " + err);
        }
        int node_idx = -1;
        if (op.contains("target") && op["target"].is_string()) {
            node_idx = s.find_node(op["target"].get<std::string>());
        } else {
            node_idx = s.selection;
        }
        if (node_idx < 0 || node_idx >= static_cast<int>(s.nodes.size())) {
            if (mutates) doc.undo_once();
            return fail("light_bake: no target node");
        }
        const int mi = s.nodes[static_cast<size_t>(node_idx)].material;
        if (mi < 0 || mi >= static_cast<int>(s.materials.size())) {
            if (mutates) doc.undo_once();
            return fail("light_bake: node '" + s.nodes[static_cast<size_t>(node_idx)].name +
                        "' has no material");
        }
        const Material& mat = s.materials[static_cast<size_t>(mi)];
        const int size = static_cast<int>(require_f(op, "size", 256.0f));
        LightBakeResult br;
        if (!bake_light_map(s, node_idx, *target, mat, size, br, err)) {
            if (mutates) doc.undo_once();
            return fail("light_bake: " + err);
        }
        Texture baked;
        baked.name = unique_texture_name(s, require_str(op, "name", "T_LightBaked"));
        baked.mime_type = "image/png";
        baked.bytes = br.png;
        baked.width = br.width;
        baked.height = br.height;
        s.textures.push_back(std::move(baked));
        const int bti = static_cast<int>(s.textures.size()) - 1;
        const std::string out_path = require_str(op, "path", "");
        if (!out_path.empty()) {
            std::ofstream f(out_path, std::ios::binary);
            if (!f) {
                if (mutates) doc.undo_once();
                return fail("light_bake: cannot write " + out_path);
            }
            f.write(reinterpret_cast<const char*>(br.png.data()),
                    static_cast<std::streamsize>(br.png.size()));
            if (!f) {
                if (mutates) doc.undo_once();
                return fail("light_bake: write failed for " + out_path);
            }
        }
        return {true,
                "baked direct light onto " + target->name + " as '" +
                    s.textures[static_cast<size_t>(bti)].name + "'",
                {{"texture", bti},
                 {"name", s.textures[static_cast<size_t>(bti)].name},
                 {"width", br.width},
                 {"height", br.height},
                 {"covered", br.covered},
                 {"sampled_texels", br.sampled_texels},
                 {"mean", {br.mean.x, br.mean.y, br.mean.z}},
                 {"path", out_path}}};
    }

    if (kind == "texture_bake") {
        std::string err;
        Mesh* target = resolve_modifier_mesh(s, op, err);
        if (!target) {
            if (mutates) doc.undo_once();
            return fail("texture_bake: " + err);
        }
        Mesh* source = target;
        int source_node = -1;
        if (op.contains("source") && op["source"].is_string()) {
            const std::string want = op["source"].get<std::string>();
            source_node = s.find_node(want);
            if (source_node < 0) {
                if (mutates) doc.undo_once();
                return fail("texture_bake: no node '" + want + "'");
            }
            const int mi = s.nodes[static_cast<size_t>(source_node)].mesh;
            if (mi < 0 || mi >= static_cast<int>(s.meshes.size())) {
                if (mutates) doc.undo_once();
                return fail("texture_bake: node '" + want + "' has no mesh");
            }
            source = &s.meshes[static_cast<size_t>(mi)];
        } else if (op.contains("target") && op["target"].is_string()) {
            source_node = s.find_node(op["target"].get<std::string>());
        } else {
            source_node = s.selection;
        }
        const std::string slot = texture_slot_canonical(require_str(op, "slot", "base_color"));
        if (slot.empty()) {
            if (mutates) doc.undo_once();
            return fail("texture_bake: unknown texture slot '" + require_str(op, "slot") + "'");
        }
        if (source_node < 0 || source_node >= static_cast<int>(s.nodes.size())) {
            if (mutates) doc.undo_once();
            return fail("texture_bake: no source node");
        }
        const int smi = s.nodes[static_cast<size_t>(source_node)].material;
        if (smi < 0 || smi >= static_cast<int>(s.materials.size())) {
            if (mutates) doc.undo_once();
            return fail("texture_bake: source node '" +
                        s.nodes[static_cast<size_t>(source_node)].name + "' has no material");
        }
        const Material& mat = s.materials[static_cast<size_t>(smi)];
        int ti = -1;
        if (slot == "base_color") ti = mat.tex_base_color;
        else if (slot == "metallic_roughness") ti = mat.tex_metallic_roughness;
        else if (slot == "normal") ti = mat.tex_normal;
        else if (slot == "occlusion") ti = mat.tex_occlusion;
        else if (slot == "emissive") ti = mat.tex_emissive;
        if (ti < 0 || ti >= static_cast<int>(s.textures.size())) {
            if (mutates) doc.undo_once();
            return fail("texture_bake: source material '" + mat.name +
                        "' has no texture in slot '" + slot + "'");
        }
        const Texture& tex = s.textures[static_cast<size_t>(ti)];
        const int size = static_cast<int>(require_f(op, "size", 256.0f));
        const std::string filter = lower_copy(require_str(op, "filter", "bilinear"));
        if (filter != "nearest" && filter != "bilinear") {
            if (mutates) doc.undo_once();
            return fail("texture_bake: unknown filter '" + filter +
                        "'; known: nearest, bilinear");
        }
        BakeResult br = bake_texture(*target, *source, tex, size, filter == "bilinear");
        if (!br.ok) {
            if (mutates) doc.undo_once();
            return fail("texture_bake: " + br.error);
        }
        Texture baked;
        baked.name = unique_texture_name(s, require_str(op, "name", "T_Baked"));
        baked.mime_type = "image/png";
        baked.bytes = std::move(br.png);
        baked.width = br.width;
        baked.height = br.height;
        s.textures.push_back(std::move(baked));
        const int bti = static_cast<int>(s.textures.size()) - 1;
        return {true,
                "baked '" + br.source_texture + "' onto " + target->name + " as '" +
                    s.textures[static_cast<size_t>(bti)].name + "'",
                {{"texture", bti},
                 {"name", s.textures[static_cast<size_t>(bti)].name},
                 {"width", br.width},
                 {"height", br.height},
                 {"covered", br.covered},
                 {"sampled_texels", br.sampled_texels},
                 {"source_texture", br.source_texture},
                 {"slot", slot},
                 {"filter", filter}}};
    }

    // -- lighting (v1.5 Pillar 4) ----------------------------------------
    //
    // A light is real scene data, not a name list: type, sRGB colour,
    // intensity, range and (for Spot) the full cone angle travel with the
    // node through scene JSON, GLB (KHR_lights_punctual), FBX and the
    // software renderer. Colour is sRGB in the scene and linear on
    // export, the same discipline as Material::albedo. Baking is
    // deferred, not faked: every light is live, and light_report says
    // so (see DESIGN-1.5.md Pillar 4).
    auto light_json = [](const Node& n) {
        return nlohmann::json{
            {"name", n.name},
            {"type", n.light == LightType::Point   ? "point"
                     : n.light == LightType::Spot ? "spot"
                                                  : "sun"},
            {"color", nlohmann::json::array({n.light_color.x, n.light_color.y, n.light_color.z})},
            {"color_space", "srgb"},
            {"intensity", n.light_intensity},
            {"range", n.light_range},
            {"angle_deg", n.light_angle_deg},
            {"baked", false},
        };
    };
    auto parse_light_type = [](const std::string& t, LightType& out) {
        const std::string k = lower_copy(t);
        if (k == "sun" || k == "directional") { out = LightType::Sun; return true; }
        if (k == "point" || k == "omni") { out = LightType::Point; return true; }
        if (k == "spot") { out = LightType::Spot; return true; }
        return false;
    };

    if (kind == "light_add") {
        LightType lt = LightType::Sun;
        const std::string ts = require_str(op, "type", "sun");
        if (!parse_light_type(ts, lt))
            return fail("light_add: type must be sun, point or spot, got '" + ts + "'");
        Node n;
        n.type = NodeType::Light;
        n.light = lt;
        n.name = require_str(op, "name",
                             lt == LightType::Point   ? "Point"
                             : lt == LightType::Spot ? "Spot"
                                                     : "Sun");
        n.translation = require_vec3(op, "translation", {0, 3, 0});
        n.rotation_deg = require_vec3(op, "rotation", {-50, 30, 0});
        n.light_color = require_vec3(op, "color", require_vec3(op, "albedo", n.light_color));
        n.light_intensity = require_f(op, "intensity", 1);
        n.light_range = require_f(op, "range", 0);
        n.light_angle_deg = require_f(op, "angle", 60);
        if (n.light_intensity < 0)
            return fail("light_add: intensity must be >= 0, got " +
                        std::to_string(n.light_intensity));
        if (n.light_range < 0)
            return fail("light_add: range must be >= 0 (0 = unlimited), got " +
                        std::to_string(n.light_range));
        if (n.light_angle_deg < 1 || n.light_angle_deg > 180)
            return fail("light_add: angle must be 1..180 degrees, got " +
                        std::to_string(n.light_angle_deg));
        int i = s.add_node(n);
        s.selection = i;
        return {true, "added light " + s.nodes[i].name, light_json(s.nodes[i])};
    }

    if (kind == "light_set") {
        int i = resolve_node(s, op);
        if (i < 0 || static_cast<size_t>(i) >= s.nodes.size() ||
            s.nodes[static_cast<size_t>(i)].type != NodeType::Light)
            return fail("light_set: target is not a light node");
        Node& n = s.nodes[static_cast<size_t>(i)];
        if (op.contains("type")) {
            LightType lt;
            if (!parse_light_type(require_str(op, "type", ""), lt))
                return fail("light_set: type must be sun, point or spot, got '" +
                            require_str(op, "type", "") + "'");
            n.light = lt;
        }
        if (op.contains("color") || op.contains("albedo"))
            n.light_color = require_vec3(op, "color", require_vec3(op, "albedo", n.light_color));
        if (op.contains("intensity")) {
            n.light_intensity = require_f(op, "intensity", n.light_intensity);
            if (n.light_intensity < 0)
                return fail("light_set: intensity must be >= 0, got " +
                            std::to_string(n.light_intensity));
        }
        if (op.contains("range")) {
            n.light_range = require_f(op, "range", n.light_range);
            if (n.light_range < 0)
                return fail("light_set: range must be >= 0 (0 = unlimited), got " +
                            std::to_string(n.light_range));
        }
        if (op.contains("angle")) {
            n.light_angle_deg = require_f(op, "angle", n.light_angle_deg);
            if (n.light_angle_deg < 1 || n.light_angle_deg > 180)
                return fail("light_set: angle must be 1..180 degrees, got " +
                            std::to_string(n.light_angle_deg));
        }
        if (op.contains("translation")) n.translation = require_vec3(op, "translation", n.translation);
        if (op.contains("rotation")) n.rotation_deg = require_vec3(op, "rotation", n.rotation_deg);
        return {true, "set light " + n.name, light_json(n)};
    }

    if (kind == "light_report") {
        nlohmann::json lights = nlohmann::json::array();
        int suns = 0, points = 0, spots = 0;
        for (const auto& n : s.nodes) {
            if (n.type != NodeType::Light) continue;
            if (n.light == LightType::Sun) ++suns;
            else if (n.light == LightType::Point) ++points;
            else ++spots;
            lights.push_back(light_json(n));
        }
        return {true,
                "lights: " + std::to_string(lights.size()) + " (" + std::to_string(suns) +
                    " sun, " + std::to_string(points) + " point, " + std::to_string(spots) +
                    " spot), all live, none baked",
                {{"lights", lights},
                 {"count", static_cast<int>(lights.size())},
                 {"sun", suns},
                 {"point", points},
                 {"spot", spots},
                 {"baking", "deferred — lightmap UVs + atlas + bake pass are a "
                            "P10/P11 follow-on (see DESIGN-1.5.md Pillar 4); "
                            "every light in this scene is live, none is baked"},
                 {"coverage",
                  {{"glb", "KHR_lights_punctual: sun/point/spot, colour linear, "
                           "intensity as written, range + spot cone angles"},
                   {"fbx", "sun/point/spot with effective colour (linear colour x "
                           "intensity) as one value; colour/intensity separation "
                           "is not recoverable through assimp; spot angle carried, "
                           "range NOT carried (assimp has no range field)"},
                   {"obj", "OBJ cannot carry lights: a light in the scene is not "
                           "written to a .obj file"}}}}};
    }

    if (kind == "export_obj") {
        std::string path = require_str(op, "path");
        if (path.empty()) return fail("export_obj needs 'path'");
        std::string err;
        if (!export_obj(s, path, err)) return fail("export_obj failed: " + err);
        int lights = 0;
        for (const auto& n : s.nodes)
            if (n.type == NodeType::Light) ++lights;
        // Evaluated modifier stacks (v4.5): name what was applied
        // and what evaluation stripped, in the result.
        const ExportModifierReport mod_report = export_modifier_report(s);
        nlohmann::json dropped = nlohmann::json::array();
        for (const std::string& d : mod_report.dropped) dropped.push_back(d);
        if (lights > 0)
            dropped.push_back("OBJ cannot carry lights; " +
                              std::to_string(lights) +
                              " light(s) in the scene were not written");
        std::string msg = "wrote " + path;
        if (!mod_report.applied.empty())
            msg += " (modifier stack evaluated: " +
                   std::to_string(mod_report.applied.size()) + " applied)";
        if (lights > 0)
            msg += " (note: OBJ cannot carry lights; " +
                   std::to_string(lights) + " light(s) in the scene were not written)";
        return {true, msg,
                {{"path", path},
                 {"applied_modifiers", mod_report.applied},
                 {"dropped", dropped}}};
    }

    if (kind == "export_fbx") {
        std::string path = require_str(op, "path");
        if (path.empty()) return fail("export_fbx needs 'path'");
        std::string err;
        FbxExportStats st;
        if (!export_fbx(s, path, st, err)) return fail("export_fbx failed: " + err);
        // The report is the point: an FBX that quietly lost a material
        // property is worse than one that says so. The dropped list and
        // the notice travel in the result data, not in a log an agent
        // never reads.
        nlohmann::json dropped = nlohmann::json::array();
        for (const auto& d : st.dropped) dropped.push_back(d);
        return {true,
                "wrote " + path + " (FBX, " + std::to_string(st.meshes) + " mesh(es), " +
                    std::to_string(st.materials) + " material(s), " +
                    std::to_string(st.lights) + " light(s), " +
                    std::to_string(st.bones) + " bone(s), " + std::to_string(st.clips) +
                    " clip(s))",
                {{"path", path},
                 {"nodes", st.nodes},
                 {"meshes", st.meshes},
                 {"materials", st.materials},
                 {"textures", st.textures},
                 {"lights", st.lights},
                 {"bones", st.bones},
                 {"animations", st.animations},
                 {"clips", st.clips},
                 {"applied_modifiers", st.applied_modifiers},
                 {"dropped", dropped},
                 {"notice", st.notice}}};
    }

    if (kind == "export_lods") {
        // LOD delivery format (decided at Stage 4 start, recorded in
        // DESIGN-1.5.md Pillar 5): separate files `_LOD0`..`_LOD3`, one
        // per format. The alternative — one GLB with a named LOD
        // extension (MSFT_lod) — was measured against reality and
        // rejected: glTF core has no LOD concept, Blender's glTF
        // add-on (4.4 / 5.1 manuals) does not list MSFT_lod among its
        // supported extensions, Godot 4 does not build LOD groups from
        // it on import (it generates its own LODs with meshoptimizer,
        // and hand-made LODs are used as separate nodes with visibility
        // ranges), and FBX / OBJ have no LOD extension at all. Separate
        // files are the only format that works the same way in Blender,
        // Godot, FBX, OBJ and GLB — and the only one verifiable here by
        // re-import. A single-file MSFT_lod export is not built
        // alongside: two half-done deliveries are worse than one real
        // one.
        std::string path = require_str(op, "path");
        if (path.empty()) return fail("export_lods needs 'path'");
        std::string format = op.value("format", std::string("glb"));
        for (char& c : format) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (format != "glb" && format != "fbx" && format != "obj")
            return fail("export_lods: unknown format '" + format + "' (glb, fbx or obj)");
        int levels = 3;
        if (op.contains("levels") && op["levels"].is_number())
            levels = std::max(1, std::min(3, int(op["levels"].get<float>())));
        // The path's extension, when present, must agree with the
        // format: silently rewriting hero.obj as hero_LOD0.glb would
        // be the exporter lying about what it wrote.
        size_t dot = path.find_last_of('.');
        size_t slash = path.find_last_of("/\\");
        std::string stem = path;
        if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) {
            std::string ext = path.substr(dot + 1);
            for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (ext != format)
                return fail("export_lods: path extension '." + ext + "' does not match format '" +
                            format + "'");
            stem = path.substr(0, dot);
        }
        if (s.meshes.empty()) return fail("export_lods: the scene has no meshes");
        auto tri_count = [](const Mesh& m) {
            size_t n = 0;
            for (const Face& f : m.faces)
                if (f.v.size() >= 3) n += f.v.size() - 2;
            return n;
        };
        // Evaluated modifier stacks (v4.5): LODs are built from the
        // evaluated geometry, so LOD0 is what the stack produces and
        // every level reduces that. The live meshes are restored
        // whole afterwards — base geometry, stack and prior LODs.
        const ExportModifierReport mod_report = export_modifier_report(s);
        // Save every mesh's LOD0 data so the swap below can always be
        // undone, including on an export failure halfway through.
        struct SavedMesh {
            Mesh* m;
            std::vector<Vec3> positions;
            std::vector<Face> faces;
            std::vector<CornerAttr> corner_attr;
            bool has_uv;
            std::vector<SkinVert> skin;
            std::vector<ShapeKey> shapes;
            bool smooth;
            int lod;
            std::vector<Modifier> modifiers;
            std::vector<LodLevel> lods;
            bool evaluated = false;
            Mesh authored;
        };
        std::vector<SavedMesh> saved;
        saved.reserve(s.meshes.size());
        for (auto& m : s.meshes) {
            saved.push_back({&m, m.positions, m.faces, m.corner_attr, m.has_uv,
                             m.skin, m.shapes, m.smooth, m.lod, m.modifiers,
                             m.lods, false, m});
        }
        auto restore_geometry = [&]() {
            for (auto& sv : saved) {
                sv.m->positions = sv.positions;
                sv.m->faces = sv.faces;
                sv.m->corner_attr = sv.corner_attr;
                sv.m->has_uv = sv.has_uv;
                sv.m->skin = sv.skin;
                sv.m->shapes = sv.shapes;
                sv.m->smooth = sv.smooth;
                sv.m->lod = sv.lod;
                mesh_sync_render(*sv.m);
            }
        };
        auto restore_all = [&]() {
            // Evaluated meshes go back to the authored mesh whole
            // (base geometry, stack, prior LODs); the rest keep the
            // LODs this export built, as before.
            for (auto& sv : saved) {
                if (sv.evaluated) *sv.m = sv.authored;
            }
            restore_geometry();
            for (auto& sv : saved) {
                if (sv.evaluated) *sv.m = sv.authored;
                mesh_sync_render(*sv.m);
            }
        };
        if (!mod_report.applied.empty()) {
            for (auto& sv : saved) {
                Mesh& m = *sv.m;
                bool any_enabled = false;
                for (const Modifier& mod : m.modifiers)
                    if (mod.enabled) any_enabled = true;
                if (!any_enabled) continue;
                Mesh eval;
                std::string err;
                if (!evaluate_modifiers(m, eval, err)) {
                    restore_all();
                    if (mutates) doc.undo_once();
                    return fail("export_lods: modifier evaluation failed on mesh '" +
                                m.name + "': " + err);
                }
                eval.modifiers.clear();
                eval.name = m.name;
                m = std::move(eval);
                sv.evaluated = true;
                // The saved LOD0 state is now the evaluated geometry:
                // levels swap from it, and the final restore puts
                // the authored base back from the fields below.
                sv.positions = m.positions;
                sv.faces = m.faces;
                sv.corner_attr = m.corner_attr;
                sv.has_uv = m.has_uv;
                sv.skin = m.skin;
                sv.shapes = m.shapes;
                sv.smooth = m.smooth;
                sv.lod = 0;
            }
        }
        // Build LODs for every mesh that does not have them yet. A mesh
        // that cannot be reduced fails the whole export with the reason:
        // shipping its LOD0 geometry at every level and calling it an
        // LOD would be fake quality, and the per-level ceiling in the
        // report would be a lie.
        for (auto& m : s.meshes) {
            if (int(m.lods.size()) < levels) {
                std::string err;
                if (!build_lods(m, levels, err)) {
                    restore_all();
                    if (mutates) doc.undo_once();
                    return fail(err);
                }
            }
        }
        int lights = 0;
        for (const auto& n : s.nodes)
            if (n.type == NodeType::Light) ++lights;
        nlohmann::json levels_json = nlohmann::json::array();
        nlohmann::json files_json = nlohmann::json::array();
        nlohmann::json dropped = nlohmann::json::array();
        std::string notice;
        static const float kFrac[3] = {0.60f, 0.30f, 0.15f};
        for (int level = 0; level <= levels; ++level) {
            // Geometry only: modifiers stay cleared and built LODs
            // stay in place until the final restore_all.
            restore_geometry();
            if (level > 0) {
                for (auto& m : s.meshes) {
                    const LodLevel& lv = m.lods[level - 1];
                    m.positions = lv.positions;
                    m.faces = lv.faces;
                    m.corner_attr = lv.corner_attr;
                    m.has_uv = lv.has_uv;
                    m.skin = lv.skin;
                    m.shapes = lv.shapes;
                    m.smooth = lv.smooth;
                    m.lod = level;
                    mesh_sync_render(m);
                }
            }
            size_t tris = 0, ceiling = 0;
            bool any_uv = false, any_skinned = false;
            size_t morphs = 0;
            for (auto& m : s.meshes) {
                tris += tri_count(m);
                // Ceiling per mesh: LOD0's triangles, or that count
                // times the level fraction, summed over meshes.
                size_t l0 = 0;
                if (level == 0) {
                    l0 = tri_count(m);
                } else {
                    // LOD0 count is the saved data's triangle count.
                    size_t n = 0;
                    for (const auto& sv : saved) {
                        if (sv.m != &m) continue;
                        for (const Face& f : sv.faces)
                            if (f.v.size() >= 3) n += f.v.size() - 2;
                    }
                    l0 = n;
                }
                ceiling += level == 0
                               ? l0
                               : static_cast<size_t>(std::floor(double(l0) * double(kFrac[level - 1])));
                if (m.has_uv) any_uv = true;
                if (!m.skin.empty()) any_skinned = true;
                morphs += m.shapes.size();
            }
            const std::string out =
                stem + "_LOD" + std::to_string(level) + "." + format;
            std::string err;
            bool wok = false;
            if (format == "glb") {
                // The journal is passed so the provenance recipe embeds
                // when it is on (v3.0 P13 slice 3, Family C). The
                // export_lods op itself is not in the journal yet — it
                // is recorded after this returns — so the recipe
                // reproduces the scene, not the export.
                wok = export_gltf(s, out, GlbPreview{}, &doc.journal, err);
            } else if (format == "obj") {
                wok = export_obj(s, out, err);
            } else {
                FbxExportStats st;
                wok = export_fbx(s, out, st, err);
                // The same dropped items recur at every level; list each
                // once, or the report reads as four different losses.
                for (const auto& d : st.dropped) {
                    bool seen = false;
                    for (const auto& e : dropped)
                        if (e.get<std::string>() == d) {
                            seen = true;
                            break;
                        }
                    if (!seen) dropped.push_back(d);
                }
                if (!st.notice.empty() && notice.empty()) notice = st.notice;
            }
            if (!wok) {
                restore_all();
                if (mutates) doc.undo_once();
                return fail("export_lods: level " + std::to_string(level) + " failed: " + err);
            }
            files_json.push_back(out);
            levels_json.push_back({{"level", level},
                                   {"file", out},
                                   {"triangles", tris},
                                   {"ceiling", ceiling},
                                   {"fraction", level == 0 ? 1.0 : double(kFrac[level - 1])},
                                   {"has_uv", any_uv},
                                   {"skinned", any_skinned},
                                   {"morph_targets", morphs},
                                   {"lights", format == "obj" ? 0 : lights}});
        }
        restore_all();
        for (const std::string& d : mod_report.dropped) dropped.push_back(d);
        if (format == "obj" && lights > 0) {
            dropped.push_back("OBJ cannot carry lights; " + std::to_string(lights) +
                              " light(s) in the scene were not written");
            if (notice.empty())
                notice = "OBJ cannot carry lights; lights are in the scene but not in the files";
        }
        if (format == "glb" && notice.empty())
            notice = "separate _LOD0.._LOD3 files; Godot uses hand-made LODs as separate "
                     "nodes with visibility ranges, and generates its own LODs on import";
        return {true,
                "wrote " + std::to_string(levels + 1) + " " + format +
                    " LOD files (_LOD0.._LOD" + std::to_string(levels) + ")",
                {{"format", format},
                 {"levels", levels},
                 {"files", files_json},
                 {"levels_report", levels_json},
                 {"lights_total", lights},
                 {"applied_modifiers", mod_report.applied},
                 {"dropped", dropped},
                 {"notice", notice}}};
    }

    if (kind == "shade_smooth" || kind == "shade_flat") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail(kind + ": no mesh");
        const bool want_smooth = (kind == "shade_smooth");
        if (mesh->smooth == want_smooth) {
            return ok(std::string(kind) + ": already " +
                      (want_smooth ? "smooth" : "flat"));
        }
        mesh->smooth = want_smooth;
        // Corner attributes carry per-corner normals, which would override the
        // shading choice, so authored normals are dropped when the mode
        // changes — but UVs stay (#584: shade_flat must not untexture).
        bool any_uv = false;
        for (CornerAttr& ca : mesh->corner_attr) {
            ca.has_normal = false;
            if (ca.has_uv) any_uv = true;
        }
        if (!any_uv) mesh->corner_attr.clear();
        mesh_sync_render(*mesh);
        return ok(std::string(kind) + ": " + (want_smooth ? "smooth" : "flat") + " shading on " +
                  mesh->name);
    }

    if (kind == "displace") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("displace: no mesh selected");
        if (mesh->positions.empty()) return fail("displace: the mesh has no vertices");
        const float amplitude = require_f(op, "amplitude", 0.1f);
        const float frequency = require_f(op, "frequency", 2.0f);
        const int seed = int(require_f(op, "seed", 0.0f));
        const int octaves = int(require_f(op, "octaves", 3.0f));
        const bool along_normal =
            op.contains("direction")
                ? require_str(op, "direction", "normal") == "normal"
                : true;
        const size_t before = mesh->positions.size();
        if (!(frequency > 0.0f)) {
            return fail("displace: frequency must be greater than 0, got " +
                        std::to_string(frequency));
        }
        if (octaves < 1 || octaves > 8) {
            return fail("displace: octaves must be 1..8, got " + std::to_string(octaves));
        }
        if (!displace_mesh(*mesh, amplitude, frequency, seed, octaves, along_normal)) {
            return fail("displace: could not displace " + std::to_string(before) +
                        " verts (the render mesh is out of step with the positions)");
        }
        const MeshStats ms = mesh_stats(*mesh);
        return {true,
                "displaced " + std::to_string(before) + " verts by amplitude " +
                    std::to_string(amplitude) + " at frequency " +
                    std::to_string(frequency) + " (seed " + std::to_string(seed) +
                    ", " + std::to_string(octaves) + " octaves); volume now " +
                    std::to_string(ms.signed_volume),
                {{"verts", ms.verts},
                 {"faces", ms.faces},
                 {"amplitude", amplitude},
                 {"frequency", frequency},
                 {"seed", seed},
                 {"octaves", octaves},
                 {"degenerate_faces", ms.degenerate_faces},
                 {"non_finite_verts", ms.non_finite},
                 {"watertight", ms.watertight() && ms.non_finite == 0},
                 {"surface_area", ms.surface_area},
                 {"signed_volume", ms.signed_volume}}};
    }

    if (kind == "skin") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("skin: no mesh selected");
        if (mesh->positions.empty()) return fail("skin: the mesh has no vertices");
        std::vector<int> bones;
        std::string names;
        if (op.contains("bones")) {
            if (!op["bones"].is_array()) return fail("skin: 'bones' must be a list of node names");
            for (const auto& b : op["bones"]) {
                const std::string nm = b.is_string() ? b.get<std::string>() : std::string();
                const int idx = s.find_node(nm);
                if (idx < 0 || static_cast<size_t>(idx) >= s.nodes.size() ||
                    s.nodes[static_cast<size_t>(idx)].type != NodeType::Bone) {
                    return fail("skin: '" + nm + "' is not a bone node");
                }
                if (!names.empty()) names += ",";
                names += nm;
                bones.push_back(idx);
            }
        } else {
            for (size_t i = 0; i < s.nodes.size(); ++i) {
                if (s.nodes[i].type == NodeType::Bone) {
                    bones.push_back(static_cast<int>(i));
                    if (!names.empty()) names += ",";
                    names += s.nodes[i].name;
                }
            }
        }
        if (bones.empty()) return fail("skin: no bones found; create bone nodes or pass 'bones'");
        const float falloff = require_f(op, "falloff", 0.5f);
        // Bone world positions drive the weights, so the mesh ends up skinned to
        // the pose the rig is actually in.
        mesh->joint_positions.clear();
        for (const int b : bones) {
            mesh->joint_positions.push_back(
                transform_point(s.world_matrix(b), Vec3{0, 0, 0}));
        }
        if (!skin_mesh(s, s.selection, *mesh, bones, falloff)) {
            return fail("skin: the mesh has no geometry to bind");
        }
        int unbound = 0;
        for (const SkinVert& sv : mesh->skin) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) sum += sv.w[k];
            if (std::fabs(sum - 1.0f) > 1e-3f) ++unbound;
        }
        const MeshStats ms = mesh_stats(*mesh);
        return {true,
                "skinned " + std::to_string(ms.verts) + " verts to " +
                    std::to_string(bones.size()) + " bones (" + names + ") with falloff " +
                    std::to_string(falloff) +
                    (unbound == 0 ? "" :
                        "; WARNING " + std::to_string(unbound) + " verts have weights that "
                        "do not sum to 1"),
                {{"verts", ms.verts},
                 {"bones", bones.size()},
                 {"bone_names", names},
                 {"falloff", falloff},
                 {"weights_not_normalised", unbound},
                 {"watertight", ms.watertight()}}};
    }

    if (kind == "boolean") {
        const std::string mode = require_str(op, "mode", "union");
        int bm = -1;
        if (mode == "union") bm = 0;
        else if (mode == "difference") bm = 1;
        else if (mode == "intersect") bm = 2;
        else {
            return fail("boolean: unknown mode '" + mode +
                        "'; use union, difference or intersect");
        }
        const int res = int(require_f(op, "resolution", 64.0f));
        const int ai = s.selection;
        if (ai < 0 || static_cast<size_t>(ai) >= s.nodes.size()) {
            return fail("boolean: select the first operand");
        }
        const Node& an = s.nodes[ai];
        if (an.type != NodeType::Mesh || an.mesh < 0 ||
            static_cast<size_t>(an.mesh) >= s.meshes.size()) {
            return fail("boolean: the selection is not a mesh");
        }
        const int bi = s.find_node(require_str(op, "other", ""));
        if (bi < 0 || static_cast<size_t>(bi) >= s.nodes.size()) {
            return fail("boolean: 'other' must name an existing node");
        }
        const Node& bn = s.nodes[bi];
        if (bn.type != NodeType::Mesh || bn.mesh < 0 ||
            static_cast<size_t>(bn.mesh) >= s.meshes.size()) {
            return fail("boolean: 'other' is not a mesh");
        }
        if (bi == ai) return fail("boolean: the two operands are the same object");

        // Both operands are baked to world space first. A boolean in local space
        // gives a wrong answer for any moved or rotated operand, and moving an
        // object is the most ordinary thing a user does.
        Mesh wa, wb;
        mesh_append_transformed(wa, s.meshes[an.mesh], s.world_matrix(ai));
        mesh_append_transformed(wb, s.meshes[bn.mesh], s.world_matrix(bi));
        wa.smooth = true;
        wb.smooth = true;

        Mesh out;
        if (!boolean_mesh(wa, wb, out, bm, res)) {
            return fail("boolean: the operation produced no surface. Disjoint operands "
                        "give an empty intersection; a resolution of " +
                        std::to_string(res) + " may also be too fine to resolve the "
                        "overlap.");
        }
        s.meshes.push_back(std::move(out));
        const int mi = static_cast<int>(s.meshes.size()) - 1;
        Mesh* nm = &s.meshes[mi];
        std::string base_name = s.meshes[an.mesh].name;
        if (base_name.empty()) base_name = "Mesh";
        Node n;
        n.type = NodeType::Mesh;
        n.name = base_name + "_" + mode;
        n.mesh = mi;
        n.material = an.material;
        const int i = s.add_node(n);
        s.selection = i;
        s.edit_mode = EditMode::Object;
        s.face_sel.clear();
        s.edge_sel.clear();
        s.vert_sel.clear();
        const MeshStats ms = mesh_stats(*nm);
        return {true,
                "boolean " + mode + " of " + base_name + " and " + bn.name + ": " +
                    std::to_string(ms.faces) + " faces, " +
                    std::to_string(ms.verts) + " verts, " +
                    (ms.watertight() && ms.non_finite == 0
                         ? "watertight"
                         : "NOT watertight: " + std::to_string(ms.boundary_edges) +
                               " boundary, " + std::to_string(ms.nonmanifold_edges) +
                               " non-manifold, " + std::to_string(ms.non_finite) +
                               " non-finite") +
                    ", volume " + std::to_string(ms.signed_volume) + " at resolution " +
                    std::to_string(res),
                {{"mode", mode},
                 {"faces", ms.faces},
                 {"verts", ms.verts},
                 {"boundary_edges", ms.boundary_edges},
                 {"nonmanifold_edges", ms.nonmanifold_edges},
                 {"degenerate_faces", ms.degenerate_faces},
                 {"non_finite_verts", ms.non_finite},
                 {"watertight", ms.watertight() && ms.non_finite == 0},
                 {"signed_volume", ms.signed_volume},
                 {"surface_area", ms.surface_area},
                 {"resolution", res}}};
    }

    if (kind == "remesh") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("remesh: no mesh selected");
        if (mesh->faces.empty()) return fail("remesh: the mesh has no faces");
        const size_t before = mesh->faces.size();

        // `target` is what a caller actually wants, so the resolution is searched
        // rather than exposed. Face count rises monotonically with resolution, so
        // a bisection finds the closest setting; the search is bounded to 7 steps
        // so a large mesh cannot make this unbounded.
        Mesh best;
        int best_res = 0;
        long long target = 0;
        bool use_target = false;
        if (op.contains("target") && op["target"].is_number()) {
            target = static_cast<long long>(op["target"].get<float>());
            use_target = target >= 8;
        }
        if (!use_target) {
            const int res = int(require_f(op, "resolution", 48.0f));
            if (!remesh_mesh(*mesh, best, res)) {
                return fail("remesh: could not extract a surface at resolution " +
                            std::to_string(res) + ". The input must be a closed surface.");
            }
            best_res = res;
        } else {
            int lo = 6, hi = 192;
            long long best_err = -1;
            for (int step = 0; step < 7 && lo <= hi; ++step) {
                const int mid = (lo + hi) / 2;
                Mesh probe;
                if (!remesh_mesh(*mesh, probe, mid)) break;
                best = std::move(probe);
                best_res = mid;
                const long long err = std::llabs(static_cast<long long>(best.faces.size()) -
                                                 target);
                if (best_err < 0 || err < best_err) best_err = err;
                if (best_err == 0) break;
                if (static_cast<long long>(best.faces.size()) < target) lo = mid + 1;
                else hi = mid - 1;
            }
            if (best.faces.empty()) {
                return fail("remesh: could not extract a surface. The input must be a "
                            "closed surface.");
            }
        }
        if (best.faces.size() < 4) return fail("remesh: extraction produced too few faces");
        // Saved before the move: the destination is the same object, so reading
        // the name afterwards would return the extracted mesh's empty name.
        const std::string keep_name = mesh->name;
        *mesh = std::move(best);
        mesh->name = keep_name;
        mesh_sync_render(*mesh);
        const MeshStats ms = mesh_stats(*mesh);
        return {true,
                "remeshed " + std::to_string(before) + " faces to " +
                    std::to_string(ms.faces) + " at resolution " + std::to_string(best_res) +
                    ", " + std::to_string(ms.verts) + " verts, " +
                    (ms.watertight() ? "watertight" : "NOT watertight: " +
                        std::to_string(ms.boundary_edges) + " boundary and " +
                        std::to_string(ms.nonmanifold_edges) + " non-manifold edges") +
                    ", volume " + std::to_string(ms.signed_volume),
                {{"faces_before", before},
                 {"faces_after", ms.faces},
                 {"verts", ms.verts},
                 {"boundary_edges", ms.boundary_edges},
                 {"nonmanifold_edges", ms.nonmanifold_edges},
                 {"degenerate_faces", ms.degenerate_faces},
                 {"non_finite_verts", ms.non_finite},
                 {"watertight", ms.watertight() && ms.non_finite == 0},
                 {"signed_volume", ms.signed_volume},
                 {"surface_area", ms.surface_area},
                 {"resolution", best_res}}};
    }

    // -- Retopology + sculpt (v2.0 P10 slice 2) --------------------------
    //
    // retopo is the pipeline stage on top of `remesh`: voxel extraction to
    // a target triangle count, then warped-quad splitting and
    // surface-projected relaxation, with the measured quality in the
    // result. sculpt is a brush stroke (grab / smooth / inflate) in a
    // radius around a centre, with the displacement measured in world
    // units. Both are undoable through the normal per-op snapshot.
    if (kind == "retopo") {
        std::string err;
        Mesh* mesh = resolve_modifier_mesh(s, op, err);
        if (!mesh) {
            if (mutates) doc.undo_once();
            return fail("retopo: " + err);
        }
        // The count is `count` when both a mesh name and a count are
        // given (a string `target` names the mesh); a bare numeric
        // `target` is the count, for the `remesh` op's call shape.
        long long target = 1000;
        if (op.contains("count") && op["count"].is_number())
            target = static_cast<long long>(op["count"].get<float>());
        else if (op.contains("target") && op["target"].is_number())
            target = static_cast<long long>(op["target"].get<float>());
        const double max_planarity = require_f(op, "max_planarity", 0.05f);
        Mesh out;
        RetopoReport rep;
        if (!retopo_mesh(*mesh, out, target, max_planarity, rep)) {
            if (mutates) doc.undo_once();
            return fail("retopo: " + rep.error);
        }
        // retopo_mesh replaces the whole mesh: the new surface has no
        // correspondence to the old one, so UVs, skin weights, LOD levels
        // and the modifier stack do not survive. That is stated here and
        // in the docs rather than silently dropped.
        *mesh = std::move(out);
        mesh_sync_render(*mesh);
        return {true,
                "retopologized " + mesh->name + " from " +
                    std::to_string(rep.faces_before) + " to " +
                    std::to_string(rep.tris_after) + " triangles (" +
                    std::to_string(rep.quads_after) + " quads), volume error " +
                    std::to_string(rep.volume_error_pct) + "%",
                {{"faces_before", rep.faces_before},
                 {"tris_after", rep.tris_after},
                 {"quads_after", rep.quads_after},
                 {"quad_ratio", rep.quad_ratio},
                 {"faces_target", rep.faces_target},
                 {"volume_before", rep.volume_before},
                 {"volume_after", rep.volume_after},
                 {"volume_error_pct", rep.volume_error_pct},
                 {"boundary_edges", rep.boundary_edges},
                 {"nonmanifold_edges", rep.nonmanifold_edges},
                 {"degenerate_faces", rep.degenerate_faces},
                 {"watertight", rep.watertight},
                 {"resolution", rep.resolution},
                 {"quads_paired", rep.quads_paired},
                 {"worst_aspect_before", rep.worst_aspect_before},
                 {"worst_aspect_after", rep.worst_aspect_after},
                 {"max_planarity_after", rep.max_planarity_after},
                 {"uvs_preserved", false},
                 {"skin_preserved", false}}};
    }

    if (kind == "sculpt") {
        std::string err;
        Mesh* mesh = resolve_modifier_mesh(s, op, err);
        if (!mesh) {
            if (mutates) doc.undo_once();
            return fail("sculpt: " + err);
        }
        const std::string brush = lower_copy(require_str(op, "brush", "grab"));
        const Vec3 center = op.contains("center") ? require_vec3(op, "center", mesh_centroid(*mesh))
                                                   : mesh_centroid(*mesh);
        const float radius = require_f(op, "radius", 0.5f);
        const float strength = require_f(op, "strength", brush == "smooth" ? 0.5f : 0.1f);
        const Vec3 direction = require_vec3(op, "direction", {0, 0, 1});
        const int iterations = static_cast<int>(require_f(op, "iterations", 1.0f));
        SculptReport rep;
        if (!sculpt_mesh(*mesh, brush, center, radius, strength, direction, iterations, rep)) {
            if (mutates) doc.undo_once();
            return fail("sculpt: " + rep.error);
        }
        return {true,
                "sculpted " + mesh->name + " (" + brush + "): " +
                    std::to_string(rep.affected) + " verts moved, max displacement " +
                    std::to_string(rep.max_displacement),
                {{"brush", brush},
                 {"affected", rep.affected},
                 {"max_displacement", rep.max_displacement},
                 {"mean_displacement", rep.mean_displacement},
                 {"watertight", rep.watertight},
                 {"boundary_edges", rep.boundary_edges},
                 {"nonmanifold_edges", rep.nonmanifold_edges}}};
    }

    if (kind == "decimate") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("decimate: no mesh");
        if (mesh->faces.size() < 4) return fail("decimate: mesh has fewer than 4 faces");
        size_t before_faces = mesh->faces.size();
        size_t before_verts = mesh->positions.size();
        float ratio = require_f(op, "ratio", 0.0f);
        if (!(ratio > 0.0f) || ratio >= 1.0f)
            return fail("decimate: ratio must be in (0, 1), got " + std::to_string(ratio));
        // `method` picks the algorithm. qem is the default: measured on a
        // watertight 528-triangle sphere it hits the requested ratio exactly,
        // keeps the surface closed with zero boundary and zero degenerate faces,
        // and drifts 6-20x less volume than clustering (-0.6% vs -13.2% at
        // ratio 0.5). Clustering cannot hit the target at all: it reached 33% of
        // 0.75 and 23% of 0.5.
        //
        // Both depend on a valid input. A mesh with holes or non-manifold edges
        // is refused rather than reduced into something that looks fine, because
        // a decimator run on a broken mesh returns confident nonsense.
        const std::string method = op.value("method", std::string("qem"));

        // Manifold precheck: every edge of a closed surface is used exactly
        // twice. Anything else means the input already has a hole.
        {
            std::map<std::pair<uint32_t, uint32_t>, int> counts;
            for (const Face& f : mesh->faces) {
                const size_t nv = f.v.size();
                for (size_t i = 0; i < nv; ++i) {
                    const uint32_t u = f.v[i], w = f.v[(i + 1) % nv];
                    if (u == w) continue;
                    counts[{std::min(u, w), std::max(u, w)}] += 1;
                }
            }
            int boundary = 0, over = 0;
            for (const auto& kv : counts) {
                if (kv.second == 1) ++boundary;
                else if (kv.second > 2) ++over;
            }
            if (boundary > 0 || over > 0) {
                return fail(
                    "decimate: the selected mesh is not a closed surface (" +
                    std::to_string(boundary) + " boundary edge(s), " +
                    std::to_string(over) + " non-manifold edge(s)). Fix the mesh "
                    "first; reducing a holed or non-manifold surface would give a "
                    "result that looks plausible and is not.");
            }
        }

        bool ok = false;
        if (method == "qem") {
            const int max_collapses =
                static_cast<int>(op.value("max_collapses", 20000));
            ok = decimate_qem(*mesh, ratio, max_collapses);
        } else if (method == "cluster") {
            ok = decimate_mesh(*mesh, ratio);
        } else {
            return fail("decimate: unknown method '" + method + "'; use qem or cluster");
        }
        if (!ok) {
            if (mutates) doc.undo_once();
            return fail("decimate: no valid collapse found at ratio " + std::to_string(ratio) +
                        " (method " + method + ")");
        }
        std::string msg = "decimated " + std::to_string(before_faces) + " faces to " +
                          std::to_string(mesh->faces.size()) + ", " +
                          std::to_string(before_verts) + " verts to " +
                          std::to_string(mesh->positions.size());
        return {true, msg, {{"faces_before", before_faces},
                            {"faces_after", mesh->faces.size()},
                            {"verts_before", before_verts},
                            {"verts_after", mesh->positions.size()},
                            {"ratio", ratio}}};
    }

    if (kind == "recalc_normals") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("recalc_normals: no mesh");
        if (!recalc_normals(*mesh)) {
            if (mutates) doc.undo_once();
            return fail("recalc_normals: mesh has no faces");
        }
        return ok("recalculated normals on " + std::to_string(mesh->positions.size()) + " verts");
    }

    if (kind == "separate_parts" || kind == "separate_loose") {
        Mesh* mesh = s.selected_mesh();
        if (!mesh) return fail("separate_parts: no mesh");
        int ni = s.selection;
        std::vector<Mesh> parts = separate_loose_meshes(*mesh);
        if (parts.size() < 2) return fail("separate_parts: mesh is already one connected piece");
        s.meshes[static_cast<size_t>(s.nodes[static_cast<size_t>(ni)].mesh)] = std::move(parts[0]);
        for (size_t i = 1; i < parts.size(); ++i) {
            Node child;
            child.name = s.unique_name(mesh->name + "_part" + std::to_string(i));
            child.type = NodeType::Mesh;
            child.parent = ni;
            child.material = s.nodes[static_cast<size_t>(ni)].material;
            child.translation = s.nodes[static_cast<size_t>(ni)].translation;
            child.rotation_deg = s.nodes[static_cast<size_t>(ni)].rotation_deg;
            child.scale = s.nodes[static_cast<size_t>(ni)].scale;
            child.mesh = static_cast<int>(s.meshes.size());
            s.meshes.push_back(std::move(parts[i]));
            s.add_node(child);
        }
        return ok("separated " + std::to_string(parts.size()) + " connected pieces");
    }

    if (kind == "import" || kind == "import_gltf" || kind == "import_fbx") {
        std::string path = require_str(op, "path");
        if (path.empty()) return fail("import needs 'path'");
        bool replace = op.value("replace", false);
        // auto_weld (#584): import split normals/UV seams leave
        // coincident unwelded vertices whose boundary edges read as
        // holes at the gate. Opt-in: true welds at 1e-5, a number is
        // the weld distance. Holes before/after are reported.
        float auto_weld_dist = 0.0f;
        if (op.contains("auto_weld")) {
            if (op["auto_weld"].is_boolean() && op["auto_weld"].get<bool>())
                auto_weld_dist = 1e-5f;
            else if (op["auto_weld"].is_number())
                auto_weld_dist = op["auto_weld"].get<float>();
        }
        size_t nodes_before = s.nodes.size();
        size_t meshes_before = s.meshes.size();
        size_t materials_before = s.materials.size();
        size_t textures_before = s.textures.size();
        auto apply_auto_weld = [&](nlohmann::json& d, std::string& msg) {
            if (auto_weld_dist <= 0.0f) return;
            int holes_before = 0, holes_after = 0, welded = 0;
            for (size_t mi = meshes_before; mi < s.meshes.size(); ++mi) {
                Mesh& mesh = s.meshes[mi];
                holes_before += mesh_stats(mesh).boundary_edges;
                if (weld_distance(mesh, auto_weld_dist)) ++welded;
                holes_after += mesh_stats(mesh).boundary_edges;
            }
            d["auto_weld"] = {{"distance", auto_weld_dist},
                              {"meshes_welded", welded},
                              {"holes_before", holes_before},
                              {"holes_after", holes_after}};
            msg += "; auto-weld holes " + std::to_string(holes_before) +
                   " -> " + std::to_string(holes_after);
        };
        GltfImportStats st;
        std::string err;
        // FBX and the other assimp formats go through assimp; glTF keeps its
        // own reader, which is kiln's native path and already tested.
        // assimp must not take over formats kiln already reads natively, or the
        // tested glTF path would be silently replaced by a second implementation.
        // assimp also cannot read a bare .gltf (it wants the .glb container), so
        // an explicit .gltf must stay on the native reader too.
        static const char* const kNative[] = {".gltf", ".glb"};
        bool native = false;
        for (const char* ext : kNative) {
            const std::string p = path;
            const std::size_t d = p.rfind('.');
            if (d != std::string::npos) {
                std::string e = p.substr(d);
                for (char& c : e) {
                    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
                }
                if (e == ext) native = true;
            }
        }
        const bool assimp_path = !native && ((kind == "import_fbx") || fbx_can_read(path));
        if (assimp_path) {
            FbxImportStats fst = import_fbx(s, path, err);
            if (fst.meshes == 0) {
                // Do not fall through to the glTF reader: assimp already said
                // why, and reporting a JSON error for a binary FBX file sent the
                // caller looking in entirely the wrong place.
                s.nodes.resize(nodes_before);
                s.meshes.resize(meshes_before);
                s.materials.resize(materials_before);
            s.textures.resize(textures_before);
                return fail("import failed via assimp: " +
                            (err.empty() ? std::string("the file contains no mesh geometry")
                                         : err));
            }
            {
                if (replace) {
                    s.next_id = 1;
                    s.selection = -1;
                    s.active_camera = -1;
                }
                nlohmann::json d = nlohmann::json::object();
                d["nodes"] = fst.nodes;
                d["meshes"] = fst.meshes;
                d["materials"] = fst.materials;
                d["faces"] = fst.faces;
                d["vertices"] = fst.vertices;
                d["cameras"] = fst.cameras;
                d["lights"] = fst.lights;
                d["bones"] = fst.bones;
                d["skins"] = fst.skins;
                d["clips"] = fst.clips;
                d["tracks"] = fst.tracks;
                d["keys"] = fst.keys;
                d["unit_scale_factor"] = fst.unit_scale_factor;
                d["metres_per_unit"] = fst.metres_per_unit;
                if (!fst.notice.empty()) d["notice"] = fst.notice;
                d["reader"] = "assimp";
                if (!fst.dropped_attributes.empty()) {
                    d["dropped_attributes"] = fst.dropped_attributes;
                }
                std::string msg = "imported " + std::to_string(fst.meshes) +
                                  " mesh(es), " + std::to_string(fst.vertices) +
                                  " vertices via assimp";
                if (fst.clips > 0)
                    msg += ", " + std::to_string(fst.clips) + " clip(s) (" +
                           std::to_string(fst.tracks) + " tracks, " +
                           std::to_string(fst.keys) + " keys)";
                if (fst.metres_per_unit != 1.0)
                    msg += " (units converted to metres x" +
                           std::to_string(fst.metres_per_unit) + ")";
                apply_auto_weld(d, msg);
                return {true, msg, d};
            }
        }
        st = import_gltf(s, path, err);
        if (!err.empty()) {
            s.nodes.resize(nodes_before);
            s.meshes.resize(meshes_before);
            s.materials.resize(materials_before);
            s.textures.resize(textures_before);
            return fail("import failed: " + err);
        }
        if (st.meshes == 0 && st.cameras == 0 && st.materials == 0) {
            s.nodes.resize(nodes_before);
            s.meshes.resize(meshes_before);
            s.materials.resize(materials_before);
            s.textures.resize(textures_before);
            return fail("import read no geometry from " + path);
        }
        if (replace) {
            s.next_id = 1;
            s.selection = -1;
            s.active_camera = -1;
        }
        nlohmann::json data = nlohmann::json::object();
        data["nodes"] = st.nodes;
        data["meshes"] = st.meshes;
        data["primitives"] = st.primitives;
        data["materials"] = st.materials;
        data["textures"] = st.textures;
        data["faces"] = st.faces;
        data["vertices"] = st.vertices;
        data["cameras"] = st.cameras;
        data["lights"] = st.lights;
        data["skins"] = st.skins;
        data["bones"] = st.bones;
        data["skinned_vertices"] = st.skinned_vertices;
        data["skipped_modes"] = st.skipped_modes;
        if (!st.dropped_attributes.empty()) data["dropped_attributes"] = st.dropped_attributes;
        if (!st.unsupported_extensions.empty())
            data["unsupported_extensions"] = st.unsupported_extensions;
        std::string msg = "imported " + path + ": " + std::to_string(st.meshes) + " meshes, " +
                          std::to_string(st.faces) + " faces, " +
                          std::to_string(st.vertices) + " verts, " +
                          std::to_string(st.materials) + " materials";
        if (st.skins > 0)
            msg += ", " + std::to_string(st.skins) + " skins/" + std::to_string(st.bones) +
                   " bones";
        if (st.skipped_modes > 0)
            msg += ", " + std::to_string(st.skipped_modes) + " primitives skipped";
        if (!st.dropped_attributes.empty()) {
            msg += " (dropped:";
            for (const auto& a : st.dropped_attributes) msg += " " + a;
            msg += ")";
        }
        if (!st.unsupported_extensions.empty()) {
            msg += " (unhandled extensions:";
            for (const auto& e : st.unsupported_extensions) msg += " " + e;
            msg += ")";
        }
        apply_auto_weld(data, msg);
        return {true, msg, data};
    }

    // P13 slice 1 — Family A intent compilation and the P13 registry
    // (v3.0). The conformance ops read the Document journal for
    // provenance: which planned ops actually ran. A mutating intent op
    // that fails writes no state, so its undo entry is popped here
    // instead of leaving a no-op undo step behind.
    if (kind == "intent_compile" || kind == "intent_clarify" || kind == "intent_conformance" ||
        kind == "intent_deviate" || kind == "intent_infer_params" || kind == "intent_negatives" ||
        kind == "intent_multimodal" || kind == "intent_spec_diff" || kind == "intent_to_tests" ||
        kind == "intent_from_doc" || kind == "intent_completeness" || kind == "intent_assumptions" ||
        kind == "intent_decompose" || kind == "intent_expand_set" ||
        kind == "intent_ambiguity_report" || kind == "intent_style_lock" ||
        kind == "p13_list" || kind == "p13_status") {
        IntentResult r;
        if (kind == "intent_compile") r = intent_compile_op(s, op);
        else if (kind == "intent_clarify") r = intent_clarify_op(s, op);
        else if (kind == "intent_conformance") r = intent_conformance_op(s, op, doc.journal);
        else if (kind == "intent_deviate") r = intent_deviate_op(s, op, doc.journal);
        else if (kind == "intent_infer_params") r = intent_infer_params_op(s, op);
        else if (kind == "intent_negatives") r = intent_negatives_op(s, op, doc.journal);
        else if (kind == "intent_multimodal") r = intent_multimodal_op(s, op);
        else if (kind == "intent_spec_diff") r = intent_spec_diff_op(s, op);
        else if (kind == "intent_to_tests") r = intent_to_tests_op(s, op);
        else if (kind == "intent_from_doc") r = intent_from_doc_op(s, op);
        else if (kind == "intent_completeness") r = intent_completeness_op(s, op);
        else if (kind == "intent_assumptions") r = intent_assumptions_op(s, op);
        else if (kind == "intent_decompose") r = intent_decompose_op(s, op);
        else if (kind == "intent_expand_set") r = intent_expand_set_op(s, op);
        else if (kind == "intent_ambiguity_report") r = intent_ambiguity_op(s, op);
        else if (kind == "intent_style_lock") r = intent_style_lock_op(s, op);
        else if (kind == "p13_list") r = p13_list_op(op);
        else r = p13_status_op();
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_intent(r);
    }

    // P13 slice 2 — Family B self-verification (v3.0). The conformance
    // and hallucination ops read the Document journal for provenance;
    // the evidence ops read it for the bundle. A mutating verify op
    // that fails writes no state, so its undo entry is popped here
    // instead of leaving a no-op undo step behind.
    if (kind == "verify_render_critique" || kind == "verify_silhouette" ||
        kind == "verify_proportion" || kind == "verify_conform" ||
        kind == "verify_multi_view" || kind == "verify_topology_health" ||
        kind == "verify_repair_plan" || kind == "verify_adversarial" ||
        kind == "verify_confidence" || kind == "verify_uncertainty" ||
        kind == "verify_hallucination_guard" || kind == "verify_convergence" ||
        kind == "verify_contact_sheet" || kind == "verify_material_critique" ||
        kind == "verify_render_classify" || kind == "verify_oracle_synth" ||
        kind == "verify_evidence" || kind == "verify_self_diff" ||
        kind == "verify_regression_gate" || kind == "verify_spec_oracle_run") {
        VerifyResult r;
        if (kind == "verify_render_critique") r = verify_render_critique_op(s, op);
        else if (kind == "verify_silhouette") r = verify_silhouette_op(s, op);
        else if (kind == "verify_proportion") r = verify_proportion_op(s, op);
        else if (kind == "verify_conform") r = verify_conform_op(s, op, doc.journal);
        else if (kind == "verify_multi_view") r = verify_multi_view_op(s, op);
        else if (kind == "verify_topology_health") r = verify_topology_health_op(s, op);
        else if (kind == "verify_repair_plan") r = verify_repair_plan_op(s, op);
        else if (kind == "verify_adversarial") r = verify_adversarial_op(s, op);
        else if (kind == "verify_confidence") r = verify_confidence_op(s, op);
        else if (kind == "verify_uncertainty") r = verify_uncertainty_op(s, op);
        else if (kind == "verify_hallucination_guard")
            r = verify_hallucination_guard_op(s, op, doc.journal);
        else if (kind == "verify_convergence") r = verify_convergence_op(op);
        else if (kind == "verify_contact_sheet") r = verify_contact_sheet_op(s, op);
        else if (kind == "verify_material_critique") r = verify_material_critique_op(s, op);
        else if (kind == "verify_render_classify") r = verify_render_classify_op(s, op);
        else if (kind == "verify_oracle_synth") r = verify_oracle_synth_op(op);
        else if (kind == "verify_evidence") r = verify_evidence_op(s, op, doc.journal);
        else if (kind == "verify_self_diff") r = verify_self_diff_op(s, op);
        else if (kind == "verify_regression_gate") r = verify_regression_gate_op(s, op);
        else r = verify_spec_oracle_run_op(s, op, doc.journal);
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_verify(r);
    }

    // v4.5 slice 8 — beauty (critique loop, wear, form, neural-as-clay
    // finishing, presentation, side-by-side verdict). A beauty op
    // that fails writes no state, so its undo entry is popped here.
    if (kind == "beauty_critique" || kind == "beauty_form" || kind == "beauty_wear" ||
        kind == "beauty_finish_texture" || kind == "beauty_present" ||
        kind == "beauty_compare") {
        BeautyResult r;
        if (kind == "beauty_critique") r = beauty_critique_op(s, op);
        else if (kind == "beauty_form") r = beauty_form_op(s, op);
        else if (kind == "beauty_wear") r = beauty_wear_op(s, op);
        else if (kind == "beauty_finish_texture") r = beauty_finish_texture_op(s, op);
        else if (kind == "beauty_present") r = beauty_present_op(s, op);
        else r = beauty_compare_op(s, op);
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_beauty(r);
    }

    // v5 slice 2 — reference library + OCR ingestion. A storing op
    // that fails writes no state, so its undo entry is popped here.
    if (kind == "ref_subject_add" || kind == "ref_view_add" ||
        kind == "ref_measure_add" || kind == "ref_palette_set" ||
        kind == "ref_query" || kind == "ref_list" || kind == "ref_brief" ||
        kind == "ref_verify" || kind == "ref_remove" ||
        kind == "ref_ocr_status" || kind == "ref_ocr_ingest") {
        RefLibResult r;
        if (kind == "ref_subject_add") r = ref_subject_add_op(s, op);
        else if (kind == "ref_view_add") r = ref_view_add_op(s, op);
        else if (kind == "ref_measure_add") r = ref_measure_add_op(s, op);
        else if (kind == "ref_palette_set") r = ref_palette_set_op(s, op);
        else if (kind == "ref_query") r = ref_query_op(s, op);
        else if (kind == "ref_list") r = ref_list_op(s, op);
        else if (kind == "ref_brief") r = ref_brief_op(s, op);
        else if (kind == "ref_verify") r = ref_verify_op(s, op);
        else if (kind == "ref_remove") r = ref_remove_op(s, op);
        else if (kind == "ref_ocr_status") r = ref_ocr_status_op(s, op);
        else r = ref_ocr_ingest_op(s, op);
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_reflib(r);
    }
    // v5 slice 1 — live viewport camera + lenses + pixel-code
    // measurement. A failing lens/camera op writes no state, so its
    // undo entry is popped here.
    if (kind.rfind("view_", 0) == 0 || kind.rfind("lens_", 0) == 0 ||
        kind == "pixel_measure" || kind == "pixel_pick") {
        LensResult r;
        if (kind == "view_orbit") r = view_orbit_op(s, op);
        else if (kind == "view_pan") r = view_pan_op(s, op);
        else if (kind == "view_zoom") r = view_zoom_op(s, op);
        else if (kind == "view_spin") r = view_spin_op(s, op);
        else if (kind == "view_preset") r = view_preset_op(s, op);
        else if (kind == "view_save") r = view_save_op(s, op);
        else if (kind == "view_recall") r = view_recall_op(s, op);
        else if (kind == "view_focus") r = view_focus_op(s, op);
        else if (kind == "view_turntable") r = view_turntable_op(s, op);
        else if (kind == "view_state") r = view_state_op(s, op);
        else if (kind == "lens_contour") r = lens_contour_op(s, op);
        else if (kind == "lens_depth") r = lens_depth_op(s, op);
        else if (kind == "lens_linework") r = lens_linework_op(s, op);
        else if (kind == "lens_normal") r = lens_normal_op(s, op);
        else if (kind == "lens_uv") r = lens_uv_op(s, op);
        else if (kind == "lens_material") r = lens_material_op(s, op);
        else if (kind == "lens_section") r = lens_section_op(s, op);
        else if (kind == "lens_ghost") r = lens_ghost_op(s, op);
        else if (kind == "lens_curvature") r = lens_curvature_op(s, op);
        else if (kind == "lens_thickness") r = lens_thickness_op(s, op);
        else if (kind == "pixel_measure") r = pixel_measure_op(s, op);
        else if (kind == "pixel_pick") r = pixel_pick_op(s, op);
        else { if (mutates) doc.undo.pop_back(); return fail("unknown op: " + kind); }
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_lens(r);
    }

    // v5 slice 4 — model-quality refinement. A failing refine op
    // writes no state, so its undo entry is popped here.
    if (kind.rfind("refine_", 0) == 0) {
        RefineResult r;
        if (kind == "refine_seam_report") r = refine_seam_report_op(s, op);
        else if (kind == "refine_seam_blend") r = refine_seam_blend_op(s, op);
        else if (kind == "refine_contour_smooth") r = refine_contour_smooth_op(s, op);
        else if (kind == "refine_proportions") r = refine_proportions_op(s, op);
        else if (kind == "refine_symmetry") r = refine_symmetry_op(s, op);
        else if (kind == "refine_fair") r = refine_fair_op(s, op);
        else if (kind == "refine_silhouette") r = refine_silhouette_op(s, op);
        else if (kind == "refine_pass") r = refine_pass_op(s, op);
        else { if (mutates) doc.undo.pop_back(); return fail("unknown op: " + kind); }
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_refine(r);
    }

    // v5 slice 5 — UV flow + texture-space intelligence. A failing
    // op writes no state, so its undo entry is popped here.
    if (kind == "uv_unify_field" ||
        kind == "uv_stitch_field" ||
        kind == "uv_continuity_solve" ||
        kind == "uv_phase_align" ||
        kind == "uv_direction_align" ||
        kind == "uv_wrap_axis" ||
        kind == "uv_sphere_field" ||
        kind == "uv_density_equalize" ||
        kind == "uv_density_set" ||
        kind == "uv_relax_field" ||
        kind == "uv_seam_hide" ||
        kind == "uv_atlas_pack" ||
        kind == "pattern_texture_create" ||
        kind == "uv_repair_pass" ||
        kind == "uv_flow_report" ||
        kind == "uv_flow_seams" ||
        kind == "uv_density_report" ||
        kind == "uv_direction_report" ||
        kind == "uv_seam_visibility" ||
        kind == "pattern_flow_check" ||
        kind == "texture_probe" ||
        kind == "texture_surface_report" ||
        kind == "uv_atlas_report" ||
        kind == "uv_worst_triangles" ||
        kind == "uv_mirror_check" ||
        kind == "uv_island_report" ||
        kind == "uv_texel_footprint" ||
        kind == "uv_seam_gate") {
        UvFlowResult r;
        if (kind == "uv_flow_report") r = uv_flow_report_op(s, op);
        else if (kind == "uv_flow_seams") r = uv_flow_seams_op(s, op);
        else if (kind == "uv_density_report") r = uv_density_report_op(s, op);
        else if (kind == "uv_direction_report") r = uv_direction_report_op(s, op);
        else if (kind == "uv_seam_visibility") r = uv_seam_visibility_op(s, op);
        else if (kind == "pattern_flow_check") r = pattern_flow_check_op(s, op);
        else if (kind == "texture_probe") r = texture_probe_op(s, op);
        else if (kind == "texture_surface_report") r = texture_surface_report_op(s, op);
        else if (kind == "uv_atlas_report") r = uv_atlas_report_op(s, op);
        else if (kind == "uv_worst_triangles") r = uv_worst_triangles_op(s, op);
        else if (kind == "uv_mirror_check") r = uv_mirror_check_op(s, op);
        else if (kind == "uv_island_report") r = uv_island_report_op(s, op);
        else if (kind == "uv_texel_footprint") r = uv_texel_footprint_op(s, op);
        else if (kind == "uv_seam_gate") r = uv_seam_gate_op(s, op);
        else if (kind == "uv_unify_field") r = uv_unify_field_op(s, op);
        else if (kind == "uv_stitch_field") r = uv_stitch_field_op(s, op);
        else if (kind == "uv_continuity_solve") r = uv_continuity_solve_op(s, op);
        else if (kind == "uv_phase_align") r = uv_phase_align_op(s, op);
        else if (kind == "uv_direction_align") r = uv_direction_align_op(s, op);
        else if (kind == "uv_wrap_axis") r = uv_wrap_axis_op(s, op);
        else if (kind == "uv_sphere_field") r = uv_sphere_field_op(s, op);
        else if (kind == "uv_density_equalize") r = uv_density_equalize_op(s, op);
        else if (kind == "uv_density_set") r = uv_density_set_op(s, op);
        else if (kind == "uv_relax_field") r = uv_relax_field_op(s, op);
        else if (kind == "uv_seam_hide") r = uv_seam_hide_op(s, op);
        else if (kind == "uv_atlas_pack") r = uv_atlas_pack_op(s, op);
        else if (kind == "pattern_texture_create") r = pattern_texture_create_op(s, op);
        else if (kind == "uv_repair_pass") r = uv_repair_pass_op(s, op);
        else { if (mutates) doc.undo.pop_back(); return fail("unknown op: " + kind); }
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_uvflow(r);
    }

    // v5 slice 6 — material transmission. A failing op writes no
    // state, so its undo entry is popped here.
    if (        kind == "transmission_set" ||
        kind == "transmission_preset" ||
        kind == "transmission_clear" ||
        kind == "transmission_copy" ||
        kind == "transmission_blend" ||
        kind == "transmission_tune" ||
        kind == "thickness_bake" ||
        kind == "attenuation_fit" ||
        kind == "transmission_repair" ||
        kind == "membrane_make" ||
        kind == "glass_make" ||
        kind == "transmission_pass" ||
        kind == "transmission_report" ||
        kind == "transmission_probe" ||
        kind == "translucency_score" ||
        kind == "see_through_check" ||
        kind == "attenuation_report" ||
        kind == "attenuation_curve" ||
        kind == "thickness_measure" ||
        kind == "fresnel_report" ||
        kind == "refraction_report" ||
        kind == "ior_sweep" ||
        kind == "membrane_report" ||
        kind == "light_through_report" ||
        kind == "transmission_render_check" ||
        kind == "transmission_compare" ||
        kind == "transmission_audit" ||
        kind == "transmission_gate" ||
        kind == "optics_trace_report" ||
        kind == "optics_deviation_report" ||
        kind == "optics_focus_report") {
        TransmissionResult r;
        if (kind == "transmission_set") r = transmission_set_op(s, op);
        else if (kind == "transmission_preset") r = transmission_preset_op(s, op);
        else if (kind == "transmission_clear") r = transmission_clear_op(s, op);
        else if (kind == "transmission_copy") r = transmission_copy_op(s, op);
        else if (kind == "transmission_blend") r = transmission_blend_op(s, op);
        else if (kind == "transmission_tune") r = transmission_tune_op(s, op);
        else if (kind == "thickness_bake") r = thickness_bake_op(s, op);
        else if (kind == "attenuation_fit") r = attenuation_fit_op(s, op);
        else if (kind == "transmission_repair") r = transmission_repair_op(s, op);
        else if (kind == "membrane_make") r = membrane_make_op(s, op);
        else if (kind == "glass_make") r = glass_make_op(s, op);
        else if (kind == "transmission_pass") r = transmission_pass_op(s, op);
        else if (kind == "transmission_report") r = transmission_report_op(s, op);
        else if (kind == "transmission_probe") r = transmission_probe_op(s, op);
        else if (kind == "translucency_score") r = translucency_score_op(s, op);
        else if (kind == "see_through_check") r = see_through_check_op(s, op);
        else if (kind == "attenuation_report") r = attenuation_report_op(s, op);
        else if (kind == "attenuation_curve") r = attenuation_curve_op(s, op);
        else if (kind == "thickness_measure") r = thickness_measure_op(s, op);
        else if (kind == "fresnel_report") r = fresnel_report_op(s, op);
        else if (kind == "refraction_report") r = refraction_report_op(s, op);
        else if (kind == "ior_sweep") r = ior_sweep_op(s, op);
        else if (kind == "membrane_report") r = membrane_report_op(s, op);
        else if (kind == "light_through_report") r = light_through_report_op(s, op);
        else if (kind == "transmission_render_check") r = transmission_render_check_op(s, op);
        else if (kind == "transmission_compare") r = transmission_compare_op(s, op);
        else if (kind == "transmission_audit") r = transmission_audit_op(s, op);
        else if (kind == "transmission_gate") r = transmission_gate_op(s, op);
        else if (kind == "optics_trace_report") r = optics_trace_report_op(s, op);
        else if (kind == "optics_deviation_report") r = optics_deviation_report_op(s, op);
        else if (kind == "optics_focus_report") r = optics_focus_report_op(s, op);
        else { if (mutates) doc.undo.pop_back(); return fail("unknown op: " + kind); }
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_transmission(r);
    }
    // v5 slice 7 — surface detail fields. A failing op writes no
    // state, so its undo entry is popped here.
    if (        kind == "detail_field_list" ||
        kind == "detail_field_inspect" ||
        kind == "detail_density_report" ||
        kind == "detail_flow_report" ||
        kind == "pattern_scale_check" ||
        kind == "detail_coverage_report" ||
        kind == "detail_probe" ||
        kind == "surface_relief_measure" ||
        kind == "detail_wear_report" ||
        kind == "detail_seam_report" ||
        kind == "detail_kind_report" ||
        kind == "detail_compare" ||
        kind == "detail_audit" ||
        kind == "detail_gate" ||
        kind == "detail_field_create" ||
        kind == "detail_field_remove" ||
        kind == "detail_field_set" ||
        kind == "detail_target_set" ||
        kind == "detail_scale_set" ||
        kind == "detail_scale_equalize" ||
        kind == "detail_flow_align" ||
        kind == "detail_wear_blend" ||
        kind == "surface_relief_bake" ||
        kind == "detail_texture_bake" ||
        kind == "detail_preset_apply" ||
        kind == "detail_copy" ||
        kind == "detail_blend" ||
        kind == "detail_repair_pass") {
        DetailResult r;
        if (kind == "detail_field_list") r = detail_field_list_op(s, op);
        else if (kind == "detail_field_inspect") r = detail_field_inspect_op(s, op);
        else if (kind == "detail_density_report") r = detail_density_report_op(s, op);
        else if (kind == "detail_flow_report") r = detail_flow_report_op(s, op);
        else if (kind == "pattern_scale_check") r = pattern_scale_check_op(s, op);
        else if (kind == "detail_coverage_report") r = detail_coverage_report_op(s, op);
        else if (kind == "detail_probe") r = detail_probe_op(s, op);
        else if (kind == "surface_relief_measure") r = surface_relief_measure_op(s, op);
        else if (kind == "detail_wear_report") r = detail_wear_report_op(s, op);
        else if (kind == "detail_seam_report") r = detail_seam_report_op(s, op);
        else if (kind == "detail_kind_report") r = detail_kind_report_op(s, op);
        else if (kind == "detail_compare") r = detail_compare_op(s, op);
        else if (kind == "detail_audit") r = detail_audit_op(s, op);
        else if (kind == "detail_gate") r = detail_gate_op(s, op);
        else if (kind == "detail_field_create") r = detail_field_create_op(s, op);
        else if (kind == "detail_field_remove") r = detail_field_remove_op(s, op);
        else if (kind == "detail_field_set") r = detail_field_set_op(s, op);
        else if (kind == "detail_target_set") r = detail_target_set_op(s, op);
        else if (kind == "detail_scale_set") r = detail_scale_set_op(s, op);
        else if (kind == "detail_scale_equalize") r = detail_scale_equalize_op(s, op);
        else if (kind == "detail_flow_align") r = detail_flow_align_op(s, op);
        else if (kind == "detail_wear_blend") r = detail_wear_blend_op(s, op);
        else if (kind == "surface_relief_bake") r = surface_relief_bake_op(s, op);
        else if (kind == "detail_texture_bake") r = detail_texture_bake_op(s, op);
        else if (kind == "detail_preset_apply") r = detail_preset_apply_op(s, op);
        else if (kind == "detail_copy") r = detail_copy_op(s, op);
        else if (kind == "detail_blend") r = detail_blend_op(s, op);
        else if (kind == "detail_repair_pass") r = detail_repair_pass_op(s, op);
        else { if (mutates) doc.undo.pop_back(); return fail("unknown op: " + kind); }
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_detail(r);
    }
    // v5 slice 8 — intent & planning. A failing op writes no state,
    // so its undo entry is popped here.
    if (        kind == "intent_inspect" ||
        kind == "intent_list" ||
        kind == "intent_history" ||
        kind == "intent_validate" ||
        kind == "plan_inspect" ||
        kind == "plan_next" ||
        kind == "plan_coverage" ||
        kind == "intent_check" ||
        kind == "intent_diff" ||
        kind == "intent_gate" ||
        kind == "intent_score" ||
        kind == "proportion_report" ||
        kind == "style_fingerprint" ||
        kind == "style_compare" ||
        kind == "intent_material_report" ||
        kind == "intent_part_report" ||
        kind == "intent_quality_report" ||
        kind == "intent_audit" ||
        kind == "intent_declare" ||
        kind == "intent_remove" ||
        kind == "intent_amend" ||
        kind == "plan_build" ||
        kind == "proportion_target_set" ||
        kind == "proportion_correct" ||
        kind == "style_match" ||
        kind == "style_capture" ||
        kind == "intent_repair_pass" ||
        kind == "intent_preset_apply") {
        DeclaredResult r;
        if (kind == "intent_inspect") r = intent_inspect_op(s, op);
        else if (kind == "intent_list") r = intent_list_op(s, op);
        else if (kind == "intent_history") r = intent_history_op(s, op);
        else if (kind == "intent_validate") r = intent_validate_op(s, op);
        else if (kind == "plan_inspect") r = plan_inspect_op(s, op);
        else if (kind == "plan_next") r = plan_next_op(s, op);
        else if (kind == "plan_coverage") r = plan_coverage_op(s, op);
        else if (kind == "intent_check") r = intent_check_op(s, op);
        else if (kind == "intent_diff") r = intent_diff_op(s, op);
        else if (kind == "intent_gate") r = intent_gate_op(s, op);
        else if (kind == "intent_score") r = intent_score_op(s, op);
        else if (kind == "proportion_report") r = proportion_report_op(s, op);
        else if (kind == "style_fingerprint") r = style_fingerprint_op(s, op);
        else if (kind == "style_compare") r = style_compare_op(s, op);
        else if (kind == "intent_material_report") r = intent_material_report_op(s, op);
        else if (kind == "intent_part_report") r = intent_part_report_op(s, op);
        else if (kind == "intent_quality_report") r = intent_quality_report_op(s, op);
        else if (kind == "intent_audit") r = intent_audit_op(s, op);
        else if (kind == "intent_declare") r = intent_declare_op(s, op);
        else if (kind == "intent_remove") r = intent_remove_op(s, op);
        else if (kind == "intent_amend") r = intent_amend_op(s, op);
        else if (kind == "plan_build") r = plan_build_op(s, op);
        else if (kind == "proportion_target_set") r = proportion_target_set_op(s, op);
        else if (kind == "proportion_correct") r = proportion_correct_op(s, op);
        else if (kind == "style_match") r = style_match_op(s, op);
        else if (kind == "style_capture") r = style_capture_op(s, op);
        else if (kind == "intent_repair_pass") r = intent_repair_pass_op(s, op);
        else if (kind == "intent_preset_apply") r = intent_preset_apply_op(s, op);
        else { if (mutates) doc.undo.pop_back(); return fail("unknown op: " + kind); }
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_declared(r);
    }
    // v5 slice 9 — provenance depth + collaboration merge. A
    // failing op writes no state, so its undo entry is popped here.
    if (        kind == "provenance_query" ||
        kind == "provenance_timeline" ||
        kind == "part_history" ||
        kind == "actor_report" ||
        kind == "provenance_why" ||
        kind == "provenance_chain" ||
        kind == "history_diff" ||
        kind == "scene_diff" ||
        kind == "snapshot_list" ||
        kind == "snapshot_inspect" ||
        kind == "snapshot_compare" ||
        kind == "branch_list" ||
        kind == "merge_preview" ||
        kind == "merge_history" ||
        kind == "replay_verify" ||
        kind == "audit_model" ||
        kind == "snapshot_create" ||
        kind == "snapshot_restore" ||
        kind == "snapshot_remove" ||
        kind == "snapshot_rename" ||
        kind == "branch_scene" ||
        kind == "branch_checkout" ||
        kind == "branch_delete" ||
        kind == "merge_scenes" ||
        kind == "merge_resolve" ||
        kind == "merge_abort" ||
        kind == "provenance_annotate" ||
        kind == "audit_record") {
        LineageResult r;
        if (kind == "provenance_query") r = provenance_query_op(doc, op);
        else if (kind == "provenance_timeline") r = provenance_timeline_op(doc, op);
        else if (kind == "part_history") r = part_history_op(doc, op);
        else if (kind == "actor_report") r = actor_report_op(doc, op);
        else if (kind == "provenance_why") r = provenance_why_op(doc, op);
        else if (kind == "provenance_chain") r = provenance_chain_op(doc, op);
        else if (kind == "history_diff") r = history_diff_op(doc, op);
        else if (kind == "scene_diff") r = scene_diff_op(doc, op);
        else if (kind == "snapshot_list") r = snapshot_list_op(doc, op);
        else if (kind == "snapshot_inspect") r = snapshot_inspect_op(doc, op);
        else if (kind == "snapshot_compare") r = snapshot_compare_op(doc, op);
        else if (kind == "branch_list") r = branch_list_op(doc, op);
        else if (kind == "merge_preview") r = merge_preview_op(doc, op);
        else if (kind == "merge_history") r = merge_history_op(doc, op);
        else if (kind == "replay_verify") r = replay_verify_op(doc, op);
        else if (kind == "audit_model") r = audit_model_op(doc, op);
        else if (kind == "snapshot_create") r = snapshot_create_op(doc, op);
        else if (kind == "snapshot_restore") r = snapshot_restore_op(doc, op);
        else if (kind == "snapshot_remove") r = snapshot_remove_op(doc, op);
        else if (kind == "snapshot_rename") r = snapshot_rename_op(doc, op);
        else if (kind == "branch_scene") r = branch_scene_op(doc, op);
        else if (kind == "branch_checkout") r = branch_checkout_op(doc, op);
        else if (kind == "branch_delete") r = branch_delete_op(doc, op);
        else if (kind == "merge_scenes") r = merge_scenes_op(doc, op);
        else if (kind == "merge_resolve") r = merge_resolve_op(doc, op);
        else if (kind == "merge_abort") r = merge_abort_op(doc, op);
        else if (kind == "provenance_annotate") r = provenance_annotate_op(doc, op);
        else if (kind == "audit_record") r = audit_record_op(doc, op);
        else { if (mutates) doc.undo.pop_back(); return fail("unknown op: " + kind); }
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_lineage(r);
    }
    // v5 slice 10 — verification round 2 + deformation quality.
    if (        kind == "verify_rig_deep" ||
        kind == "verify_anim_deep" ||
        kind == "verify_material_deep" ||
        kind == "verify_physics_deep" ||
        kind == "skin_weight_audit" ||
        kind == "weight_gradient_report" ||
        kind == "deform_quality_report" ||
        kind == "deform_volume_report" ||
        kind == "deform_stretch_map" ||
        kind == "deform_twist_report" ||
        kind == "deform_joint_report" ||
        kind == "pose_stress_test" ||
        kind == "deform_compare" ||
        kind == "corrective_list" ||
        kind == "deform_gate" ||
        kind == "deform_audit" ||
        kind == "skin_weight_repair" ||
        kind == "skin_weight_smooth" ||
        kind == "skin_weight_prune" ||
        kind == "skin_weight_transfer" ||
        kind == "weight_mirror" ||
        kind == "deform_correct" ||
        kind == "deform_volume_restore" ||
        kind == "deform_relax" ||
        kind == "corrective_apply" ||
        kind == "corrective_remove" ||
        kind == "pose_stress_repair" ||
        kind == "deform_repair_pass") {
        DeformResult r;
        if (kind == "verify_rig_deep") r = verify_rig_deep_op(s, op);
        else if (kind == "verify_anim_deep") r = verify_anim_deep_op(s, op);
        else if (kind == "verify_material_deep") r = verify_material_deep_op(s, op);
        else if (kind == "verify_physics_deep") r = verify_physics_deep_op(s, op);
        else if (kind == "skin_weight_audit") r = skin_weight_audit_op(s, op);
        else if (kind == "weight_gradient_report") r = weight_gradient_report_op(s, op);
        else if (kind == "deform_quality_report") r = deform_quality_report_op(s, op);
        else if (kind == "deform_volume_report") r = deform_volume_report_op(s, op);
        else if (kind == "deform_stretch_map") r = deform_stretch_map_op(s, op);
        else if (kind == "deform_twist_report") r = deform_twist_report_op(s, op);
        else if (kind == "deform_joint_report") r = deform_joint_report_op(s, op);
        else if (kind == "pose_stress_test") r = pose_stress_test_op(s, op);
        else if (kind == "deform_compare") r = deform_compare_op(s, op);
        else if (kind == "corrective_list") r = corrective_list_op(s, op);
        else if (kind == "deform_gate") r = deform_gate_op(s, op);
        else if (kind == "deform_audit") r = deform_audit_op(s, op);
        else if (kind == "skin_weight_repair") r = skin_weight_repair_op(s, op);
        else if (kind == "skin_weight_smooth") r = skin_weight_smooth_op(s, op);
        else if (kind == "skin_weight_prune") r = skin_weight_prune_op(s, op);
        else if (kind == "skin_weight_transfer") r = skin_weight_transfer_op(s, op);
        else if (kind == "weight_mirror") r = weight_mirror_op(s, op);
        else if (kind == "deform_correct") r = deform_correct_op(s, op);
        else if (kind == "deform_volume_restore") r = deform_volume_restore_op(s, op);
        else if (kind == "deform_relax") r = deform_relax_op(s, op);
        else if (kind == "corrective_apply") r = corrective_apply_op(s, op);
        else if (kind == "corrective_remove") r = corrective_remove_op(s, op);
        else if (kind == "pose_stress_repair") r = pose_stress_repair_op(s, op);
        else if (kind == "deform_repair_pass") r = deform_repair_pass_op(s, op);
        else { if (mutates) doc.undo.pop_back(); return fail("unknown op: " + kind); }
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_deform(r);
    }
    // v5 slice 11 — manufacture / CAM.
    if (        kind == "printability_report" ||
        kind == "printability_gate" ||
        kind == "overhang_report" ||
        kind == "wall_thickness_report" ||
        kind == "void_report" ||
        kind == "min_feature_report" ||
        kind == "bed_fit_report" ||
        kind == "print_orient_search" ||
        kind == "support_plan" ||
        kind == "slice_layer_report" ||
        kind == "slice_preview" ||
        kind == "bridge_report" ||
        kind == "tolerance_fit" ||
        kind == "material_estimate" ||
        kind == "print_time_estimate" ||
        kind == "print_compare" ||
        kind == "cam_audit" ||
        kind == "print_orient_apply" ||
        kind == "print_lay_flat" ||
        kind == "support_generate" ||
        kind == "support_remove" ||
        kind == "wall_thicken" ||
        kind == "tolerance_repair" ||
        kind == "print_split" ||
        kind == "print_scale_to_fit" ||
        kind == "part_nest" ||
        kind == "void_drain_hole" ||
        kind == "cam_repair_pass") {
        CamResult r;
        if (kind == "printability_report") r = printability_report_op(s, op);
        else if (kind == "printability_gate") r = printability_gate_op(s, op);
        else if (kind == "overhang_report") r = overhang_report_op(s, op);
        else if (kind == "wall_thickness_report") r = wall_thickness_report_op(s, op);
        else if (kind == "void_report") r = void_report_op(s, op);
        else if (kind == "min_feature_report") r = min_feature_report_op(s, op);
        else if (kind == "bed_fit_report") r = bed_fit_report_op(s, op);
        else if (kind == "print_orient_search") r = print_orient_search_op(s, op);
        else if (kind == "support_plan") r = support_plan_op(s, op);
        else if (kind == "slice_layer_report") r = slice_layer_report_op(s, op);
        else if (kind == "slice_preview") r = slice_preview_op(s, op);
        else if (kind == "bridge_report") r = bridge_report_op(s, op);
        else if (kind == "tolerance_fit") r = tolerance_fit_op(s, op);
        else if (kind == "material_estimate") r = material_estimate_op(s, op);
        else if (kind == "print_time_estimate") r = print_time_estimate_op(s, op);
        else if (kind == "print_compare") r = print_compare_op(s, op);
        else if (kind == "cam_audit") r = cam_audit_op(s, op);
        else if (kind == "print_orient_apply") r = print_orient_apply_op(s, op);
        else if (kind == "print_lay_flat") r = print_lay_flat_op(s, op);
        else if (kind == "support_generate") r = support_generate_op(s, op);
        else if (kind == "support_remove") r = support_remove_op(s, op);
        else if (kind == "wall_thicken") r = wall_thicken_op(s, op);
        else if (kind == "tolerance_repair") r = tolerance_repair_op(s, op);
        else if (kind == "print_split") r = print_split_op(s, op);
        else if (kind == "print_scale_to_fit") r = print_scale_to_fit_op(s, op);
        else if (kind == "part_nest") r = part_nest_op(s, op);
        else if (kind == "void_drain_hole") r = void_drain_hole_op(s, op);
        else if (kind == "cam_repair_pass") r = cam_repair_pass_op(s, op);
        else { if (mutates) doc.undo.pop_back(); return fail("unknown op: " + kind); }
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_cam(r);
    }
    // v5 slice 12 — interop verification + scene/lighting intelligence.
    if (        kind == "interop_roundtrip" ||
        kind == "interop_loss_report" ||
        kind == "engine_profile_list" ||
        kind == "engine_profile_check" ||
        kind == "scene_composition_report" ||
        kind == "focal_hierarchy_report" ||
        kind == "sight_line_report" ||
        kind == "scale_consistency_report" ||
        kind == "lighting_coverage_report" ||
        kind == "lighting_contrast_report" ||
        kind == "lighting_shadow_report" ||
        kind == "lighting_score" ||
        kind == "camera_framing_check" ||
        kind == "shot_list_check" ||
        kind == "framing_suggest" ||
        kind == "scene_audit" ||
        kind == "scene_gate" ||
        kind == "lighting_three_point" ||
        kind == "lighting_design_pass" ||
        kind == "lighting_balance" ||
        kind == "lighting_rig_remove" ||
        kind == "camera_frame_subject" ||
        kind == "shot_list_apply" ||
        kind == "composition_arrange" ||
        kind == "focal_emphasize" ||
        kind == "interop_prepare" ||
        kind == "interop_bake_detail" ||
        kind == "scene_repair_pass") {
        StageResult r;
        if (kind == "interop_roundtrip") r = interop_roundtrip_op(s, op);
        else if (kind == "interop_loss_report") r = interop_loss_report_op(s, op);
        else if (kind == "engine_profile_list") r = engine_profile_list_op(s, op);
        else if (kind == "engine_profile_check") r = engine_profile_check_op(s, op);
        else if (kind == "scene_composition_report") r = scene_composition_report_op(s, op);
        else if (kind == "focal_hierarchy_report") r = focal_hierarchy_report_op(s, op);
        else if (kind == "sight_line_report") r = sight_line_report_op(s, op);
        else if (kind == "scale_consistency_report") r = scale_consistency_report_op(s, op);
        else if (kind == "lighting_coverage_report") r = lighting_coverage_report_op(s, op);
        else if (kind == "lighting_contrast_report") r = lighting_contrast_report_op(s, op);
        else if (kind == "lighting_shadow_report") r = lighting_shadow_report_op(s, op);
        else if (kind == "lighting_score") r = lighting_score_op(s, op);
        else if (kind == "camera_framing_check") r = camera_framing_check_op(s, op);
        else if (kind == "shot_list_check") r = shot_list_check_op(s, op);
        else if (kind == "framing_suggest") r = framing_suggest_op(s, op);
        else if (kind == "scene_audit") r = scene_audit_op(s, op);
        else if (kind == "scene_gate") r = scene_gate_op(s, op);
        else if (kind == "lighting_three_point") r = lighting_three_point_op(s, op);
        else if (kind == "lighting_design_pass") r = lighting_design_pass_op(s, op);
        else if (kind == "lighting_balance") r = lighting_balance_op(s, op);
        else if (kind == "lighting_rig_remove") r = lighting_rig_remove_op(s, op);
        else if (kind == "camera_frame_subject") r = camera_frame_subject_op(s, op);
        else if (kind == "shot_list_apply") r = shot_list_apply_op(s, op);
        else if (kind == "composition_arrange") r = composition_arrange_op(s, op);
        else if (kind == "focal_emphasize") r = focal_emphasize_op(s, op);
        else if (kind == "interop_prepare") r = interop_prepare_op(s, op);
        else if (kind == "interop_bake_detail") r = interop_bake_detail_op(s, op);
        else if (kind == "scene_repair_pass") r = scene_repair_pass_op(s, op);
        else { if (mutates) doc.undo.pop_back(); return fail("unknown op: " + kind); }
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_stage(r);
    }
    // v5 slice 3 — agent protocol depth + per-domain verification
    // triads. A failing op that applied nothing pops its undo
    // entry; txn_apply/work_run failures after partial application
    // keep it, because state really changed (data.mutated says so).
    if (kind.rfind("session_", 0) == 0 || kind.rfind("txn_", 0) == 0 ||
        kind.rfind("idem_", 0) == 0 || kind == "cap_negotiate" ||
        kind.rfind("work_", 0) == 0 || kind == "presence_heartbeat" ||
        kind == "touch_conflicts" ||
        kind.rfind("verify_rig_", 0) == 0 ||
        kind.rfind("verify_anim_", 0) == 0 ||
        kind.rfind("verify_material_", 0) == 0 ||
        kind.rfind("verify_physics_", 0) == 0 ||
        kind.rfind("verify_seq_", 0) == 0) {
        AgentResult r;
        if (kind == "session_handoff") r = session_handoff_op(doc, op);
        else if (kind == "session_resume") r = session_resume_op(doc, op);
        else if (kind == "session_digest") r = session_digest_op(doc, op);
        else if (kind == "txn_begin") r = txn_begin_op(doc, op);
        else if (kind == "txn_apply") r = txn_apply_op(doc, op);
        else if (kind == "txn_commit") r = txn_commit_op(doc, op);
        else if (kind == "txn_rollback") r = txn_rollback_op(doc, op);
        else if (kind == "txn_status") r = txn_status_op(doc, op);
        else if (kind == "idem_apply") r = idem_apply_op(doc, op);
        else if (kind == "idem_receipt") r = idem_receipt_op(doc, op);
        else if (kind == "cap_negotiate") r = cap_negotiate_op(doc, op);
        else if (kind == "work_submit") r = work_submit_op(doc, op);
        else if (kind == "work_run") r = work_run_op(doc, op);
        else if (kind == "work_status") r = work_status_op(doc, op);
        else if (kind == "presence_heartbeat") r = presence_heartbeat_op(doc, op);
        else if (kind == "touch_conflicts") r = touch_conflicts_op(doc, op);
        else if (kind == "verify_rig_check") r = verify_rig_check_op(doc, op);
        else if (kind == "verify_rig_gate") r = verify_rig_gate_op(doc, op);
        else if (kind == "verify_rig_repair") r = verify_rig_repair_op(doc, op);
        else if (kind == "verify_anim_check") r = verify_anim_check_op(doc, op);
        else if (kind == "verify_anim_gate") r = verify_anim_gate_op(doc, op);
        else if (kind == "verify_anim_repair") r = verify_anim_repair_op(doc, op);
        else if (kind == "verify_material_check") r = verify_material_check_op(doc, op);
        else if (kind == "verify_material_gate") r = verify_material_gate_op(doc, op);
        else if (kind == "verify_material_repair") r = verify_material_repair_op(doc, op);
        else if (kind == "verify_physics_check") r = verify_physics_check_op(doc, op);
        else if (kind == "verify_physics_gate") r = verify_physics_gate_op(doc, op);
        else if (kind == "verify_physics_repair") r = verify_physics_repair_op(doc, op);
        else if (kind == "verify_seq_check") r = verify_seq_check_op(doc, op);
        else if (kind == "verify_seq_gate") r = verify_seq_gate_op(doc, op);
        else if (kind == "verify_seq_repair") r = verify_seq_repair_op(doc, op);
        else { if (mutates) doc.undo.pop_back(); return fail("unknown op: " + kind); }
        if (!r.ok && mutates && !r.data.value("mutated", false))
            doc.undo.pop_back();
        return from_agent(r);
    }

    // P13 slice 3 — Family C provenance and determinism (v3.0). The
    // journal-reading ops take doc.journal; the storing ops take the
    // scene and write Scene::provenance. A storing op that fails
    // writes no state, so its undo entry is popped here instead of
    // leaving a no-op undo step behind.
    if (kind == "prov_seed" || kind == "prov_recipe" || kind == "prov_replay" ||
        kind == "prov_stamp" || kind == "prov_environment" || kind == "prov_rng_isolation" ||
        kind == "prov_determinism_check" || kind == "prov_cross_machine" ||
        kind == "prov_vertex_lineage" || kind == "prov_scene_graph_lineage" ||
        kind == "prov_change_journal" || kind == "prov_rebuild_verify" ||
        kind == "prov_tamper_detect" || kind == "prov_lineage_through_edit" ||
        kind == "prov_semantic_diff" || kind == "prov_intent_diff" ||
        kind == "prov_braid_commit" || kind == "prov_recipe_portable" ||
        kind == "prov_recipe_minimize" || kind == "prov_honest_origin") {
        ProvResult r;
        if (kind == "prov_seed") r = prov_seed_op(s, op);
        else if (kind == "prov_recipe") r = prov_recipe_op(s, op, doc.journal);
        else if (kind == "prov_replay") r = prov_replay_op(s, op, doc.journal);
        else if (kind == "prov_stamp") r = prov_stamp_op(s, op);
        else if (kind == "prov_environment") r = prov_environment_op(op);
        else if (kind == "prov_rng_isolation") r = prov_rng_isolation_op(s, op);
        else if (kind == "prov_determinism_check") r = prov_determinism_check_op(s, op, doc.journal);
        else if (kind == "prov_cross_machine") r = prov_cross_machine_op(s, op, doc.journal);
        else if (kind == "prov_vertex_lineage") r = prov_vertex_lineage_op(doc.journal);
        else if (kind == "prov_scene_graph_lineage")
            r = prov_scene_graph_lineage_op(s, doc.journal);
        else if (kind == "prov_change_journal") r = prov_change_journal_op(s, op, doc.journal);
        else if (kind == "prov_rebuild_verify") r = prov_rebuild_verify_op(s, op, doc.journal);
        else if (kind == "prov_tamper_detect") r = prov_tamper_detect_op(s, op, doc.journal);
        else if (kind == "prov_lineage_through_edit")
            r = prov_lineage_through_edit_op(s, op, doc.journal);
        else if (kind == "prov_semantic_diff") r = prov_semantic_diff_op(s, op, doc.journal);
        else if (kind == "prov_intent_diff") r = prov_intent_diff_op(s, op, doc.journal);
        else if (kind == "prov_braid_commit") r = prov_braid_commit_op(s, op, doc.journal);
        else if (kind == "prov_recipe_portable") r = prov_recipe_portable_op(doc.journal);
        else if (kind == "prov_recipe_minimize") r = prov_recipe_minimize_op(doc.journal);
        else r = prov_honest_origin_op(s, op, doc.journal);
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_prov(r);
    }

    // P13 slice 4 — Family D agent protocol (v3.0). The
    // journal-reading ops take doc.journal; the storing ops take the
    // scene or document and write Scene::protocol. A storing op that
    // fails writes no state, so its undo entry is popped here; an op
    // that succeeds but changed nothing (a duplicate idempotency key,
    // an empty transaction) reports mutated=false in its data, and
    // its undo entry is popped too, so the tick does not advance.
    if (kind == "proto_schema" || kind == "proto_capabilities" || kind == "proto_gap" ||
        kind == "proto_transaction" || kind == "proto_dry_run" || kind == "proto_idempotency" ||
        kind == "proto_preconditions" || kind == "proto_postconditions" ||
        kind == "proto_invariants" || kind == "proto_readonly" || kind == "proto_fork" ||
        kind == "proto_lock" || kind == "proto_lease" || kind == "proto_cost_estimate" ||
        kind == "proto_budget_plan" || kind == "proto_constraint_solve" ||
        kind == "proto_parallel_partition" || kind == "proto_partial_failure" ||
        kind == "proto_checkpoint" || kind == "proto_job" || kind == "proto_stream" ||
        kind == "proto_dep_resolve" || kind == "proto_error_taxonomy" ||
        kind == "proto_self_describing_error" || kind == "proto_status" ||
        kind == "proto_namespace" || kind == "proto_receipt" || kind == "proto_plan_apply" ||
        kind == "proto_cost_benefit" || kind == "proto_opset_version") {
        ProtoResult r;
        if (kind == "proto_schema") r = proto_schema_op(op);
        else if (kind == "proto_capabilities") r = proto_capabilities_op(op);
        else if (kind == "proto_gap") r = proto_gap_op(op);
        else if (kind == "proto_transaction") r = proto_transaction_op(doc, op);
        else if (kind == "proto_dry_run") r = proto_dry_run_op(doc, op);
        else if (kind == "proto_idempotency") r = proto_idempotency_op(doc, op);
        else if (kind == "proto_preconditions") r = proto_preconditions_op(s, op);
        else if (kind == "proto_postconditions") r = proto_postconditions_op(doc, op);
        else if (kind == "proto_invariants") r = proto_invariants_op(s, op);
        else if (kind == "proto_readonly") r = proto_readonly_op(s, op);
        else if (kind == "proto_fork") r = proto_fork_op(doc, op);
        else if (kind == "proto_lock") r = proto_lock_op(s, op);
        else if (kind == "proto_lease") r = proto_lease_op(s, op);
        else if (kind == "proto_cost_estimate") r = proto_cost_estimate_op(s, op);
        else if (kind == "proto_budget_plan") r = proto_budget_plan_op(doc, op);
        else if (kind == "proto_constraint_solve") r = proto_constraint_solve_op(doc, op);
        else if (kind == "proto_parallel_partition") r = proto_parallel_partition_op(op);
        else if (kind == "proto_partial_failure") r = proto_partial_failure_op(doc, op);
        else if (kind == "proto_checkpoint") r = proto_checkpoint_op(doc, op);
        else if (kind == "proto_job") r = proto_job_op(doc, op);
        else if (kind == "proto_stream") r = proto_stream_op(s, doc.journal, op);
        else if (kind == "proto_dep_resolve") r = proto_dep_resolve_op(doc, op);
        else if (kind == "proto_error_taxonomy") r = proto_error_taxonomy_op(op);
        else if (kind == "proto_self_describing_error") r = proto_self_describing_error_op(op);
        else if (kind == "proto_status") r = proto_status_op(doc, op);
        else if (kind == "proto_namespace") r = proto_namespace_op(s, op);
        else if (kind == "proto_receipt") r = proto_receipt_op(s, doc.journal, op);
        else if (kind == "proto_plan_apply") r = proto_plan_apply_op(doc, op);
        else if (kind == "proto_cost_benefit") r = proto_cost_benefit_op(s, op);
        else r = proto_opset_version_op(op);
        if ((!r.ok || !r.data.value("mutated", true)) && mutates) doc.undo.pop_back();
        return from_proto(r);
    }

    // P13 slice 5 — Family E generation strategy. One GenResult per
    // op; the same "failed or unmutated storing op pops its undo
    // entry" rule as Family C/D.
    if (kind == "gen_seed_search" || kind == "gen_population" || kind == "gen_novelty" ||
        kind == "gen_quarantine" || kind == "gen_budget_first" || kind == "gen_family" ||
        kind == "gen_style_transfer" || kind == "gen_set_coherence" || kind == "gen_diversity" ||
        kind == "gen_coverage" || kind == "gen_gap_drive" || kind == "gen_cluster_prompts" ||
        kind == "gen_retry_strategy" || kind == "gen_learn_prompt" ||
        kind == "gen_category_templates" || kind == "gen_negative_prompt" ||
        kind == "gen_weight_schedule" || kind == "gen_curriculum" || kind == "gen_reference_lock" ||
        kind == "gen_batch_scoring") {
        GenResult r;
        if (kind == "gen_seed_search") r = gen_seed_search_op(doc, op);
        else if (kind == "gen_population") r = gen_population_op(doc, op);
        else if (kind == "gen_novelty") r = gen_novelty_op(s, op);
        else if (kind == "gen_quarantine") r = gen_quarantine_op(doc, op);
        else if (kind == "gen_budget_first") r = gen_budget_first_op(doc, op);
        else if (kind == "gen_family") r = gen_family_op(doc, op);
        else if (kind == "gen_style_transfer") r = gen_style_transfer_op(s, op);
        else if (kind == "gen_set_coherence") r = gen_set_coherence_op(s, op);
        else if (kind == "gen_diversity") r = gen_diversity_op(doc, op);
        else if (kind == "gen_coverage") r = gen_coverage_op(s, op);
        else if (kind == "gen_gap_drive") r = gen_gap_drive_op(doc, op);
        else if (kind == "gen_cluster_prompts") r = gen_cluster_prompts_op(op);
        else if (kind == "gen_retry_strategy") r = gen_retry_strategy_op(s, op);
        else if (kind == "gen_learn_prompt") r = gen_learn_prompt_op(s, op);
        else if (kind == "gen_category_templates") r = gen_category_templates_op(s, op);
        else if (kind == "gen_negative_prompt") r = gen_negative_prompt_op(s, op);
        else if (kind == "gen_weight_schedule") r = gen_weight_schedule_op(s, op);
        else if (kind == "gen_curriculum") r = gen_curriculum_op(s, op);
        else if (kind == "gen_reference_lock") r = gen_reference_lock_op(s, op);
        else r = gen_batch_scoring_op(s, op);
        if ((!r.ok || !r.data.value("mutated", true)) && mutates) doc.undo.pop_back();
        return from_gen(r);
    }

    // P13 slice 6 — Family F verification as a service. One
    // GateResult per op; all gate ops are read-only, so no undo
    // entry is ever pushed for them.
    if (kind == "gate_validate" || kind == "gate_budget" || kind == "gate_report" ||
        kind == "gate_preflight" || kind == "gate_import_sim" ||
        kind == "gate_perf_predict" || kind == "gate_texture_budget" ||
        kind == "gate_shader_variants" || kind == "gate_lod_chain" ||
        kind == "gate_collision_proxy" || kind == "gate_material_count" ||
        kind == "gate_uv_overlap" || kind == "gate_texel_density" ||
        kind == "gate_normal_strength" || kind == "gate_nonmanifold" ||
        kind == "gate_degenerate" || kind == "gate_scale_consistency" ||
        kind == "gate_naming" || kind == "gate_interpenetration" ||
        kind == "gate_fixable") {
        GateResult r;
        if (kind == "gate_validate") r = gate_validate_op(s, op);
        else if (kind == "gate_budget") r = gate_budget_op(s, op);
        else if (kind == "gate_report") r = gate_report_op(s, op);
        else if (kind == "gate_preflight") r = gate_preflight_op(s, op);
        else if (kind == "gate_import_sim") r = gate_import_sim_op(s, op);
        else if (kind == "gate_perf_predict") r = gate_perf_predict_op(s, op);
        else if (kind == "gate_texture_budget") r = gate_texture_budget_op(s, op);
        else if (kind == "gate_shader_variants") r = gate_shader_variants_op(s, op);
        else if (kind == "gate_lod_chain") r = gate_lod_chain_op(s, op);
        else if (kind == "gate_collision_proxy") r = gate_collision_proxy_op(s, op);
        else if (kind == "gate_material_count") r = gate_material_count_op(s, op);
        else if (kind == "gate_uv_overlap") r = gate_uv_overlap_op(s, op);
        else if (kind == "gate_texel_density") r = gate_texel_density_op(s, op);
        else if (kind == "gate_normal_strength") r = gate_normal_strength_op(s, op);
        else if (kind == "gate_nonmanifold") r = gate_nonmanifold_op(s, op);
        else if (kind == "gate_degenerate") r = gate_degenerate_op(s, op);
        else if (kind == "gate_scale_consistency") r = gate_scale_consistency_op(s, op);
        else if (kind == "gate_naming") r = gate_naming_op(s, op);
        else if (kind == "gate_interpenetration") r = gate_interpenetration_op(s, op);
        else r = gate_fixable_op(s, op);
        return from_gate(r);
    }

    // P13 slice 7 — Family G geometry intelligence. One GeoResult
    // per op; the seven repairing ops mutate and push undo, the
    // thirteen measuring ops are read-only.
    if (kind == "geo_explain" || kind == "geo_defect_survey" ||
        kind == "geo_mesh_diff" || kind == "geo_canonicalize" ||
        kind == "geo_curvature_budget" || kind == "geo_poly_attribution" ||
        kind == "geo_cost_per_pixel" || kind == "geo_silhouette_decimate" ||
        kind == "geo_lod_autorepair" || kind == "geo_symmetry_detect" ||
        kind == "geo_symmetry_repair" || kind == "geo_anomaly" ||
        kind == "geo_health_score" || kind == "geo_budget_allocate" ||
        kind == "geo_detail_allocate" || kind == "geo_engine_breakage" ||
        kind == "geo_pack_feedback" || kind == "geo_rig_from_image" ||
        kind == "geo_retopo_agent" || kind == "geo_complexity_map") {
        GeoResult r;
        if (kind == "geo_explain") r = geo_explain_op(s, op);
        else if (kind == "geo_defect_survey") r = geo_defect_survey_op(s, op);
        else if (kind == "geo_mesh_diff") r = geo_mesh_diff_op(s, op);
        else if (kind == "geo_canonicalize") r = geo_canonicalize_op(s, op);
        else if (kind == "geo_curvature_budget") r = geo_curvature_budget_op(s, op);
        else if (kind == "geo_poly_attribution") r = geo_poly_attribution_op(s, op);
        else if (kind == "geo_cost_per_pixel") r = geo_cost_per_pixel_op(s, op);
        else if (kind == "geo_silhouette_decimate") r = geo_silhouette_decimate_op(s, op);
        else if (kind == "geo_lod_autorepair") r = geo_lod_autorepair_op(s, op);
        else if (kind == "geo_symmetry_detect") r = geo_symmetry_detect_op(s, op);
        else if (kind == "geo_symmetry_repair") r = geo_symmetry_repair_op(s, op);
        else if (kind == "geo_anomaly") r = geo_anomaly_op(s, op);
        else if (kind == "geo_health_score") r = geo_health_score_op(s, op);
        else if (kind == "geo_budget_allocate") r = geo_budget_allocate_op(s, op);
        else if (kind == "geo_detail_allocate") r = geo_detail_allocate_op(s, op);
        else if (kind == "geo_engine_breakage") r = geo_engine_breakage_op(s, op);
        else if (kind == "geo_pack_feedback") r = geo_pack_feedback_op(s, op);
        else if (kind == "geo_rig_from_image") r = geo_rig_from_image_op(s, op);
        else if (kind == "geo_retopo_agent") r = geo_retopo_agent_op(s, op);
        else r = geo_complexity_map_op(s, op);
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_geo(r);
    }

    // P13 slice 8 — Family H cross-engine interop. One InteropResult
    // per op; the five scene-changing ops (unit_normalize,
    // retarget_foot, axis_convert, bake_transforms, fbx_read) and the
    // read actions of step/usd/alembic/stl/ply mutate and push undo,
    // the rest are read-only (file writes touch no scene state).
    if (kind == "interop_intent_preserving" || kind == "interop_lossy_predict" ||
        kind == "interop_auto_format" || kind == "interop_multi_target" ||
        kind == "interop_roundtrip_gate" || kind == "interop_extension_aware" ||
        kind == "interop_unit_normalize" || kind == "interop_material_intent" ||
        kind == "interop_rig_map_infer" || kind == "interop_retarget_foot" ||
        kind == "interop_axis_convert" || kind == "interop_bake_transforms" ||
        kind == "interop_fbx_write" || kind == "interop_fbx_read" ||
        kind == "interop_step" || kind == "interop_usd" || kind == "interop_alembic" ||
        kind == "interop_stl" || kind == "interop_ply" ||
        kind == "interop_compat_report") {
        InteropResult r;
        if (kind == "interop_intent_preserving") r = interop_intent_preserving_op(s, op);
        else if (kind == "interop_lossy_predict") r = interop_lossy_predict_op(s, op);
        else if (kind == "interop_auto_format") r = interop_auto_format_op(s, op);
        else if (kind == "interop_multi_target") r = interop_multi_target_op(s, op);
        else if (kind == "interop_roundtrip_gate") r = interop_roundtrip_gate_op(s, op);
        else if (kind == "interop_extension_aware") r = interop_extension_aware_op(s, op);
        else if (kind == "interop_unit_normalize") r = interop_unit_normalize_op(s, op);
        else if (kind == "interop_material_intent") r = interop_material_intent_op(s, op);
        else if (kind == "interop_rig_map_infer") r = interop_rig_map_infer_op(s, op);
        else if (kind == "interop_retarget_foot") r = interop_retarget_foot_op(s, op);
        else if (kind == "interop_axis_convert") r = interop_axis_convert_op(s, op);
        else if (kind == "interop_bake_transforms") r = interop_bake_transforms_op(s, op);
        else if (kind == "interop_fbx_write") r = interop_fbx_write_op(s, op);
        else if (kind == "interop_fbx_read") r = interop_fbx_read_op(s, op);
        else if (kind == "interop_step") r = interop_step_op(s, op);
        else if (kind == "interop_usd") r = interop_usd_op(s, op);
        else if (kind == "interop_alembic") r = interop_alembic_op(s, op);
        else if (kind == "interop_stl") r = interop_stl_op(s, op);
        else if (kind == "interop_ply") r = interop_ply_op(s, op);
        else r = interop_compat_report_op(s, op);
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_interop(r);
    }

    // P13 slice 9 — Family I rigging and animation intelligence. One
    // RigiResult per op; the thirteen mutating ops push undo, the three
    // read-only ops (map_infer, validate, solve_report) do not, and
    // foot_slide / pole_vector mutate only with "apply": true.
    if (kind == "rig_from_proportions" || kind == "rig_family" ||
        kind == "rig_digitigrade" || kind == "rig_facial" ||
        kind == "rig_control_rig" || kind == "rig_map_infer" ||
        kind == "rig_retarget" || kind == "rig_foot_slide" ||
        kind == "rig_ground_align" || kind == "rig_pole_vector" ||
        kind == "rig_fk_ik_blend" || kind == "rig_weight_norm" ||
        kind == "rig_mocap_import" || kind == "rig_motion_blend" ||
        kind == "rig_procedural_gait" || kind == "rig_motion_plan" ||
        kind == "rig_validate" || kind == "rig_solve_report") {
        RigiResult r;
        if (kind == "rig_from_proportions") r = rig_from_proportions_op(s, op);
        else if (kind == "rig_family") r = rig_family_op(s, op);
        else if (kind == "rig_digitigrade") r = rig_digitigrade_op(s, op);
        else if (kind == "rig_facial") r = rig_facial_op(s, op);
        else if (kind == "rig_control_rig") r = rig_control_rig_op(s, op);
        else if (kind == "rig_map_infer") r = rig_map_infer_op(s, op);
        else if (kind == "rig_retarget") r = rig_retarget_op(s, op);
        else if (kind == "rig_foot_slide") r = rig_foot_slide_op(s, op);
        else if (kind == "rig_ground_align") r = rig_ground_align_op(s, op);
        else if (kind == "rig_pole_vector") r = rig_pole_vector_op(s, op);
        else if (kind == "rig_fk_ik_blend") r = rig_fk_ik_blend_op(s, op);
        else if (kind == "rig_weight_norm") r = rig_weight_norm_op(s, op);
        else if (kind == "rig_mocap_import") r = rig_mocap_import_op(s, op);
        else if (kind == "rig_motion_blend") r = rig_motion_blend_op(s, op);
        else if (kind == "rig_procedural_gait") r = rig_procedural_gait_op(s, op);
        else if (kind == "rig_motion_plan") r = rig_motion_plan_op(s, op);
        else if (kind == "rig_validate") r = rig_validate_op(s, op);
        else r = rig_solve_report_op(s, op);
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_rigi(r);
    }

    // P13 slice 10 — Family J mem20 substrate integration. One
    // MemResult per op; the Document-taking ops (skill run/capture,
    // crew fan-out, cross-tool chains, recipe share, request queue)
    // get the whole Document because they read the journal or apply
    // inner ops, the rest work on the Scene.
    if (kind == "mem_toolchest" || kind == "mem_catalog" || kind == "mem_braid" ||
        kind == "mem_skill_capture" || kind == "mem_crew_fanout" || kind == "mem_task_split" ||
        kind == "mem_cross_tool" || kind == "mem_fallback_label" ||
        kind == "mem_roadmap_report" || kind == "mem_confidence_handoff" ||
        kind == "mem_capability_advertise" || kind == "mem_failure_log" ||
        kind == "mem_recipe_share" || kind == "mem_dedup" || kind == "mem_request_queue" ||
        kind == "mem_request_protocol" || kind == "mem_quota" || kind == "mem_lifecycle" ||
        kind == "mem_release_bundle" || kind == "mem_trump") {
        MemResult r;
        if (kind == "mem_toolchest") r = mem_toolchest_op(s, op);
        else if (kind == "mem_catalog") r = mem_catalog_op(s, op);
        else if (kind == "mem_braid") r = mem_braid_op(s, op);
        else if (kind == "mem_skill_capture") r = mem_skill_capture_op(doc, op);
        else if (kind == "mem_crew_fanout") r = mem_crew_fanout_op(doc, op);
        else if (kind == "mem_task_split") r = mem_task_split_op(s, op);
        else if (kind == "mem_cross_tool") r = mem_cross_tool_op(doc, op);
        else if (kind == "mem_fallback_label") r = mem_fallback_label_op(s, op);
        else if (kind == "mem_roadmap_report") r = mem_roadmap_report_op(s, op);
        else if (kind == "mem_confidence_handoff") r = mem_confidence_handoff_op(s, op);
        else if (kind == "mem_capability_advertise") r = mem_capability_advertise_op(s, op);
        else if (kind == "mem_failure_log") r = mem_failure_log_op(s, op);
        else if (kind == "mem_recipe_share") r = mem_recipe_share_op(doc, op);
        else if (kind == "mem_dedup") r = mem_dedup_op(s, op);
        else if (kind == "mem_request_queue") r = mem_request_queue_op(doc, op);
        else if (kind == "mem_request_protocol") r = mem_request_protocol_op(s, op);
        else if (kind == "mem_quota") r = mem_quota_op(s, op);
        else if (kind == "mem_lifecycle") r = mem_lifecycle_op(s, op);
        else if (kind == "mem_release_bundle") r = mem_release_bundle_op(s, op);
        else r = mem_trump_op(s, op);
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_mem(r);
    }

    // P13 slice 11 — Family K MSPaint floor. One UxResult per op;
    // the Document-taking ops (plain_errors try, prompt_to_asset,
    // explain_undo, plain_diff) get the whole Document because they
    // run ops on a scratch copy, apply a plan, or read the undo
    // stack; the rest work on the Scene.
    if (kind == "ux_single_canvas" || kind == "ux_plain_errors" ||
        kind == "ux_prompt_to_asset" || kind == "ux_nl_select" ||
        kind == "ux_progressive" || kind == "ux_assumption_prompt" ||
        kind == "ux_explain_undo" || kind == "ux_canvas_markers" ||
        kind == "ux_plain_diff" || kind == "ux_plain_confidence") {
        UxResult r;
        if (kind == "ux_single_canvas") r = ux_single_canvas_op(s, op);
        else if (kind == "ux_plain_errors") r = ux_plain_errors_op(doc, op);
        else if (kind == "ux_prompt_to_asset") r = ux_prompt_to_asset_op(doc, op);
        else if (kind == "ux_nl_select") r = ux_nl_select_op(s, op);
        else if (kind == "ux_progressive") r = ux_progressive_op(s, op);
        else if (kind == "ux_assumption_prompt") r = ux_assumption_prompt_op(s, op);
        else if (kind == "ux_explain_undo") r = ux_explain_undo_op(doc, op);
        else if (kind == "ux_canvas_markers") r = ux_canvas_markers_op(s, op);
        else if (kind == "ux_plain_diff") r = ux_plain_diff_op(doc, op);
        else r = ux_plain_confidence_op(s, op);
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_ux(r);
    }

    // P13 slice 12 — Family L generative pipeline layer. One
    // GenPipeResult per op; the Document-taking ops (worker
    // dispatch, pipeline graph, cross-host replay, video to 4D)
    // get the whole Document because they apply inner ops, run
    // stages, or add meshes; the rest work on the Scene.
    if (kind == "gen_provider_registry" || kind == "gen_hardware_preflight" ||
        kind == "gen_licence_gate" || kind == "gen_checkout_provenance" ||
        kind == "gen_revision_pin" || kind == "gen_worker_dispatch" ||
        kind == "gen_capability_route" || kind == "gen_cost_estimate" ||
        kind == "gen_weight_prefetch" || kind == "gen_pipeline_graph" ||
        kind == "gen_stage_lineage" || kind == "gen_cross_modal_verify" ||
        kind == "gen_degradation_report" || kind == "gen_fallback_chain" ||
        kind == "gen_plan_dryrun" || kind == "gen_gpu_budget" ||
        kind == "gen_batch_shard" || kind == "gen_quarantine_class" ||
        kind == "gen_cross_host_replay" || kind == "gen_weight_verify" ||
        kind == "gen_latent_roundtrip" || kind == "gen_seed_derive" ||
        kind == "gen_negative_report" || kind == "gen_multiview_consistency" ||
        kind == "gen_camera_path" || kind == "gen_gp_buffer" ||
        kind == "gen_novelview_video" || kind == "gen_interp_validate" ||
        kind == "gen_video_to_4d" || kind == "gen_unified_raster" ||
        kind == "gen_keyframe_sheet" || kind == "gen_video_gate" ||
        kind == "gen_av_sync_verify" || kind == "gen_temporal_score" ||
        kind == "gen_flicker_detect" || kind == "gen_geometry_video_roundtrip" ||
        kind == "gen_prompt_route" || kind == "gen_auto_escalate" ||
        kind == "gen_confidence_propagate" || kind == "gen_prompt_cache" ||
        kind == "gen_review_report" || kind == "gen_stage_contract" ||
        kind == "gen_repro_bundle" || kind == "gen_neural_status" ||
        kind == "gen_neural_generate") {
        GenPipeResult r;
        if (kind == "gen_provider_registry") r = gen_provider_registry_op(s, op);
        else if (kind == "gen_hardware_preflight") r = gen_hardware_preflight_op(s, op);
        else if (kind == "gen_licence_gate") r = gen_licence_gate_op(s, op);
        else if (kind == "gen_checkout_provenance") r = gen_checkout_provenance_op(s, op);
        else if (kind == "gen_revision_pin") r = gen_revision_pin_op(s, op);
        else if (kind == "gen_worker_dispatch") r = gen_worker_dispatch_op(doc, op);
        else if (kind == "gen_capability_route") r = gen_capability_route_op(s, op);
        else if (kind == "gen_cost_estimate") r = gen_cost_estimate_op(s, op);
        else if (kind == "gen_weight_prefetch") r = gen_weight_prefetch_op(s, op);
        else if (kind == "gen_pipeline_graph") r = gen_pipeline_graph_op(doc, op);
        else if (kind == "gen_stage_lineage") r = gen_stage_lineage_op(s, op);
        else if (kind == "gen_cross_modal_verify") r = gen_cross_modal_verify_op(s, op);
        else if (kind == "gen_degradation_report") r = gen_degradation_report_op(s, op);
        else if (kind == "gen_fallback_chain") r = gen_fallback_chain_op(s, op);
        else if (kind == "gen_plan_dryrun") r = gen_plan_dryrun_op(s, op);
        else if (kind == "gen_gpu_budget") r = gen_gpu_budget_op(s, op);
        else if (kind == "gen_batch_shard") r = gen_batch_shard_op(s, op);
        else if (kind == "gen_quarantine_class") r = gen_quarantine_class_op(s, op);
        else if (kind == "gen_cross_host_replay") r = gen_cross_host_replay_op(doc, op);
        else if (kind == "gen_weight_verify") r = gen_weight_verify_op(s, op);
        else if (kind == "gen_latent_roundtrip") r = gen_latent_roundtrip_op(s, op);
        else if (kind == "gen_seed_derive") r = gen_seed_derive_op(s, op);
        else if (kind == "gen_negative_report") r = gen_negative_report_op(s, op);
        else if (kind == "gen_multiview_consistency") r = gen_multiview_consistency_op(s, op);
        else if (kind == "gen_camera_path") r = gen_camera_path_op(s, op);
        else if (kind == "gen_gp_buffer") r = gen_gp_buffer_op(s, op);
        else if (kind == "gen_novelview_video") r = gen_novelview_video_op(s, op);
        else if (kind == "gen_interp_validate") r = gen_interp_validate_op(s, op);
        else if (kind == "gen_video_to_4d") r = gen_video_to_4d_op(doc, op);
        else if (kind == "gen_unified_raster") r = gen_unified_raster_op(s, op);
        else if (kind == "gen_keyframe_sheet") r = gen_keyframe_sheet_op(s, op);
        else if (kind == "gen_video_gate") r = gen_video_gate_op(s, op);
        else if (kind == "gen_av_sync_verify") r = gen_av_sync_verify_op(s, op);
        else if (kind == "gen_temporal_score") r = gen_temporal_score_op(s, op);
        else if (kind == "gen_flicker_detect") r = gen_flicker_detect_op(s, op);
        else if (kind == "gen_geometry_video_roundtrip") r = gen_geometry_video_roundtrip_op(s, op);
        else if (kind == "gen_prompt_route") r = gen_prompt_route_op(s, op);
        else if (kind == "gen_auto_escalate") r = gen_auto_escalate_op(s, op);
        else if (kind == "gen_confidence_propagate") r = gen_confidence_propagate_op(s, op);
        else if (kind == "gen_prompt_cache") r = gen_prompt_cache_op(s, op);
        else if (kind == "gen_review_report") r = gen_review_report_op(s, op);
        else if (kind == "gen_stage_contract") r = gen_stage_contract_op(s, op);
        else if (kind == "gen_neural_status") r = gen_neural_status_op(s, op);
        else if (kind == "gen_neural_generate") r = gen_neural_generate_op(s, op);
        else r = gen_repro_bundle_op(s, op);
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_genpipe(r);
    }

    // P17 slice 1 — the brief-to-catalogue factory loop. One
    // FactoryResult per op; the Document-taking ops get the whole
    // Document because they apply inner ops through the dispatcher.
    // P17 slice 2 adds factory_retry, factory_gametest,
    // factory_batch and factory_shot.
    if (kind == "factory_submit" || kind == "factory_queue" || kind == "factory_run" ||
        kind == "factory_status" || kind == "factory_ground" || kind == "factory_video" ||
        kind == "factory_neural" || kind == "factory_cost" || kind == "factory_cancel" ||
        kind == "factory_report" || kind == "factory_retry" || kind == "factory_gametest" ||
        kind == "factory_batch" || kind == "factory_shot") {
        FactoryResult r;
        if (kind == "factory_submit") r = factory_submit_op(doc, op);
        else if (kind == "factory_queue") r = factory_queue_op(s, op);
        else if (kind == "factory_run") r = factory_run_op(doc, op);
        else if (kind == "factory_status") r = factory_status_op(s, op);
        else if (kind == "factory_ground") r = factory_ground_op(s, op);
        else if (kind == "factory_video") r = factory_video_op(doc, op);
        else if (kind == "factory_neural") r = factory_neural_op(doc, op);
        else if (kind == "factory_cost") r = factory_cost_op(s, op);
        else if (kind == "factory_cancel") r = factory_cancel_op(s, op);
        else if (kind == "factory_retry") r = factory_retry_op(doc, op);
        else if (kind == "factory_gametest") r = factory_gametest_op(doc, op);
        else if (kind == "factory_batch") r = factory_batch_op(doc, op);
        else if (kind == "factory_shot") r = factory_shot_op(doc, op);
        else r = factory_report_op(s, op);
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_factory(r);
    }

    // P14 — sequencer + motion tracking. One SeqResult per op.
    if (kind == "seq_config" || kind == "seq_add" || kind == "seq_remove" ||
        kind == "seq_report" || kind == "seq_render" ||
        kind == "track_points" || kind == "track_camera" ||
        kind == "track_validate") {
        SeqResult r;
        if (kind == "seq_config") r = seq_config_op(s, op);
        else if (kind == "seq_add") r = seq_add_op(s, op);
        else if (kind == "seq_remove") r = seq_remove_op(s, op);
        else if (kind == "seq_report") r = seq_report_op(s, op);
        else if (kind == "seq_render") r = seq_render_op(s, op);
        else if (kind == "track_points") r = track_points_op(s, op);
        else if (kind == "track_camera") r = track_camera_op(s, op);
        else r = track_validate_op(s, op);
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_seq(r);
    }

    // P15 — FreeCAD tail. One P15Result per op.
    if (kind == "draft_create" || kind == "draft_add" ||
        kind == "draft_report" || kind == "draft_export" ||
        kind == "cam_toolpath" || kind == "robot_create" ||
        kind == "robot_fk" || kind == "robot_ik" ||
        kind == "bim_element" || kind == "bim_report" ||
        kind == "inspect_deviation" || kind == "measure_query") {
        P15Result r;
        if (kind == "draft_create") r = draft_create_op(s, op);
        else if (kind == "draft_add") r = draft_add_op(s, op);
        else if (kind == "draft_report") r = draft_report_op(s, op);
        else if (kind == "draft_export") r = draft_export_op(s, op);
        else if (kind == "cam_toolpath") r = cam_toolpath_op(s, op);
        else if (kind == "robot_create") r = robot_create_op(s, op);
        else if (kind == "robot_fk") r = robot_fk_op(s, op);
        else if (kind == "robot_ik") r = robot_ik_op(s, op);
        else if (kind == "bim_element") r = bim_element_op(s, op);
        else if (kind == "bim_report") r = bim_report_op(s, op);
        else if (kind == "inspect_deviation")
            r = inspect_deviation_op(s, op);
        else r = measure_query_op(s, op);
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_p15(r);
    }

    // Beyond v3.0 — collaborative agent modelling via shared
    // journal. One CollabResult per op.
    if (kind == "collab_join" || kind == "collab_leave" ||
        kind == "collab_presence" || kind == "collab_submit" ||
        kind == "collab_undo" || kind == "collab_log" ||
        kind == "collab_replay") {
        CollabResult r;
        if (kind == "collab_join") r = collab_join_op(doc, op);
        else if (kind == "collab_leave") r = collab_leave_op(doc, op);
        else if (kind == "collab_presence") r = collab_presence_op(doc, op);
        else if (kind == "collab_submit") r = collab_submit_op(doc, op);
        else if (kind == "collab_undo") r = collab_undo_op(doc, op);
        else if (kind == "collab_log") r = collab_log_op(doc, op);
        else r = collab_replay_op(doc, op);
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_collab(r);
    }

    // Beyond v3.0 — public asset marketplace, provenance as
    // product. One MarketResult per op.
    if (kind == "market_list" || kind == "market_search" ||
        kind == "market_listing" || kind == "market_acquire" ||
        kind == "market_delist" || kind == "market_verify" ||
        kind == "market_ledger") {
        MarketResult r;
        if (kind == "market_list") r = market_list_op(doc, op);
        else if (kind == "market_search") r = market_search_op(doc, op);
        else if (kind == "market_listing") r = market_listing_op(doc, op);
        else if (kind == "market_acquire") r = market_acquire_op(doc, op);
        else if (kind == "market_delist") r = market_delist_op(doc, op);
        else if (kind == "market_verify") r = market_verify_op(doc, op);
        else r = market_ledger_op(doc, op);
        if (!r.ok && mutates) doc.undo.pop_back();
        return from_market(r);
    }

    if (mutates) {
        doc.undo.pop_back();
    }
    return fail("unknown op '" + kind + "'");
}

OpResult apply_ops(Document& doc, const nlohmann::json& ops) {
    if (ops.is_object()) return apply_op(doc, ops);
    if (!ops.is_array()) return fail("ops must be object or array");
    std::ostringstream msg;
    bool any = false;
    int applied = 0;
    for (const auto& op : ops) {
        OpResult r = apply_op(doc, op);
        if (!r.ok) {
            // A batch that got partway through has still changed the document.
            // Reporting only the failure made a caller throw away real work, so
            // say how far it got and carry the count in `data`.
            if (applied > 0) {
                OpResult partial;
                partial.ok = false;
                partial.message = std::to_string(applied) + " of " +
                                  std::to_string(ops.size()) +
                                  " ops applied, then failed: " + r.message +
                                  (any ? ("; applied: " + msg.str()) : std::string());
                partial.data = nlohmann::json::object();
                partial.data["partial"] = true;
                partial.data["applied"] = applied;
                partial.data["total"] = static_cast<int>(ops.size());
                return partial;
            }
            return r;
        }
        ++applied;
        if (any) msg << "; ";
        msg << r.message;
        any = true;
    }
    if (!any) return ok("no ops");
    return ok(msg.str());
}

}  // namespace kiln
