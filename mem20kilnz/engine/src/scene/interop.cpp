// Family H — Cross-engine interop (P13 slice 8, v3.0).
//
// See interop.hpp for the limits of what this is and is not. The
// cleanroom FBX writer/reader, the STEP/IGES faceted subset, the
// USDA/USDZ writer/reader and the Alembic writer/reader (real SDK,
// vendored under third_party/alembic) are real format implementations:
// the files they write are parsed back by their own readers and by
// assimp/Blender where those read the format, and the tests measure
// the round trip instead of asserting that a file merely exists.

#include "interop.hpp"

// The vendored Alembic headers raise -Wunused-parameter on their own
// inline functions; silence that for the SDK headers only, so the
// build stays at zero warnings without editing vendored files.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include <Alembic/AbcGeom/All.h>
#include <Alembic/AbcCoreFactory/All.h>
#include <Alembic/AbcCoreOgawa/All.h>
#pragma GCC diagnostic pop

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <zlib.h>

#include "../core/math.hpp"
#include "../io/gltf.hpp"
#include "scene.hpp"
#include "texture.hpp"

namespace kiln {
namespace {

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------

std::string json_str(const nlohmann::json& j, const char* key, const std::string& def = "") {
    return j.contains(key) && j[key].is_string() ? j[key].get<std::string>() : def;
}

double json_num(const nlohmann::json& j, const char* key, double def) {
    return j.contains(key) && j[key].is_number() ? j[key].get<double>() : def;
}

std::string lower_str(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

InteropResult fail_result(const std::string& message) {
    InteropResult r;
    r.ok = false;
    r.message = message;
    return r;
}

InteropResult ok_result(const std::string& message, nlohmann::json data) {
    InteropResult r;
    r.ok = true;
    r.message = message;
    r.data = std::move(data);
    return r;
}

bool write_file_bytes(const std::string& path, const std::vector<uint8_t>& bytes,
                      std::string& err) {
    std::ofstream f(path, std::ios::binary);
    if (!f) {
        err = "cannot write " + path;
        return false;
    }
    if (!bytes.empty())
        f.write(reinterpret_cast<const char*>(bytes.data()),
                static_cast<std::streamsize>(bytes.size()));
    if (!f) {
        err = "failed writing " + path;
        return false;
    }
    return true;
}

bool read_file_bytes(const std::string& path, std::vector<uint8_t>& out, std::string& err) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        err = "cannot read " + path;
        return false;
    }
    f.seekg(0, std::ios::end);
    const std::streamoff size = f.tellg();
    f.seekg(0, std::ios::beg);
    if (size < 0) {
        err = "cannot size " + path;
        return false;
    }
    out.resize(static_cast<size_t>(size));
    if (size > 0)
        f.read(reinterpret_cast<char*>(out.data()), size);
    if (!f) {
        err = "failed reading " + path;
        return false;
    }
    return true;
}

std::string file_ext_lower(const std::string& path) {
    const size_t d = path.rfind('.');
    if (d == std::string::npos) return "";
    return lower_str(path.substr(d));
}

// ---------------------------------------------------------------------------
// Render mesh extraction
// ---------------------------------------------------------------------------
//
// Writers work on the render mesh: the same vertices/indices the GLB
// exporter writes (mesh_sync_render welds on position/normal/uv, and a
// skinned mesh is deformed first), so a file written from a mesh and a
// file written from the same mesh after a round trip agree.

struct RenderMesh {
    std::string name;       // node name (unique), what ops address
    std::string mesh_name;  // mesh name (repeats across nodes)
    std::vector<Vec3> pos;
    std::vector<Vec3> nrm;
    std::vector<Vec2> uv;
    bool has_uv = false;
    std::vector<uint32_t> idx;  // triangulated
    int material = -1;
    Vec3 translation{0, 0, 0};
    Vec3 rotation_deg{0, 0, 0};
    Vec3 scale{1, 1, 1};
    int parent = -1;
    // Index into scene.nodes (H17: the Alembic writer needs the node's
    // world matrix for its OXform).
    int node = -1;
};

std::vector<RenderMesh> render_meshes(const Scene& scene) {
    std::vector<RenderMesh> out;
    for (size_t ni = 0; ni < scene.nodes.size(); ++ni) {
        const Node& node = scene.nodes[ni];
        if (node.type != NodeType::Mesh || node.mesh < 0 ||
            static_cast<size_t>(node.mesh) >= scene.meshes.size())
            continue;
        Mesh mesh = scene.meshes[static_cast<size_t>(node.mesh)];
        std::vector<Vec3> def;
        deform_positions(scene, static_cast<int>(ni), def);
        if (def.size() == mesh.positions.size()) {
            mesh.positions = std::move(def);
            mesh_sync_render(mesh);
        }
        if (mesh.indices.empty() || mesh.vertices.empty()) continue;
        RenderMesh rm;
        rm.name = node.name;
        rm.mesh_name = mesh.name;
        rm.has_uv = mesh.has_uv;
        rm.material = node.material;
        rm.translation = node.translation;
        rm.rotation_deg = node.rotation_deg;
        rm.scale = node.scale;
        rm.parent = node.parent;
        rm.node = static_cast<int>(ni);
        for (const Vertex& v : mesh.vertices) {
            rm.pos.push_back(v.p);
            rm.nrm.push_back(v.n);
            rm.uv.push_back(v.uv);
        }
        rm.idx = mesh.indices;
        out.push_back(std::move(rm));
    }
    return out;
}

double mesh_volume(const RenderMesh& rm) {
    double v = 0.0;
    for (size_t i = 0; i + 2 < rm.idx.size(); i += 3) {
        const Vec3 a = rm.pos[rm.idx[i]];
        const Vec3 b = rm.pos[rm.idx[i + 1]];
        const Vec3 c = rm.pos[rm.idx[i + 2]];
        v += static_cast<double>(a.x) * (static_cast<double>(b.y) * c.z -
                                          static_cast<double>(b.z) * c.y) -
             static_cast<double>(a.y) * (static_cast<double>(b.x) * c.z -
                                          static_cast<double>(b.z) * c.x) +
             static_cast<double>(a.z) * (static_cast<double>(b.x) * c.y -
                                          static_cast<double>(b.y) * c.x);
    }
    return v / 6.0;
}

void mesh_bounds(const RenderMesh& rm, Vec3& lo, Vec3& hi) {
    if (rm.pos.empty()) {
        lo = hi = {0, 0, 0};
        return;
    }
    lo = hi = rm.pos[0];
    for (const Vec3& p : rm.pos) {
        lo.x = std::min(lo.x, p.x);
        lo.y = std::min(lo.y, p.y);
        lo.z = std::min(lo.z, p.z);
        hi.x = std::max(hi.x, p.x);
        hi.y = std::max(hi.y, p.y);
        hi.z = std::max(hi.z, p.z);
    }
}

int count_tris(const Scene& scene) {
    int total = 0;
    for (const RenderMesh& rm : render_meshes(scene))
        total += static_cast<int>(rm.idx.size()) / 3;
    return total;
}

bool scene_has_skin(const Scene& scene) {
    for (const Mesh& m : scene.meshes)
        if (!m.skin.empty()) return true;
    return false;
}

bool scene_has_clips(const Scene& scene) { return !scene.clips.empty(); }

bool scene_has_lights(const Scene& scene) {
    for (const Node& n : scene.nodes)
        if (n.type == NodeType::Light) return true;
    return false;
}

bool scene_has_textures(const Scene& scene) {
    for (const Material& m : scene.materials)
        if (m.tex_base_color >= 0 || m.tex_metallic_roughness >= 0 || m.tex_normal >= 0 ||
            m.tex_occlusion >= 0 || m.tex_emissive >= 0)
            return true;
    return false;
}

bool scene_has_uvs(const Scene& scene) {
    for (const RenderMesh& rm : render_meshes(scene))
        if (rm.has_uv) return true;
    return false;
}

// Linear-space albedo for a material, the number every exporter writes.
Vec3 albedo_linear(const Material& mat) {
    return mat.albedo_space == ColorSpace::Linear ? mat.albedo : srgb_to_linear(mat.albedo);
}

// ---------------------------------------------------------------------------
// Format capability model (H01/H02/H08 share one table, so the loss
// prediction, the intent report and the material mapping can never
// disagree about what a format carries).
// ---------------------------------------------------------------------------

struct FormatCaps {
    const char* format;      // canonical name
    bool geometry;           // triangulated meshes
    bool quads;              // quads/ngons survive (false = triangulated on write)
    bool uv;                 // per-vertex UVs
    bool normals;            // per-vertex normals
    bool skin;               // skin weights + joints
    bool animation;          // animation clips
    bool pbr;                // metallic/roughness as first-class slots
    bool phong;              // diffuse/specular/shininess
    bool textures_embedded;  // texture bytes inside the file
    bool lights;             // light nodes
    bool hierarchy;          // node parent/child hierarchy
    bool merges_meshes;      // true = the writer merges every mesh node
                             // into one mesh on read (STL, PLY, IGES);
                             // the round-trip gate does not compare mesh
                             // counts for these formats
    bool units_cm;           // true = file unit is cm (FBX), false = m
    const char* up_axis;     // "y" or "z"
    const char* loss_note;   // the one-line intent summary of what is lost
};

const FormatCaps kCaps[] = {
    {"glb", true, false, true, true, true, true, true, false, true, true, true, false, false, "y",
     "quads are triangulated; cameras are not written by kiln's exporter"},
    {"fbx", true, false, true, true, false, false, false, true, false, false, true, false, true, "y",
     "metallic dropped (Phong has no slot, carried as a custom property); "
     "roughness mapped to Phong shininess; skinning, animation, lights and "
     "embedded textures not carried by the cleanroom writer"},
    {"obj", true, true, true, true, false, false, false, true, false, false, false, false, false, "y",
     "no skinning, animation, lights or hierarchy; materials are diffuse/"
     "specular only in the .mtl"},
    {"step", true, false, false, false, false, false, false, false, false, false, false, false, false,
     "z", "faceted geometry only: no UVs, normals, materials, rigs, animation or hierarchy; units are mm"},
    {"iges", true, false, false, false, false, false, false, false, false, false, false, true, false,
     "z", "faceted surfaces only: no UVs, normals, materials, rigs, animation or hierarchy; units are mm; all solids merge into one mesh on read"},
    {"usd", true, false, true, true, false, false, true, false, false, false, true, false, false, "y",
     "no skinning or animation in v1; materials are UsdPreviewSurface only"},
    {"usdz", true, false, true, true, false, false, true, false, false, false, true, false, false, "y",
     "no skinning or animation in v1; materials are UsdPreviewSurface only"},
    {"abc", true, false, true, true, false, false, false, false, false, false, false, false, false, "y",
     "geometry cache only: no skinning, animation, materials, lights, textures or hierarchy; static single sample"},
    {"stl", true, false, false, false, false, false, false, false, false, false, false, true, false, "y",
     "triangle soup only: no UVs, per-vertex normals, materials, rigs, animation, lights or hierarchy; "
     "facet normals are stored per triangle and flat shading is reconstructed on read; world transforms "
     "are baked; units are metres"},
    {"ply", true, true, true, true, false, false, false, false, false, false, false, true, false, "y",
     "single merged mesh: no skinning, animation, lights or hierarchy; materials are per-vertex colours "
     "from the mesh material albedo; quads are preserved"},
};

const FormatCaps* find_caps(const std::string& format) {
    const std::string f = lower_str(format);
    for (const FormatCaps& c : kCaps)
        if (f == c.format) return &c;
    return nullptr;
}

// One loss item, in intent terms: what the artist loses, why, and
// whether the format offers any approximation instead.
struct LossItem {
    std::string item;
    std::string reason;
    std::string approximation;  // empty when there is none
};

std::vector<LossItem> predict_loss(const Scene& scene, const FormatCaps& caps) {
    std::vector<LossItem> lost;
    const std::vector<RenderMesh> meshes = render_meshes(scene);
    if (meshes.empty()) return lost;
    bool any_quad = false;
    for (const Mesh& m : scene.meshes)
        for (const Face& f : m.faces)
            if (f.v.size() > 3) any_quad = true;
    if (any_quad && !caps.quads)
        lost.push_back({"quads/ngons", "the format stores triangles only",
                        "faces are triangulated on write"});
    if (scene_has_uvs(scene) && !caps.uv)
        lost.push_back({"UVs", "the format has no UV channel", ""});
    if (!caps.normals)
        lost.push_back({"per-vertex normals", "the format stores faceted geometry only",
                        "face normals are recomputed from the triangles on read"});
    if (scene_has_skin(scene) && !caps.skin)
        lost.push_back({"skinning (joints + weights)", "the format has no skinning in kiln's writer",
                        "use the assimp-based export_fbx for skinned FBX"});
    if (scene_has_clips(scene) && !caps.animation)
        lost.push_back({"animation clips", "the format has no animation in kiln's writer", ""});
    // v4.0 P6: easing, drivers and NLA are kiln-side evaluation, not
    // file data in any writer here. anim_bake turns them into plain
    // linear keys a file can carry.
    {
        bool any_ease = false;
        for (const Clip& c : scene.clips)
            for (const Track& t : c.tracks)
                for (const Keyframe& k : t.keys)
                    if (k.ease != Ease::None) any_ease = true;
        if (any_ease)
            lost.push_back({"keyframe easing",
                            "the format stores interp modes only, no easing curves",
                            "anim_bake the clip to dense linear keys first"});
        if (!scene.drivers.empty())
            lost.push_back({"drivers",
                            "no writer here carries driver expressions",
                            "anim_bake with drivers:true first"});
        if (!scene.nla_strips.empty())
            lost.push_back({"NLA strips",
                            "the file carries clips, not the layered stack",
                            "anim_bake the stack first"});
    }
    if (scene_has_lights(scene) && !caps.lights)
        lost.push_back({"lights", "the format has no light nodes in kiln's writer", ""});
    if (scene_has_textures(scene) && !caps.textures_embedded)
        lost.push_back({"embedded textures", "textures are not embedded by kiln's writer",
                        "texture files stay beside the model where the format allows"});
    bool any_metallic = false, any_rough = false, any_emissive = false;
    for (const Material& m : scene.materials) {
        if (m.metallic > 0.0f) any_metallic = true;
        if (std::fabs(m.roughness - 0.45f) > 1e-6f) any_rough = true;
        if (m.emission > 0.0f) any_emissive = true;
    }
    if (any_metallic && !caps.pbr) {
        if (caps.format == std::string("fbx"))
            lost.push_back({"metallic (first-class slot)", "FBX/Phong has no metallic slot",
                            "carried as a custom property Kilnz_Metallic"});
        else
            lost.push_back({"metallic", "the format has no metallic slot", ""});
    }
    if (any_rough && !caps.pbr && caps.phong)
        lost.push_back({"roughness (first-class slot)", "Phong has no roughness slot",
                        "mapped to Phong shininess = 100 * (1 - roughness)^2"});
    else if (any_rough && !caps.pbr && !caps.phong)
        lost.push_back({"roughness", "the format has no roughness slot", ""});
    if (any_emissive && !caps.pbr && !caps.phong)
        lost.push_back({"emission", "the format has no emissive slot", ""});
    if (!caps.hierarchy && scene.nodes.size() > 1) {
        bool any_parent = false;
        for (const Node& n : scene.nodes)
            if (n.parent >= 0) any_parent = true;
        if (any_parent)
            lost.push_back({"node hierarchy", "the format stores a flat mesh list",
                            "world transforms are baked into the vertices"});
    }
    return lost;
}

nlohmann::json loss_json(const std::vector<LossItem>& lost) {
    nlohmann::json arr = nlohmann::json::array();
    for (const LossItem& l : lost)
        arr.push_back({{"item", l.item},
                       {"reason", l.reason},
                       {"approximation", l.approximation}});
    return arr;
}

// Write the scene in `format` using the real writer for that format.
// Used by H01 (with a path) and H05 (round-trip gate). Returns false
// with `err` set when the format has no writer here.
bool write_format(const Scene& scene, const std::string& format, const std::string& path,
                  std::string& err) {
    const std::string f = lower_str(format);
    if (f == "glb" || f == "gltf") return export_gltf(scene, path, err);
    if (f == "obj") return export_obj(scene, path, err);
    if (f == "fbx") return fbx_cleanroom_write(scene, path, false, err);
    if (f == "fbx_ascii" || f == "fbx-ascii") return fbx_cleanroom_write(scene, path, true, err);
    if (f == "step" || f == "stp") return step_write(scene, path, err);
    if (f == "iges" || f == "igs") return iges_write(scene, path, err);
    if (f == "usd" || f == "usda") return usd_write(scene, path, false, err);
    if (f == "usdz") return usd_write(scene, path, true, err);
    if (f == "abc") return abc_write(scene, path, err);
    if (f == "stl") return stl_write(scene, path, false, err);
    if (f == "stl_ascii" || f == "stl-ascii") return stl_write(scene, path, true, err);
    if (f == "ply") return ply_write(scene, path, err);
    err = "no writer for format '" + format + "'";
    return false;
}

// Read a file back into a scratch scene using the real reader for that
// format. Returns the mesh count, or -1 with `err` set.
int read_format(Scene& scene, const std::string& format, const std::string& path,
                std::string& err, std::vector<std::string>& notes) {
    const std::string f = lower_str(format);
    if (f == "glb" || f == "gltf") {
        GltfImportStats st = import_gltf(scene, path, err);
        if (!st.dropped_attributes.empty())
            notes = st.dropped_attributes;
        if (!st.unsupported_extensions.empty())
            for (const std::string& e : st.unsupported_extensions)
                notes.push_back("unsupported extension: " + e);
        return err.empty() ? st.meshes : -1;
    }
    if (f == "obj") {
        if (!import_obj(scene, path, err)) return -1;
        int meshes = 0;
        for (const Mesh& m : scene.meshes) (void)m, ++meshes;
        return meshes;
    }
    if (f == "fbx" || f == "fbx_ascii" || f == "fbx-ascii")
        return fbx_cleanroom_read(scene, path, err, notes);
    if (f == "step" || f == "stp") return step_read(scene, path, err, notes);
    if (f == "iges" || f == "igs") return iges_read(scene, path, err, notes);
    if (f == "usd" || f == "usda" || f == "usdz") return usd_read(scene, path, err, notes);
    if (f == "abc") return abc_read(scene, path, err, notes);
    if (f == "stl" || f == "stl_ascii" || f == "stl-ascii")
        return stl_read(scene, path, err, notes);
    if (f == "ply") return ply_read(scene, path, err, notes);
    err = "no reader for format '" + format + "'";
    return -1;
}

// ---------------------------------------------------------------------------
// Cleanroom FBX 7.4 writer (H13)
// ---------------------------------------------------------------------------
//
// Binary layout (public format, implemented from the node-record
// structure, not from any SDK): 27-byte header ("Kaydara FBX Binary  "
// + NUL + uint32 version 7400), then node records. A node record is
// endOffset u32, numProperties u32, propertyListLen u32, nameLen u8,
// name, properties, nested nodes, and a 13-byte NUL record closing the
// child list. Properties carry a one-byte type code: Y int16,
// I int32, F float32, D double, L int64, S string (u32 length +
// bytes), R raw bytes, and arrays f/d/l/i/b (u32 count, u32 encoding,
// u32 compressed length, data; encoding 1 is zlib). Bool P values
// are written as I (int32 0/1), not C: the FBX SDK does the same and
// assimp parses a "bool" P value with ParseTokenAsInt, which rejects
// a C token. The reader still accepts C on input.
//
// Object model, FBX 7.4: FBXHeaderExtension, GlobalSettings,
// Documents, References, Definitions, Objects (Model meshes, Geometry
// meshes, Materials, plus a root Model), Connections (geometry->model,
// material->model, model->model for the hierarchy, and the root model
// -> id 0, which assimp's converter needs to find the hierarchy).
//
// The writer is deterministic: the CreationTimeStamp it emits carries
// fixed hardcoded values (not the wall clock), no random ids — object
// ids are assigned in scene order starting at a fixed base. (Assimp's
// own exporter writes a live timestamp at second resolution, which is
// why two assimp exports a second apart differ.)

namespace {

// One FBX node in memory, so the writer builds the tree first and
// then serialises it (lengths are known before any byte is written).
struct FbxNode {
    std::string name;
    // A property is (type code, raw payload bytes already encoded).
    std::vector<std::pair<char, std::vector<uint8_t>>> props;
    std::vector<FbxNode> children;
};

void fbx_put_u32(std::vector<uint8_t>& b, uint32_t v) {
    for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xFF));
}
void fbx_put_i32(std::vector<uint8_t>& b, int32_t v) {
    fbx_put_u32(b, static_cast<uint32_t>(v));
}
void fbx_put_i64(std::vector<uint8_t>& b, int64_t v) {
    for (int i = 0; i < 8; ++i) b.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xFF));
}
void fbx_put_f64(std::vector<uint8_t>& b, double v) {
    uint64_t u;
    std::memcpy(&u, &v, 8);
    for (int i = 0; i < 8; ++i) b.push_back(static_cast<uint8_t>((u >> (8 * i)) & 0xFF));
}
void fbx_put_str(std::vector<uint8_t>& b, const std::string& s) {
    b.insert(b.end(), s.begin(), s.end());
}

// Property payload encoders (the type code is stored separately).
// Bools are written as 'I' (int32 0/1), not 'C'. The FBX SDK writes bool
// P values as int32, and assimp's PropertyTable parses a "bool" P value
// with ParseTokenAsInt, which rejects a 'C' token ("failed to parse I(nt)").
std::vector<uint8_t> fbx_prop_bool(bool v) {
    const uint32_t u = v ? 1u : 0u;
    return {static_cast<uint8_t>(u & 0xff), static_cast<uint8_t>((u >> 8) & 0xff),
            static_cast<uint8_t>((u >> 16) & 0xff), static_cast<uint8_t>((u >> 24) & 0xff)};
}
std::vector<uint8_t> fbx_prop_i32(int32_t v) {
    std::vector<uint8_t> b;
    fbx_put_i32(b, v);
    return b;
}
std::vector<uint8_t> fbx_prop_f64(double v) {
    std::vector<uint8_t> b;
    fbx_put_f64(b, v);
    return b;
}
std::vector<uint8_t> fbx_prop_i64(int64_t v) {
    std::vector<uint8_t> b;
    fbx_put_i64(b, v);
    return b;
}
std::vector<uint8_t> fbx_prop_str(const std::string& s) {
    std::vector<uint8_t> b;
    fbx_put_u32(b, static_cast<uint32_t>(s.size()));
    fbx_put_str(b, s);
    return b;
}
// Array property: uncompressed (encoding 0). Compression is legal but
// buys nothing for the sizes kiln writes, and uncompressed arrays keep
// the file parseable by the simplest readers.
template <typename T>
std::vector<uint8_t> fbx_prop_array(const std::vector<T>& vals, char /*code*/) {
    std::vector<uint8_t> b;
    fbx_put_u32(b, static_cast<uint32_t>(vals.size()));
    fbx_put_u32(b, 0);  // encoding: uncompressed
    fbx_put_u32(b, static_cast<uint32_t>(vals.size() * sizeof(T)));
    for (const T& v : vals) {
        if (sizeof(T) == 4) {
            uint32_t u;
            std::memcpy(&u, &v, 4);
            fbx_put_u32(b, u);
        } else if (sizeof(T) == 8) {
            uint64_t u;
            std::memcpy(&u, &v, 8);
            for (int i = 0; i < 8; ++i) b.push_back(static_cast<uint8_t>((u >> (8 * i)) & 0xFF));
        } else {
            int32_t i = static_cast<int32_t>(v);
            fbx_put_i32(b, i);
        }
    }
    return b;
}

void fbx_add(FbxNode& n, char code, std::vector<uint8_t> payload) {
    n.props.push_back({code, std::move(payload)});
}

// Serialise one node (including its children) into `out`. `base` is
// the absolute file offset of this record's first byte: FBX endOffset
// is measured from the start of the file, not from the record, so the
// writer serialises each child into its own buffer first and advances
// the running offset by the child's real length.
void fbx_write_node(const FbxNode& n, std::vector<uint8_t>& out, uint32_t base) {
    std::vector<uint8_t> props;
    for (const auto& p : n.props) {
        props.push_back(static_cast<uint8_t>(p.first));
        if (p.first == 'S' && p.second.size() >= 4) {
            // Binary FBX stores object names as name + 0x00 0x01 + class
            // — the OPPOSITE order from the ASCII "Class::Name" form.
            // Assimp's binary parser takes the part after the separator
            // as the class; "Model::Cube" written literally (or with the
            // separator in ASCII order) reads as class "Cube" and the
            // object is unrecognised, so assimp reports no mesh geometry.
            // The tree keeps the ASCII form; only the binary bytes swap.
            // (Decoded inline: fbx_rd_u32 lives in a later anonymous
            // namespace, and a second declaration here would make every
            // call ambiguous.)
            const uint32_t len = static_cast<uint32_t>(p.second[0]) |
                                 (static_cast<uint32_t>(p.second[1]) << 8) |
                                 (static_cast<uint32_t>(p.second[2]) << 16) |
                                 (static_cast<uint32_t>(p.second[3]) << 24);
            const std::string s(reinterpret_cast<const char*>(p.second.data() + 4), len);
            std::string t;
            const size_t sep = s.find("::");
            if (sep != std::string::npos) {
                t = s.substr(sep + 2);
                t.push_back('\0');
                t.push_back('\1');
                t += s.substr(0, sep);
            } else {
                t = s;
            }
            const std::vector<uint8_t> enc = fbx_prop_str(t);
            props.insert(props.end(), enc.begin(), enc.end());
        } else {
            props.insert(props.end(), p.second.begin(), p.second.end());
        }
    }
    std::vector<uint8_t> children;
    uint32_t child_base = base + 13 + static_cast<uint32_t>(n.name.size()) +
                          static_cast<uint32_t>(props.size());
    for (const FbxNode& c : n.children) {
        std::vector<uint8_t> child_bytes;
        fbx_write_node(c, child_bytes, child_base);
        child_base += static_cast<uint32_t>(child_bytes.size());
        children.insert(children.end(), child_bytes.begin(), child_bytes.end());
    }
    children.insert(children.end(), 13, 0);  // NUL record closes the child list
    const uint32_t total = static_cast<uint32_t>(13 + n.name.size() + props.size() +
                                                 children.size());
    fbx_put_u32(out, base + total);
    fbx_put_u32(out, static_cast<uint32_t>(n.props.size()));
    fbx_put_u32(out, static_cast<uint32_t>(props.size()));
    out.push_back(static_cast<uint8_t>(n.name.size()));
    fbx_put_str(out, n.name);
    out.insert(out.end(), props.begin(), props.end());
    out.insert(out.end(), children.begin(), children.end());
}

// A Properties70 entry: P: "Name", "type", "flags", value...
// Types used here: "double", "int", "bool", "ColorRGB", "Vector3D",
// "Vector", "KString", "enum", "Number", "object".
FbxNode fbx_prop70(const std::string& name, const std::string& type,
                   const std::vector<uint8_t>& value_payload, char value_code) {
    FbxNode p;
    p.name = "P";
    fbx_add(p, 'S', fbx_prop_str(name));
    fbx_add(p, 'S', fbx_prop_str(type));
    fbx_add(p, 'S', fbx_prop_str(""));
    fbx_add(p, 'S', fbx_prop_str("A"));
    fbx_add(p, value_code, value_payload);
    return p;
}

FbxNode fbx_prop70_double(const std::string& name, double v) {
    return fbx_prop70(name, "double", fbx_prop_f64(v), 'D');
}
FbxNode fbx_prop70_int(const std::string& name, int64_t v) {
    return fbx_prop70(name, "int", fbx_prop_i32(static_cast<int32_t>(v)), 'I');
}
FbxNode fbx_prop70_bool(const std::string& name, bool v) {
    return fbx_prop70(name, "bool", fbx_prop_bool(v), 'I');
}
FbxNode fbx_prop70_color(const std::string& name, double r, double g, double b) {
    FbxNode p;
    p.name = "P";
    fbx_add(p, 'S', fbx_prop_str(name));
    fbx_add(p, 'S', fbx_prop_str("ColorRGB"));
    fbx_add(p, 'S', fbx_prop_str(""));
    fbx_add(p, 'S', fbx_prop_str("A"));
    fbx_add(p, 'D', fbx_prop_f64(r));
    fbx_add(p, 'D', fbx_prop_f64(g));
    fbx_add(p, 'D', fbx_prop_f64(b));
    return p;
}
FbxNode fbx_prop70_vec3(const std::string& name, double x, double y, double z) {
    FbxNode p;
    p.name = "P";
    fbx_add(p, 'S', fbx_prop_str(name));
    fbx_add(p, 'S', fbx_prop_str("Vector3D"));
    fbx_add(p, 'S', fbx_prop_str(""));
    fbx_add(p, 'S', fbx_prop_str("A"));
    fbx_add(p, 'D', fbx_prop_f64(x));
    fbx_add(p, 'D', fbx_prop_f64(y));
    fbx_add(p, 'D', fbx_prop_f64(z));
    return p;
}
FbxNode fbx_prop70_string(const std::string& name, const std::string& v) {
    return fbx_prop70(name, "KString", fbx_prop_str(v), 'S');
}
FbxNode fbx_prop70_enum(const std::string& name, int64_t v) {
    return fbx_prop70(name, "enum", fbx_prop_i32(static_cast<int32_t>(v)), 'I');
}

// Object ids are assigned in scene order from a fixed base, so two
// exports of the same scene are byte-identical.
struct FbxIds {
    int64_t root_model = 1000000;
    std::vector<int64_t> model_ids;     // one per render mesh node
    std::vector<int64_t> geometry_ids;  // one per render mesh
    std::vector<int64_t> material_ids;  // one per material used by a mesh
};

// Build the FBX node tree for a scene. `ascii` only changes how the
// tree is serialised, not the tree itself.
FbxNode fbx_build_tree(const Scene& scene, const std::vector<RenderMesh>& meshes,
                       const FbxIds& ids) {
    FbxNode root;
    root.name = "";

    // FBXHeaderExtension
    FbxNode header;
    header.name = "FBXHeaderExtension";
    {
        FbxNode v;
        v.name = "FBXHeaderVersion";
        fbx_add(v, 'I', fbx_prop_i32(1003));
        header.children.push_back(v);
    }
    {
        FbxNode v;
        v.name = "FBXVersion";
        fbx_add(v, 'I', fbx_prop_i32(7400));
        header.children.push_back(v);
    }
    {
        FbxNode enc;
        enc.name = "EncryptionType";
        fbx_add(enc, 'I', fbx_prop_i32(0));
        header.children.push_back(enc);
    }
    {
        FbxNode ts;
        ts.name = "CreationTimeStamp";
        FbxNode ver;
        ver.name = "Version";
        fbx_add(ver, 'I', fbx_prop_i32(1000));
        ts.children.push_back(ver);
        FbxNode year;
        year.name = "Year";
        fbx_add(year, 'I', fbx_prop_i32(2026));
        ts.children.push_back(year);
        FbxNode month;
        month.name = "Month";
        fbx_add(month, 'I', fbx_prop_i32(12));
        ts.children.push_back(month);
        FbxNode day;
        day.name = "Day";
        fbx_add(day, 'I', fbx_prop_i32(8));
        ts.children.push_back(day);
        FbxNode hour;
        hour.name = "Hour";
        fbx_add(hour, 'I', fbx_prop_i32(0));
        ts.children.push_back(hour);
        FbxNode minute;
        minute.name = "Minute";
        fbx_add(minute, 'I', fbx_prop_i32(0));
        ts.children.push_back(minute);
        FbxNode second;
        second.name = "Second";
        fbx_add(second, 'I', fbx_prop_i32(0));
        ts.children.push_back(second);
        FbxNode milli;
        milli.name = "Millisecond";
        fbx_add(milli, 'I', fbx_prop_i32(0));
        ts.children.push_back(milli);
        header.children.push_back(ts);
    }
    {
        FbxNode creator;
        creator.name = "Creator";
        fbx_add(creator, 'S', fbx_prop_str("Kilnz cleanroom FBX writer 1.0"));
        header.children.push_back(creator);
    }
    root.children.push_back(header);

    // GlobalSettings: Y-up, right-handed, units declared in metres
    // (UnitScaleFactor 100 = 100 cm per unit; the values written
    // are kiln's metres, v4.5 — declaring the FBX centimetre
    // default on metre values made the file lie about its size).
    FbxNode settings;
    settings.name = "GlobalSettings";
    {
        FbxNode v;
        v.name = "Version";
        fbx_add(v, 'I', fbx_prop_i32(100));
        settings.children.push_back(v);
    }
    {
        FbxNode props;
        props.name = "Properties70";
        props.children.push_back(fbx_prop70_int("UpAxis", 1));
        props.children.push_back(fbx_prop70_int("UpAxisSign", 1));
        props.children.push_back(fbx_prop70_int("FrontAxis", 2));
        props.children.push_back(fbx_prop70_int("FrontAxisSign", 1));
        props.children.push_back(fbx_prop70_int("CoordAxis", 0));
        props.children.push_back(fbx_prop70_int("CoordAxisSign", 1));
        props.children.push_back(fbx_prop70_int("OriginalUpAxis", 1));
        props.children.push_back(fbx_prop70_int("OriginalUpAxisSign", 1));
        props.children.push_back(fbx_prop70_double("UnitScaleFactor", 100.0));
        props.children.push_back(fbx_prop70_double("OriginalUnitScaleFactor", 100.0));
        props.children.push_back(fbx_prop70_color("AmbientColor", 0, 0, 0));
        props.children.push_back(fbx_prop70_string("DefaultCamera", "Producer Perspective"));
        props.children.push_back(fbx_prop70_enum("TimeMode", 6));
        props.children.push_back(fbx_prop70_double("TimeSpanStart", 0));
        props.children.push_back(fbx_prop70_double("TimeSpanStop", 0));
        props.children.push_back(fbx_prop70_double("CustomFrameRate", -1));
        settings.children.push_back(props);
    }
    root.children.push_back(settings);

    // Documents
    FbxNode docs;
    docs.name = "Documents";
    {
        FbxNode count;
        count.name = "Count";
        fbx_add(count, 'I', fbx_prop_i32(1));
        docs.children.push_back(count);
    }
    {
        FbxNode doc;
        doc.name = "Document";
        fbx_add(doc, 'L', fbx_prop_i64(2000000));
        fbx_add(doc, 'S', fbx_prop_str(""));
        fbx_add(doc, 'S', fbx_prop_str("Scene"));
        FbxNode props;
        props.name = "Properties70";
        props.children.push_back(fbx_prop70_string("SourceObject", ""));
        props.children.push_back(fbx_prop70_string("ActiveAnimStackName", ""));
        doc.children.push_back(props);
        FbxNode rootnode;
        rootnode.name = "RootNode";
        fbx_add(rootnode, 'L', fbx_prop_i64(ids.root_model));
        doc.children.push_back(rootnode);
        docs.children.push_back(doc);
    }
    root.children.push_back(docs);

    // References (empty)
    FbxNode refs;
    refs.name = "References";
    root.children.push_back(refs);

    // Definitions: object types and counts.
    FbxNode defs;
    defs.name = "Definitions";
    {
        FbxNode ver;
        ver.name = "Version";
        fbx_add(ver, 'I', fbx_prop_i32(100));
        defs.children.push_back(ver);
    }
    {
        FbxNode count;
        count.name = "Count";
        fbx_add(count, 'I', fbx_prop_i32(4));
        defs.children.push_back(count);
    }
    auto add_def = [&](const std::string& type, int64_t count, int64_t total) {
        FbxNode t;
        t.name = "ObjectType";
        fbx_add(t, 'S', fbx_prop_str(type));
        FbxNode c;
        c.name = "Count";
        fbx_add(c, 'I', fbx_prop_i32(static_cast<int32_t>(count)));
        t.children.push_back(c);
        FbxNode pt;
        pt.name = "PropertyTemplate";
        fbx_add(pt, 'S', fbx_prop_str("Fbx" + type));
        t.children.push_back(pt);
        (void)total;
        defs.children.push_back(t);
    };
    add_def("Model", static_cast<int64_t>(meshes.size()) + 1, 0);
    add_def("Geometry", static_cast<int64_t>(meshes.size()), 0);
    add_def("Material", static_cast<int64_t>(ids.material_ids.size()), 0);
    add_def("NodeAttribute", 0, 0);
    root.children.push_back(defs);

    // Objects
    FbxNode objects;
    objects.name = "Objects";
    // Root model
    {
        FbxNode model;
        model.name = "Model";
        fbx_add(model, 'L', fbx_prop_i64(ids.root_model));
        fbx_add(model, 'S', fbx_prop_str("Model::Scene"));
        fbx_add(model, 'S', fbx_prop_str("Root"));
        {
            FbxNode v;
            v.name = "Version";
            fbx_add(v, 'I', fbx_prop_i32(232));
            model.children.push_back(v);
        }
        FbxNode props;
        props.name = "Properties70";
        props.children.push_back(fbx_prop70_vec3("Lcl Translation", 0, 0, 0));
        props.children.push_back(fbx_prop70_vec3("Lcl Rotation", 0, 0, 0));
        props.children.push_back(fbx_prop70_vec3("Lcl Scaling", 1, 1, 1));
        model.children.push_back(props);
        objects.children.push_back(model);
    }
    // One Model + one Geometry per render mesh.
    for (size_t mi = 0; mi < meshes.size(); ++mi) {
        const RenderMesh& rm = meshes[mi];
        FbxNode model;
        model.name = "Model";
        fbx_add(model, 'L', fbx_prop_i64(ids.model_ids[mi]));
        fbx_add(model, 'S', fbx_prop_str("Model::" + rm.name));
        fbx_add(model, 'S', fbx_prop_str("Mesh"));
        {
            FbxNode v;
            v.name = "Version";
            fbx_add(v, 'I', fbx_prop_i32(232));
            model.children.push_back(v);
        }
        FbxNode props;
        props.name = "Properties70";
        props.children.push_back(fbx_prop70_vec3("Lcl Translation", rm.translation.x,
                                                 rm.translation.y, rm.translation.z));
        props.children.push_back(fbx_prop70_vec3("Lcl Rotation", rm.rotation_deg.x,
                                                 rm.rotation_deg.y, rm.rotation_deg.z));
        props.children.push_back(fbx_prop70_vec3("Lcl Scaling", rm.scale.x, rm.scale.y,
                                                 rm.scale.z));
        props.children.push_back(fbx_prop70_bool("Visibility", true));
        model.children.push_back(props);
        objects.children.push_back(model);

        FbxNode geom;
        geom.name = "Geometry";
        fbx_add(geom, 'L', fbx_prop_i64(ids.geometry_ids[mi]));
        fbx_add(geom, 'S', fbx_prop_str("Geometry::" + rm.name));
        fbx_add(geom, 'S', fbx_prop_str("Mesh"));
        {
            FbxNode v;
            v.name = "GeometryVersion";
            fbx_add(v, 'I', fbx_prop_i32(124));
            geom.children.push_back(v);
        }
        // Vertices: flat double array.
        {
            std::vector<double> verts;
            verts.reserve(rm.pos.size() * 3);
            for (const Vec3& p : rm.pos) {
                verts.push_back(p.x);
                verts.push_back(p.y);
                verts.push_back(p.z);
            }
            FbxNode v;
            v.name = "Vertices";
            fbx_add(v, 'd', fbx_prop_array(verts, 'd'));
            geom.children.push_back(v);
        }
        // PolygonVertexIndex: last index of each triangle negated.
        {
            std::vector<int32_t> pvi;
            pvi.reserve(rm.idx.size());
            for (size_t i = 0; i < rm.idx.size(); i += 3) {
                pvi.push_back(static_cast<int32_t>(rm.idx[i]));
                pvi.push_back(static_cast<int32_t>(rm.idx[i + 1]));
                pvi.push_back(-(static_cast<int32_t>(rm.idx[i + 2]) + 1));
            }
            FbxNode p;
            p.name = "PolygonVertexIndex";
            fbx_add(p, 'i', fbx_prop_array(pvi, 'i'));
            geom.children.push_back(p);
        }
        // Edges: empty (not required by readers that rebuild from polygons).
        {
            FbxNode e;
            e.name = "Edges";
            fbx_add(e, 'i', fbx_prop_array(std::vector<int32_t>{}, 'i'));
            geom.children.push_back(e);
        }
        // Layer elements are DIRECT children of Geometry (assimp and the
        // FBX SDK look for them there, not inside a Layer node). The
        // Layer node at the end only references them.
        {
            FbxNode nrm;
            nrm.name = "LayerElementNormal";
            fbx_add(nrm, 'I', fbx_prop_i32(0));
            {
                FbxNode v;
                v.name = "Version";
                fbx_add(v, 'I', fbx_prop_i32(101));
                nrm.children.push_back(v);
            }
            {
                FbxNode v;
                v.name = "Name";
                fbx_add(v, 'S', fbx_prop_str(""));
                nrm.children.push_back(v);
            }
            {
                FbxNode m;
                m.name = "MappingInformationType";
                fbx_add(m, 'S', fbx_prop_str("ByVertice"));
                nrm.children.push_back(m);
            }
            {
                FbxNode m;
                m.name = "ReferenceInformationType";
                fbx_add(m, 'S', fbx_prop_str("Direct"));
                nrm.children.push_back(m);
            }
            {
                std::vector<double> n;
                n.reserve(rm.nrm.size() * 3);
                for (const Vec3& v : rm.nrm) {
                    n.push_back(v.x);
                    n.push_back(v.y);
                    n.push_back(v.z);
                }
                FbxNode d;
                d.name = "Normals";
                fbx_add(d, 'd', fbx_prop_array(n, 'd'));
                nrm.children.push_back(d);
            }
            geom.children.push_back(nrm);
            if (rm.has_uv) {
                FbxNode uv;
                uv.name = "LayerElementUV";
                fbx_add(uv, 'I', fbx_prop_i32(0));
                {
                    FbxNode v;
                    v.name = "Version";
                    fbx_add(v, 'I', fbx_prop_i32(101));
                    uv.children.push_back(v);
                }
                {
                    FbxNode v;
                    v.name = "Name";
                    fbx_add(v, 'S', fbx_prop_str(""));
                    uv.children.push_back(v);
                }
                {
                    FbxNode m;
                    m.name = "MappingInformationType";
                    fbx_add(m, 'S', fbx_prop_str("ByVertice"));
                    uv.children.push_back(m);
                }
                {
                    FbxNode m;
                    m.name = "ReferenceInformationType";
                    fbx_add(m, 'S', fbx_prop_str("Direct"));
                    uv.children.push_back(m);
                }
                {
                    std::vector<double> u;
                    u.reserve(rm.uv.size() * 2);
                    for (const Vec2& t : rm.uv) {
                        u.push_back(t.x);
                        u.push_back(t.y);
                    }
                    FbxNode d;
                    d.name = "UV";
                    fbx_add(d, 'd', fbx_prop_array(u, 'd'));
                    uv.children.push_back(d);
                }
                {
                    FbxNode d;
                    d.name = "UVIndex";
                    fbx_add(d, 'i', fbx_prop_array(std::vector<int32_t>{}, 'i'));
                    uv.children.push_back(d);
                }
                geom.children.push_back(uv);
            }
            {
                FbxNode mat;
                mat.name = "LayerElementMaterial";
                fbx_add(mat, 'I', fbx_prop_i32(0));
                {
                    FbxNode v;
                    v.name = "Version";
                    fbx_add(v, 'I', fbx_prop_i32(101));
                    mat.children.push_back(v);
                }
                {
                    FbxNode v;
                    v.name = "Name";
                    fbx_add(v, 'S', fbx_prop_str(""));
                    mat.children.push_back(v);
                }
                {
                    FbxNode m;
                    m.name = "MappingInformationType";
                    fbx_add(m, 'S', fbx_prop_str("AllSame"));
                    mat.children.push_back(m);
                }
                {
                    FbxNode m;
                    m.name = "ReferenceInformationType";
                    fbx_add(m, 'S', fbx_prop_str("IndexToDirect"));
                    mat.children.push_back(m);
                }
                {
                    std::vector<int32_t> idx = {0};
                    FbxNode d;
                    d.name = "Materials";
                    fbx_add(d, 'i', fbx_prop_array(idx, 'i'));
                    mat.children.push_back(d);
                }
                geom.children.push_back(mat);
            }
            {
                // Layer 0 references the elements above, the way the SDK
                // and assimp write it (Type + TypedIndex per element).
                FbxNode layer;
                layer.name = "Layer";
                fbx_add(layer, 'I', fbx_prop_i32(0));
                {
                    FbxNode v;
                    v.name = "Version";
                    fbx_add(v, 'I', fbx_prop_i32(100));
                    layer.children.push_back(v);
                }
                auto layer_ref = [&](const char* type) {
                    FbxNode le;
                    le.name = "LayerElement";
                    {
                        FbxNode t;
                        t.name = "Type";
                        fbx_add(t, 'S', fbx_prop_str(type));
                        le.children.push_back(t);
                    }
                    {
                        FbxNode t;
                        t.name = "TypedIndex";
                        fbx_add(t, 'I', fbx_prop_i32(0));
                        le.children.push_back(t);
                    }
                    layer.children.push_back(le);
                };
                layer_ref("LayerElementNormal");
                layer_ref("LayerElementMaterial");
                if (rm.has_uv) layer_ref("LayerElementUV");
                geom.children.push_back(layer);
            }
        }
        objects.children.push_back(geom);
    }
    // One Material per material used by a mesh node.
    {
        std::set<int> used;
        for (const RenderMesh& rm : meshes)
            if (rm.material >= 0) used.insert(rm.material);
        size_t k = 0;
        for (int mati : used) {
            const Material& mat = scene.materials[static_cast<size_t>(mati)];
            const Vec3 lin = albedo_linear(mat);
            FbxNode m;
            m.name = "Material";
            fbx_add(m, 'L', fbx_prop_i64(ids.material_ids[k++]));
            fbx_add(m, 'S', fbx_prop_str("Material::" + mat.name));
            fbx_add(m, 'S', fbx_prop_str(""));
            {
                FbxNode v;
                v.name = "Version";
                fbx_add(v, 'I', fbx_prop_i32(102));
                m.children.push_back(v);
            }
            {
                FbxNode v;
                v.name = "ShadingModel";
                fbx_add(v, 'S', fbx_prop_str("phong"));
                m.children.push_back(v);
            }
            {
                FbxNode v;
                v.name = "MultiLayer";
                fbx_add(v, 'I', fbx_prop_i32(0));
                m.children.push_back(v);
            }
            FbxNode props;
            props.name = "Properties70";
            props.children.push_back(fbx_prop70_color("DiffuseColor", lin.x, lin.y, lin.z));
            props.children.push_back(fbx_prop70_color("SpecularColor", 0.2, 0.2, 0.2));
            props.children.push_back(
                fbx_prop70_double("Shininess", 100.0 * (1.0 - mat.roughness) * (1.0 - mat.roughness)));
            props.children.push_back(fbx_prop70_color("AmbientColor", 0, 0, 0));
            props.children.push_back(fbx_prop70_color("EmissiveColor", lin.x * mat.emission,
                                                      lin.y * mat.emission, lin.z * mat.emission));
            props.children.push_back(fbx_prop70_double("EmissiveFactor", mat.emission));
            props.children.push_back(fbx_prop70_double("Opacity", 1.0));
            props.children.push_back(fbx_prop70_double("TransparencyFactor", 0.0));
            // PBR numbers as custom properties: Phong has no slot for
            // them, so they ride along as data instead of being lost.
            props.children.push_back(fbx_prop70_double("Kilnz_Metallic", mat.metallic));
            props.children.push_back(fbx_prop70_double("Kilnz_Roughness", mat.roughness));
            props.children.push_back(fbx_prop70_double("Kilnz_SSS", mat.sss));
            m.children.push_back(props);
            objects.children.push_back(m);
        }
    }
    root.children.push_back(objects);

    // Connections
    FbxNode conns;
    conns.name = "Connections";
    auto add_conn = [&](const std::string& type, int64_t child, int64_t parent) {
        FbxNode c;
        c.name = "C";
        fbx_add(c, 'S', fbx_prop_str(type));
        fbx_add(c, 'L', fbx_prop_i64(child));
        fbx_add(c, 'L', fbx_prop_i64(parent));
        conns.children.push_back(c);
    };
    for (size_t mi = 0; mi < meshes.size(); ++mi) {
        add_conn("OO", ids.geometry_ids[mi], ids.model_ids[mi]);
        const RenderMesh& rm = meshes[mi];
        if (rm.material >= 0) {
            std::set<int> used;
            for (const RenderMesh& r2 : meshes)
                if (r2.material >= 0) used.insert(r2.material);
            size_t k = 0;
            for (int mati : used) {
                if (mati == rm.material) add_conn("OO", ids.material_ids[k], ids.model_ids[mi]);
                ++k;
            }
        }
        // Parent: the node's own parent when it is another mesh node,
        // else the scene root.
        int64_t parent_id = ids.root_model;
        if (rm.parent >= 0 && static_cast<size_t>(rm.parent) < scene.nodes.size()) {
            const Node& pn = scene.nodes[static_cast<size_t>(rm.parent)];
            if (pn.type == NodeType::Mesh) {
                for (size_t j = 0; j < meshes.size(); ++j)
                    if (meshes[j].name == pn.name) parent_id = ids.model_ids[j];
            }
        }
        add_conn("OO", ids.model_ids[mi], parent_id);
    }
    // The scene root hangs off the implicit id-0 root node. Assimp's
    // converter (and the FBX SDK) walk the model hierarchy from id 0, so
    // without this connection the whole scene is invisible to them even
    // though every other link is present.
    add_conn("OO", ids.root_model, 0);
    root.children.push_back(conns);
    return root;
}

// ASCII serialisation of the same tree. Indentation is two spaces per
// level; strings are double-quoted; doubles print with %.17g so the
// value round-trips exactly.
std::string fbx_prop_ascii(char code, const std::vector<uint8_t>& payload) {
    std::ostringstream out;
    auto rd_u32 = [&](size_t off) {
        return static_cast<uint32_t>(payload[off]) |
               (static_cast<uint32_t>(payload[off + 1]) << 8) |
               (static_cast<uint32_t>(payload[off + 2]) << 16) |
               (static_cast<uint32_t>(payload[off + 3]) << 24);
    };
    auto rd_i32 = [&](size_t off) { return static_cast<int32_t>(rd_u32(off)); };
    auto rd_f32 = [&](size_t off) {
        uint32_t u = rd_u32(off);
        float f;
        std::memcpy(&f, &u, 4);
        return f;
    };
    auto rd_f64 = [&](size_t off) {
        uint64_t u = 0;
        for (int i = 0; i < 8; ++i) u |= static_cast<uint64_t>(payload[off + i]) << (8 * i);
        double d;
        std::memcpy(&d, &u, 8);
        return d;
    };
    auto rd_i64 = [&](size_t off) {
        uint64_t u = 0;
        for (int i = 0; i < 8; ++i) u |= static_cast<uint64_t>(payload[off + i]) << (8 * i);
        return static_cast<int64_t>(u);
    };
    char buf[64];
    switch (code) {
        case 'C':
            out << (payload.empty() || payload[0] == 0 ? "0" : "1");
            break;
        case 'Y': {
            int16_t v = static_cast<int16_t>(payload[0] | (payload[1] << 8));
            out << v;
            break;
        }
        case 'I':
            out << rd_i32(0);
            break;
        case 'F':
            std::snprintf(buf, sizeof(buf), "%.9g", static_cast<double>(rd_f32(0)));
            out << buf;
            break;
        case 'D':
            std::snprintf(buf, sizeof(buf), "%.17g", rd_f64(0));
            out << buf;
            break;
        case 'L':
            out << rd_i64(0);
            break;
        case 'S': {
            const uint32_t len = rd_u32(0);
            std::string s(payload.begin() + 4, payload.begin() + 4 + len);
            out << "\"" << s << "\"";
            break;
        }
        case 'R': {
            const uint32_t len = rd_u32(0);
            out << "\"";
            for (uint32_t i = 0; i < len; ++i) {
                std::snprintf(buf, sizeof(buf), "%02x", payload[4 + i]);
                out << buf;
            }
            out << "\"";
            break;
        }
        case 'f':
        case 'd':
        case 'l':
        case 'i':
        case 'b': {
            const uint32_t count = rd_u32(0);
            const uint32_t enc = rd_u32(4);
            const uint32_t clen = rd_u32(8);
            (void)clen;
            out << "*";
            out << count;
            out << " { a: ";
            if (enc != 0) {
                for (uint32_t i = 0; i < count; ++i) out << (i ? "," : "") << "0";
            } else {
                const size_t elem = (code == 'd' || code == 'l') ? 8 : 4;
                for (uint32_t i = 0; i < count; ++i) {
                    if (i) out << ",";
                    const size_t off = 12 + i * elem;
                    if (code == 'f') {
                        std::snprintf(buf, sizeof(buf), "%.9g", static_cast<double>(rd_f32(off)));
                        out << buf;
                    } else if (code == 'd') {
                        std::snprintf(buf, sizeof(buf), "%.17g", rd_f64(off));
                        out << buf;
                    } else if (code == 'l') {
                        out << rd_i64(off);
                    } else {
                        out << rd_i32(off);
                    }
                }
            }
            out << " }";
            break;
        }
        default:
            out << "0";
            break;
    }
    return out.str();
}

void fbx_write_ascii_node(const FbxNode& n, std::string& out, int depth) {
    const std::string indent(static_cast<size_t>(depth) * 2, ' ');
    out += indent + n.name + ":";
    for (size_t i = 0; i < n.props.size(); ++i) {
        out += (i == 0 ? " " : ", ");
        out += fbx_prop_ascii(n.props[i].first, n.props[i].second);
    }
    if (n.children.empty()) {
        out += "\n";
        return;
    }
    out += " {\n";
    for (const FbxNode& c : n.children) fbx_write_ascii_node(c, out, depth + 1);
    out += indent + "}\n";
}

}  // namespace

}  // namespace

bool fbx_cleanroom_write(const Scene& scene, const std::string& path, bool ascii,
                         std::string& err) {
    const std::vector<RenderMesh> meshes = render_meshes(scene);
    if (meshes.empty()) {
        err = "nothing to write: the scene has no mesh nodes";
        return false;
    }
    FbxIds ids;
    int64_t next = 2000001;
    for (size_t i = 0; i < meshes.size(); ++i) {
        ids.model_ids.push_back(next++);
        ids.geometry_ids.push_back(next++);
    }
    {
        std::set<int> used;
        for (const RenderMesh& rm : meshes)
            if (rm.material >= 0) used.insert(rm.material);
        for (size_t i = 0; i < used.size(); ++i) ids.material_ids.push_back(next++);
    }
    FbxNode tree = fbx_build_tree(scene, meshes, ids);
    if (ascii) {
        std::string text = "; FBX 7.4.0 project file\n";
        text += "; Created by Kilnz cleanroom FBX writer 1.0\n";
        for (const FbxNode& c : tree.children) fbx_write_ascii_node(c, text, 0);
        std::vector<uint8_t> bytes(text.begin(), text.end());
        return write_file_bytes(path, bytes, err);
    }
    std::vector<uint8_t> out;
    const char magic[] = "Kaydara FBX Binary  ";
    out.insert(out.end(), magic, magic + 21);
    out.push_back(0);
    out.push_back(0);
    fbx_put_u32(out, 7400);
    uint32_t base = 27;  // header: 23-byte magic + 4-byte version
    for (const FbxNode& c : tree.children) {
        std::vector<uint8_t> node_bytes;
        fbx_write_node(c, node_bytes, base);
        base += static_cast<uint32_t>(node_bytes.size());
        out.insert(out.end(), node_bytes.begin(), node_bytes.end());
    }
    out.insert(out.end(), 13, 0);  // terminating NUL record
    // Footer: version + 120 zero bytes + 16 zero bytes.
    fbx_put_u32(out, 7400);
    out.insert(out.end(), 120, 0);
    out.insert(out.end(), 16, 0);
    return write_file_bytes(path, out, err);
}

// ---------------------------------------------------------------------------
// Cleanroom FBX 7.x reader (H14)
// ---------------------------------------------------------------------------
//
// Binary: the same node-record structure the writer emits, parsed
// generically (any property type, arrays compressed with zlib are
// refused with the reason — kiln's writer never emits them, and a
// file that needs them names the gap instead of failing silently).
// ASCII: the text form `Name: prop, prop { children }`, parsed with a
// small recursive parser. Both forms produce the same FbxNode tree,
// and the extraction below runs on the tree, so a file in either form
// lands in the scene the same way.

namespace {

struct FbxProp {
    char code = 0;
    std::vector<uint8_t> raw;  // payload bytes as stored (without the type code)
};

struct FbxTree {
    std::string name;
    std::vector<FbxProp> props;
    std::vector<FbxTree> children;
};

uint32_t fbx_rd_u32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

uint64_t fbx_rd_u64(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v |= static_cast<uint64_t>(p[i]) << (8 * i);
    return v;
}

size_t fbx_prop_size(char code, const uint8_t* p, size_t avail, std::string& err) {
    switch (code) {
        case 'C':
            return 1;
        case 'Y':
            return 2;
        case 'I':
        case 'F':
            return 4;
        case 'D':
        case 'L':
            return 8;
        case 'S':
        case 'R': {
            if (avail < 4) {
                err = "truncated string property";
                return 0;
            }
            return 4 + fbx_rd_u32(p);
        }
        case 'f':
        case 'd':
        case 'l':
        case 'i':
        case 'b': {
            if (avail < 12) {
                err = "truncated array property";
                return 0;
            }
            const uint32_t count = fbx_rd_u32(p);
            const uint32_t enc = fbx_rd_u32(p + 4);
            const uint32_t clen = fbx_rd_u32(p + 8);
            if (enc != 0) {
                err = "zlib-compressed FBX array property is not supported by the cleanroom reader";
                return 0;
            }
            const size_t elem = (code == 'd' || code == 'l') ? 8 : (code == 'b' ? 1 : 4);
            if (clen != count * elem) {
                err = "array property length does not match its element count";
                return 0;
            }
            return 12 + clen;
        }
        default:
            err = std::string("unknown FBX property type '") + code + "'";
            return 0;
    }
}

// Parse one binary node record at `off`. Returns the offset just past
// the record, or 0 with `err` set. A NUL record (13 zero bytes, or an
// endOffset of 0) returns `off` unchanged and sets `is_null`.
// FBX 7.5 (version >= 7500) uses 64-bit node records: endOffset, numProps
// and propsLen are u64 and the record header is 25 bytes instead of 13.
// The reader accepts both; the writer only ever emits 7.4 (32-bit).
size_t fbx_parse_binary_node(const std::vector<uint8_t>& data, size_t off, FbxTree& node,
                             std::string& err, bool& is_null, bool is64) {
    const size_t hsz = is64 ? 25 : 13;
    is_null = false;
    if (off + hsz > data.size()) {
        err = "truncated FBX node record";
        return 0;
    }
    const uint64_t end_offset = is64 ? fbx_rd_u64(data.data() + off) : fbx_rd_u32(data.data() + off);
    const uint64_t num_props = is64 ? fbx_rd_u64(data.data() + off + 8) : fbx_rd_u32(data.data() + off + 4);
    const uint64_t props_len = is64 ? fbx_rd_u64(data.data() + off + 16) : fbx_rd_u32(data.data() + off + 8);
    const uint8_t name_len = data[off + hsz - 1];
    if (end_offset == 0 && num_props == 0 && props_len == 0 && name_len == 0) {
        is_null = true;
        return off;
    }
    if (end_offset < off + hsz || end_offset > data.size()) {
        err = "FBX node endOffset out of range";
        return 0;
    }
    if (off + hsz + name_len > data.size() || off + hsz + name_len + props_len > end_offset) {
        err = "FBX node name/properties out of range";
        return 0;
    }
    node.name.assign(reinterpret_cast<const char*>(data.data() + off + hsz), name_len);
    size_t p = off + hsz + name_len;
    const size_t props_end = p + static_cast<size_t>(props_len);
    for (uint64_t i = 0; i < num_props; ++i) {
        if (p >= props_end) {
            err = "FBX node has fewer properties than declared";
            return 0;
        }
        const char code = static_cast<char>(data[p++]);
        const size_t sz = fbx_prop_size(code, data.data() + p, props_end - p, err);
        if (sz == 0) return 0;
        if (p + sz > props_end) {
            err = "FBX property overruns the property list";
            return 0;
        }
        FbxProp prop;
        prop.code = code;
        prop.raw.assign(data.begin() + static_cast<long>(p),
                        data.begin() + static_cast<long>(p + sz));
        node.props.push_back(std::move(prop));
        p += sz;
    }
    size_t child_off = props_end;
    while (child_off + hsz <= end_offset) {
        bool child_null = false;
        FbxTree child;
        const size_t next = fbx_parse_binary_node(data, child_off, child, err, child_null, is64);
        if (next == 0) return 0;
        if (child_null) break;
        node.children.push_back(std::move(child));
        child_off = next;
    }
    return static_cast<size_t>(end_offset);
}

bool fbx_parse_binary(const std::vector<uint8_t>& data, FbxTree& root, std::string& err) {
    if (data.size() < 27 || std::memcmp(data.data(), "Kaydara FBX Binary  ", 20) != 0) {
        err = "not an FBX binary file (magic mismatch)";
        return false;
    }
    const uint32_t version = fbx_rd_u32(data.data() + 23);
    if (version < 7000 || version > 7500) {
        err = "unsupported FBX binary version " + std::to_string(version) +
              " (cleanroom reader supports 7000..7500)";
        return false;
    }
    const bool is64 = version >= 7500;
    const size_t hsz = is64 ? 25 : 13;
    root.name = "";
    size_t off = 27;
    while (off + hsz <= data.size()) {
        bool is_null = false;
        FbxTree node;
        const size_t next = fbx_parse_binary_node(data, off, node, err, is_null, is64);
        if (next == 0) return false;
        if (is_null) break;
        root.children.push_back(std::move(node));
        off = next;
    }
    return true;
}

// --- ASCII parser ---------------------------------------------------------

struct AsciiParser {
    const std::string& text;
    size_t pos = 0;
    std::string err;

    explicit AsciiParser(const std::string& t) : text(t) {}

    void skip_ws() {
        while (pos < text.size()) {
            const char c = text[pos];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos;
                continue;
            }
            if (c == ';') {  // comment to end of line
                while (pos < text.size() && text[pos] != '\n') ++pos;
                continue;
            }
            break;
        }
    }

    void skip_inline() {
        while (pos < text.size() && (text[pos] == ' ' || text[pos] == '\t')) ++pos;
    }

    bool peek(char c) {
        skip_ws();
        return pos < text.size() && text[pos] == c;
    }

    bool take(char c) {
        skip_ws();
        if (pos < text.size() && text[pos] == c) {
            ++pos;
            return true;
        }
        return false;
    }

    std::string read_name() {
        skip_ws();
        const size_t start = pos;
        while (pos < text.size()) {
            const char c = text[pos];
            // No ':' here: the colon after a node name is its separator
            // ("FBXHeaderExtension: {"), and read_name consuming it made
            // read_node fail with "expected ':' after node name
            // 'FBXHeaderExtension:'" on the writer's own ASCII files.
            // ('::' appears only inside quoted string values, never in
            // a node name.)
            if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' ||
                c == '.' || c == '/')
                ++pos;
            else
                break;
        }
        return text.substr(start, pos - start);
    }

    // Read one property value. Arrays in ASCII are `*N { a: v, v, ... }`.
    bool read_value(FbxProp& prop) {
        skip_ws();
        if (pos >= text.size()) {
            err = "unexpected end of FBX ASCII file in property";
            return false;
        }
        if (text[pos] == '"') {
            ++pos;
            std::string s;
            while (pos < text.size() && text[pos] != '"') {
                if (text[pos] == '\\' && pos + 1 < text.size()) ++pos;
                s.push_back(text[pos++]);
            }
            if (pos >= text.size()) {
                err = "unterminated string in FBX ASCII file";
                return false;
            }
            ++pos;  // closing quote
            prop.code = 'S';
            prop.raw.clear();
            const uint32_t len = static_cast<uint32_t>(s.size());
            for (int i = 0; i < 4; ++i)
                prop.raw.push_back(static_cast<uint8_t>((len >> (8 * i)) & 0xFF));
            prop.raw.insert(prop.raw.end(), s.begin(), s.end());
            return true;
        }
        if (text[pos] == '*') {
            ++pos;
            std::string num;
            while (pos < text.size() && std::isdigit(static_cast<unsigned char>(text[pos])))
                num.push_back(text[pos++]);
            const size_t count = num.empty() ? 0 : static_cast<size_t>(std::stoul(num));
            skip_ws();
            if (!take('{')) {
                err = "expected '{' after array count in FBX ASCII file";
                return false;
            }
            std::vector<double> vals;
            while (true) {
                skip_ws();
                if (pos >= text.size()) {
                    err = "unterminated array in FBX ASCII file";
                    return false;
                }
                if (text[pos] == '}') {
                    ++pos;
                    break;
                }
                if (text[pos] == 'a' && pos + 1 < text.size() && text[pos + 1] == ':') {
                    pos += 2;  // "a:" prefix before the first element
                    continue;
                }
                if (text[pos] == ',') {
                    ++pos;
                    continue;
                }
                const size_t start = pos;
                if (text[pos] == '-' || text[pos] == '+') ++pos;
                while (pos < text.size() &&
                       (std::isdigit(static_cast<unsigned char>(text[pos])) ||
                        text[pos] == '.' || text[pos] == 'e' || text[pos] == 'E' ||
                        text[pos] == '-' || text[pos] == '+'))
                    ++pos;
                if (pos == start) {
                    err = "expected a number in FBX ASCII array";
                    return false;
                }
                vals.push_back(std::stod(text.substr(start, pos - start)));
            }
            // Arrays in ASCII are untyped; the writer's arrays are d
            // (doubles) or i (int32). Rebuild as doubles when any value
            // is non-integral, else int32 — the extractor reads both.
            bool all_int = true;
            for (double v : vals)
                if (std::fabs(v - std::round(v)) > 1e-9) all_int = false;
            prop.raw.clear();
            auto put_u32 = [&](uint32_t v) {
                for (int i = 0; i < 4; ++i)
                    prop.raw.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xFF));
            };
            if (all_int && vals.size() == count) {
                prop.code = 'i';
                put_u32(static_cast<uint32_t>(vals.size()));
                put_u32(0);
                put_u32(static_cast<uint32_t>(vals.size() * 4));
                for (double v : vals) {
                    const int32_t iv = static_cast<int32_t>(std::llround(v));
                    uint32_t u;
                    std::memcpy(&u, &iv, 4);
                    put_u32(u);
                }
            } else {
                prop.code = 'd';
                put_u32(static_cast<uint32_t>(vals.size()));
                put_u32(0);
                put_u32(static_cast<uint32_t>(vals.size() * 8));
                for (double v : vals) {
                    uint64_t u;
                    std::memcpy(&u, &v, 8);
                    for (int i = 0; i < 8; ++i)
                        prop.raw.push_back(static_cast<uint8_t>((u >> (8 * i)) & 0xFF));
                }
            }
            return true;
        }
        // Bare number: integer when it has no '.'/'e', else double.
        const size_t start = pos;
        if (text[pos] == '-' || text[pos] == '+') ++pos;
        bool is_double = false;
        while (pos < text.size() &&
               (std::isdigit(static_cast<unsigned char>(text[pos])) || text[pos] == '.' ||
                text[pos] == 'e' || text[pos] == 'E' || text[pos] == '-' || text[pos] == '+')) {
            if (text[pos] == '.' || text[pos] == 'e' || text[pos] == 'E') is_double = true;
            ++pos;
        }
        if (pos == start) {
            err = "expected a property value in FBX ASCII file";
            return false;
        }
        const std::string tok = text.substr(start, pos - start);
        if (is_double) {
            prop.code = 'D';
            const double v = std::stod(tok);
            uint64_t u;
            std::memcpy(&u, &v, 8);
            for (int i = 0; i < 8; ++i)
                prop.raw.push_back(static_cast<uint8_t>((u >> (8 * i)) & 0xFF));
        } else {
            prop.code = 'L';
            const int64_t v = std::stoll(tok);
            uint64_t u = static_cast<uint64_t>(v);
            for (int i = 0; i < 8; ++i)
                prop.raw.push_back(static_cast<uint8_t>((u >> (8 * i)) & 0xFF));
        }
        return true;
    }

    bool read_node(FbxTree& node) {
        node.name = read_name();
        if (node.name.empty()) {
            err = "expected a node name in FBX ASCII file";
            return false;
        }
        if (!take(':')) {
            err = "expected ':' after node name '" + node.name + "'";
            return false;
        }
        // Properties until '{' (children) or end of line. Newlines must
        // NOT be skipped here: a property-less node such as `References:`
        // ends at its newline, and skipping it made the parser read the
        // next node's name ("Definitions") as a property value.
        while (true) {
            skip_inline();
            if (pos >= text.size()) break;
            if (text[pos] == '{' || text[pos] == '\n' || text[pos] == '\r') break;
            FbxProp prop;
            if (!read_value(prop)) return false;
            node.props.push_back(std::move(prop));
            skip_inline();
            if (pos < text.size() && text[pos] == ',') {
                ++pos;
                continue;
            }
            break;
        }
        if (take('{')) {
            while (true) {
                skip_ws();
                if (pos >= text.size()) {
                    err = "unterminated node '" + node.name + "' in FBX ASCII file";
                    return false;
                }
                if (text[pos] == '}') {
                    ++pos;
                    break;
                }
                FbxTree child;
                if (!read_node(child)) return false;
                node.children.push_back(std::move(child));
            }
        }
        return true;
    }
};

bool fbx_parse_ascii(const std::string& text, FbxTree& root, std::string& err) {
    AsciiParser p(text);
    root.name = "";
    while (true) {
        p.skip_ws();
        if (p.pos >= text.size()) break;
        FbxTree node;
        if (!p.read_node(node)) {
            err = p.err;
            return false;
        }
        root.children.push_back(std::move(node));
    }
    return true;
}

// --- Property accessors ---------------------------------------------------

int64_t fbx_prop_int(const FbxProp& p, int64_t def = 0) {
    if (p.code == 'I' && p.raw.size() >= 4) {
        int32_t v;
        std::memcpy(&v, p.raw.data(), 4);
        return v;
    }
    if (p.code == 'L' && p.raw.size() >= 8) {
        int64_t v;
        std::memcpy(&v, p.raw.data(), 8);
        return v;
    }
    if (p.code == 'Y' && p.raw.size() >= 2) {
        int16_t v;
        std::memcpy(&v, p.raw.data(), 2);
        return v;
    }
    if (p.code == 'C' && !p.raw.empty()) return p.raw[0] ? 1 : 0;
    if (p.code == 'D' && p.raw.size() >= 8) {
        double v;
        std::memcpy(&v, p.raw.data(), 8);
        return static_cast<int64_t>(v);
    }
    if (p.code == 'F' && p.raw.size() >= 4) {
        float v;
        std::memcpy(&v, p.raw.data(), 4);
        return static_cast<int64_t>(v);
    }
    return def;
}

double fbx_prop_double(const FbxProp& p, double def = 0.0) {
    if (p.code == 'D' && p.raw.size() >= 8) {
        double v;
        std::memcpy(&v, p.raw.data(), 8);
        return v;
    }
    if (p.code == 'F' && p.raw.size() >= 4) {
        float v;
        std::memcpy(&v, p.raw.data(), 4);
        return v;
    }
    if (p.code == 'I' && p.raw.size() >= 4) {
        int32_t v;
        std::memcpy(&v, p.raw.data(), 4);
        return v;
    }
    if (p.code == 'L' && p.raw.size() >= 8) {
        int64_t v;
        std::memcpy(&v, p.raw.data(), 8);
        return static_cast<double>(v);
    }
    return def;
}

std::string fbx_prop_string(const FbxProp& p, const std::string& def = "") {
    if (p.code != 'S' || p.raw.size() < 4) return def;
    const uint32_t len = fbx_rd_u32(p.raw.data());
    if (4 + len > p.raw.size()) return def;
    return std::string(p.raw.begin() + 4, p.raw.begin() + 4 + len);
}

std::vector<double> fbx_prop_double_array(const FbxProp& p) {
    std::vector<double> out;
    if (p.raw.size() < 12) return out;
    const uint32_t count = fbx_rd_u32(p.raw.data());
    const uint32_t enc = fbx_rd_u32(p.raw.data() + 4);
    if (enc != 0) return out;
    const size_t off = 12;
    if (p.code == 'd') {
        for (uint32_t i = 0; i < count && off + i * 8 + 8 <= p.raw.size(); ++i) {
            double v;
            std::memcpy(&v, p.raw.data() + off + i * 8, 8);
            out.push_back(v);
        }
    } else if (p.code == 'f') {
        for (uint32_t i = 0; i < count && off + i * 4 + 4 <= p.raw.size(); ++i) {
            float v;
            std::memcpy(&v, p.raw.data() + off + i * 4, 4);
            out.push_back(v);
        }
    } else if (p.code == 'i') {
        for (uint32_t i = 0; i < count && off + i * 4 + 4 <= p.raw.size(); ++i) {
            int32_t v;
            std::memcpy(&v, p.raw.data() + off + i * 4, 4);
            out.push_back(v);
        }
    } else if (p.code == 'l') {
        for (uint32_t i = 0; i < count && off + i * 8 + 8 <= p.raw.size(); ++i) {
            int64_t v;
            std::memcpy(&v, p.raw.data() + off + i * 8, 8);
            out.push_back(static_cast<double>(v));
        }
    }
    return out;
}

std::vector<int32_t> fbx_prop_int_array(const FbxProp& p) {
    std::vector<int32_t> out;
    if (p.raw.size() < 12) return out;
    const uint32_t count = fbx_rd_u32(p.raw.data());
    const uint32_t enc = fbx_rd_u32(p.raw.data() + 4);
    if (enc != 0) return out;
    const size_t off = 12;
    if (p.code == 'i') {
        for (uint32_t i = 0; i < count && off + i * 4 + 4 <= p.raw.size(); ++i) {
            int32_t v;
            std::memcpy(&v, p.raw.data() + off + i * 4, 4);
            out.push_back(v);
        }
    } else if (p.code == 'l') {
        for (uint32_t i = 0; i < count && off + i * 8 + 8 <= p.raw.size(); ++i) {
            int64_t v;
            std::memcpy(&v, p.raw.data() + off + i * 8, 8);
            out.push_back(static_cast<int32_t>(v));
        }
    } else if (p.code == 'd') {
        for (uint32_t i = 0; i < count && off + i * 8 + 8 <= p.raw.size(); ++i) {
            double v;
            std::memcpy(&v, p.raw.data() + off + i * 8, 8);
            out.push_back(static_cast<int32_t>(std::llround(v)));
        }
    } else if (p.code == 'f') {
        for (uint32_t i = 0; i < count && off + i * 4 + 4 <= p.raw.size(); ++i) {
            float v;
            std::memcpy(&v, p.raw.data() + off + i * 4, 4);
            out.push_back(static_cast<int32_t>(std::llround(v)));
        }
    }
    return out;
}

const FbxTree* fbx_find(const FbxTree& node, const std::string& name) {
    for (const FbxTree& c : node.children)
        if (c.name == name) return &c;
    return nullptr;
}

// Strip the class prefix from an FBX object name. Binary files store the
// name as name + 0x00 0x01 + class (the opposite order from the ASCII
// "Class::Name" form); accept both, so a file written by any tool reads back.
std::string fbx_strip_class(const std::string& name, const std::string& cls) {
    const std::string sep("\x00\x01", 2);
    const size_t at = name.find(sep);
    if (at != std::string::npos) return name.substr(0, at);
    const std::string asc = cls + "::";
    if (name.rfind(asc, 0) == 0) return name.substr(asc.size());
    return name;
}

std::vector<const FbxTree*> fbx_find_all(const FbxTree& node, const std::string& name) {
    std::vector<const FbxTree*> out;
    for (const FbxTree& c : node.children)
        if (c.name == name) out.push_back(&c);
    return out;
}

// Properties70 value lookup: P entries are (name, type, flags, value...).
bool fbx_p70(const FbxTree& node, const std::string& name, std::vector<double>& nums,
             std::string& str) {
    const FbxTree* props = fbx_find(node, "Properties70");
    if (!props) return false;
    for (const FbxTree& p : props->children) {
        if (p.name != "P" || p.props.size() < 2) continue;
        if (fbx_prop_string(p.props[0]) != name) continue;
        const std::string type = fbx_prop_string(p.props[1]);
        nums.clear();
        str.clear();
        if (type == "KString" || type == "enum") {
            if (p.props.size() >= 5) str = fbx_prop_string(p.props[4]);
            return true;
        }
        for (size_t i = 4; i < p.props.size(); ++i) nums.push_back(fbx_prop_double(p.props[i]));
        return true;
    }
    return false;
}

}  // namespace

int fbx_cleanroom_read(Scene& scene, const std::string& path, std::string& err,
                       std::vector<std::string>& notes) {
    std::vector<uint8_t> bytes;
    if (!read_file_bytes(path, bytes, err)) return -1;
    FbxTree root;
    const bool is_binary = bytes.size() >= 20 &&
                           std::memcmp(bytes.data(), "Kaydara FBX Binary  ", 20) == 0;
    if (is_binary) {
        if (!fbx_parse_binary(bytes, root, err)) return -1;
    } else {
        const std::string text(bytes.begin(), bytes.end());
        if (!fbx_parse_ascii(text, root, err)) return -1;
    }
    const FbxTree* objects = fbx_find(root, "Objects");
    if (!objects) {
        err = "FBX file has no Objects section";
        return -1;
    }
    const FbxTree* conns = fbx_find(root, "Connections");

    // Materials first: id -> material index in the scene.
    std::map<int64_t, int> mat_by_id;
    for (const FbxTree* m : fbx_find_all(*objects, "Material")) {
        if (m->props.empty()) continue;
        const int64_t id = fbx_prop_int(m->props[0]);
        std::string name = m->props.size() > 1 ? fbx_prop_string(m->props[1]) : "";
        name = fbx_strip_class(name, "Material");
        Material mat;
        mat.name = name.empty() ? "Material" : name;
        std::vector<double> nums;
        std::string str;
        if (fbx_p70(*m, "DiffuseColor", nums, str) && nums.size() >= 3) {
            mat.albedo = {static_cast<float>(nums[0]), static_cast<float>(nums[1]),
                          static_cast<float>(nums[2])};
            mat.albedo_space = ColorSpace::Linear;
        }
        if (fbx_p70(*m, "Shininess", nums, str) && !nums.empty()) {
            const double sh = nums[0];
            mat.roughness = sh <= 0.0 ? 1.0f : static_cast<float>(1.0 - std::sqrt(sh / 100.0));
        }
        if (fbx_p70(*m, "Kilnz_Metallic", nums, str) && !nums.empty())
            mat.metallic = static_cast<float>(nums[0]);
        if (fbx_p70(*m, "Kilnz_Roughness", nums, str) && !nums.empty())
            mat.roughness = static_cast<float>(nums[0]);
        if (fbx_p70(*m, "Kilnz_SSS", nums, str) && !nums.empty())
            mat.sss = static_cast<float>(nums[0]);
        if (fbx_p70(*m, "EmissiveFactor", nums, str) && !nums.empty())
            mat.emission = static_cast<float>(nums[0]);
        scene.materials.push_back(mat);
        mat_by_id[id] = static_cast<int>(scene.materials.size()) - 1;
    }

    // Geometries: id -> mesh data.
    struct GeomData {
        std::vector<Vec3> pos;
        std::vector<Vec3> nrm;
        std::vector<Vec2> uv;
        bool has_uv = false;
        std::vector<uint32_t> idx;
    };
    std::map<int64_t, GeomData> geom_by_id;
    for (const FbxTree* g : fbx_find_all(*objects, "Geometry")) {
        if (g->props.empty()) continue;
        const int64_t id = fbx_prop_int(g->props[0]);
        GeomData gd;
        const FbxTree* verts = fbx_find(*g, "Vertices");
        const FbxTree* pvi = fbx_find(*g, "PolygonVertexIndex");
        if (!verts || verts->props.empty() || !pvi || pvi->props.empty()) {
            notes.push_back("geometry " + std::to_string(id) + " has no vertices or indices");
            continue;
        }
        const std::vector<double> v = fbx_prop_double_array(verts->props[0]);
        for (size_t i = 0; i + 2 < v.size(); i += 3)
            gd.pos.push_back({static_cast<float>(v[i]), static_cast<float>(v[i + 1]),
                              static_cast<float>(v[i + 2])});
        const std::vector<int32_t> p = fbx_prop_int_array(pvi->props[0]);
        // PolygonVertexIndex: the last index of each polygon is negated
        // (stored as -(index + 1)). Kiln only writes triangles, but the
        // reader fans any polygon so an assimp-written quad survives.
        std::vector<uint32_t> poly;
        for (int32_t iv : p) {
            if (iv < 0) {
                poly.push_back(static_cast<uint32_t>(-iv - 1));
                if (poly.size() >= 3) {
                    for (size_t k = 1; k + 1 < poly.size(); ++k) {
                        gd.idx.push_back(poly[0]);
                        gd.idx.push_back(poly[k]);
                        gd.idx.push_back(poly[k + 1]);
                    }
                }
                poly.clear();
            } else {
                poly.push_back(static_cast<uint32_t>(iv));
            }
        }
        // LayerElementNormal / LayerElementUV (ByVertice + Direct).
        for (const FbxTree& layer : g->children) {
            if (layer.name != "Layer") continue;
            for (const FbxTree& elem : layer.children) {
                if (elem.name == "LayerElementNormal") {
                    const FbxTree* d = fbx_find(elem, "Normals");
                    if (d && !d->props.empty()) {
                        const std::vector<double> n = fbx_prop_double_array(d->props[0]);
                        for (size_t i = 0; i + 2 < n.size(); i += 3)
                            gd.nrm.push_back({static_cast<float>(n[i]),
                                              static_cast<float>(n[i + 1]),
                                              static_cast<float>(n[i + 2])});
                    }
                } else if (elem.name == "LayerElementUV") {
                    const FbxTree* d = fbx_find(elem, "UV");
                    if (d && !d->props.empty()) {
                        const std::vector<double> u = fbx_prop_double_array(d->props[0]);
                        for (size_t i = 0; i + 1 < u.size(); i += 2)
                            gd.uv.push_back({static_cast<float>(u[i]),
                                             static_cast<float>(u[i + 1])});
                        gd.has_uv = !gd.uv.empty();
                    }
                }
            }
        }
        if (gd.pos.empty() || gd.idx.empty()) {
            notes.push_back("geometry " + std::to_string(id) + " has no usable triangles");
            continue;
        }
        geom_by_id[id] = std::move(gd);
    }

    // Models: id -> (name, transform, geometry id, material id).
    struct ModelData {
        std::string name;
        Vec3 t{0, 0, 0};
        Vec3 r{0, 0, 0};
        Vec3 s{1, 1, 1};
        int64_t geom = -1;
        int64_t mat = -1;
        int64_t parent = -1;
        bool is_root = false;
    };
    std::map<int64_t, ModelData> model_by_id;
    for (const FbxTree* m : fbx_find_all(*objects, "Model")) {
        if (m->props.empty()) continue;
        const int64_t id = fbx_prop_int(m->props[0]);
        ModelData md;
        std::string name = m->props.size() > 1 ? fbx_prop_string(m->props[1]) : "";
        name = fbx_strip_class(name, "Model");
        md.name = name.empty() ? ("Model_" + std::to_string(id)) : name;
        md.is_root = (m->props.size() > 2 && fbx_prop_string(m->props[2]) == "Root");
        std::vector<double> nums;
        std::string str;
        if (fbx_p70(*m, "Lcl Translation", nums, str) && nums.size() >= 3)
            md.t = {static_cast<float>(nums[0]), static_cast<float>(nums[1]),
                    static_cast<float>(nums[2])};
        if (fbx_p70(*m, "Lcl Rotation", nums, str) && nums.size() >= 3)
            md.r = {static_cast<float>(nums[0]), static_cast<float>(nums[1]),
                    static_cast<float>(nums[2])};
        if (fbx_p70(*m, "Lcl Scaling", nums, str) && nums.size() >= 3)
            md.s = {static_cast<float>(nums[0]), static_cast<float>(nums[1]),
                    static_cast<float>(nums[2])};
        model_by_id[id] = md;
    }
    // Connections: geometry->model, material->model, model->model.
    if (conns) {
        for (const FbxTree& c : conns->children) {
            if (c.name != "C" || c.props.size() < 3) continue;
            const std::string type = fbx_prop_string(c.props[0]);
            if (type != "OO") continue;
            const int64_t child = fbx_prop_int(c.props[1]);
            const int64_t parent = fbx_prop_int(c.props[2]);
            if (geom_by_id.count(child) && model_by_id.count(parent)) {
                model_by_id[parent].geom = child;
            } else if (mat_by_id.count(child) && model_by_id.count(parent)) {
                model_by_id[parent].mat = child;
            } else if (model_by_id.count(child) && model_by_id.count(parent)) {
                model_by_id[child].parent = parent;
            }
        }
    }

    int meshes_read = 0;
    std::map<int64_t, int> node_by_model_id;
    for (auto& kv : model_by_id) {
        ModelData& md = kv.second;
        if (md.is_root || md.geom < 0) continue;
        auto git = geom_by_id.find(md.geom);
        if (git == geom_by_id.end()) continue;
        const GeomData& gd = git->second;
        Mesh mesh;
        mesh.name = md.name;
        mesh.positions = gd.pos;
        // Faces from the triangulated index list.
        for (size_t i = 0; i + 2 < gd.idx.size(); i += 3) {
            Face f;
            f.v = {gd.idx[i], gd.idx[i + 1], gd.idx[i + 2]};
            mesh.faces.push_back(f);
        }
        // Corner attributes: normals and UVs per render vertex.
        if (!gd.nrm.empty() || gd.has_uv) {
            mesh.corner_attr.resize(gd.idx.size());
            for (size_t i = 0; i < gd.idx.size(); ++i) {
                const uint32_t vi = gd.idx[i];
                if (vi < gd.nrm.size()) mesh.corner_attr[i].n = gd.nrm[vi];
                if (gd.has_uv && vi < gd.uv.size()) {
                    mesh.corner_attr[i].uv = gd.uv[vi];
                    mesh.corner_attr[i].has_uv = true;
                }
            }
            mesh.has_uv = gd.has_uv;
        }
        mesh_sync_render(mesh);
        scene.meshes.push_back(std::move(mesh));
        const int mi = static_cast<int>(scene.meshes.size()) - 1;
        Node n;
        n.type = NodeType::Mesh;
        n.name = md.name;
        n.translation = md.t;
        n.rotation_deg = md.r;
        n.scale = md.s;
        n.mesh = mi;
        if (md.mat >= 0) {
            auto mit = mat_by_id.find(md.mat);
            if (mit != mat_by_id.end()) n.material = mit->second;
        }
        if (n.material < 0) {
            Material mat;
            mat.name = "Material";
            scene.materials.push_back(mat);
            n.material = static_cast<int>(scene.materials.size()) - 1;
        }
        const int ni = scene.add_node(n);
        node_by_model_id[kv.first] = ni;
        ++meshes_read;
    }
    // Second pass: parent links between imported mesh nodes.
    for (auto& kv : model_by_id) {
        ModelData& md = kv.second;
        if (md.parent < 0) continue;
        auto cit = node_by_model_id.find(kv.first);
        auto pit = node_by_model_id.find(md.parent);
        if (cit != node_by_model_id.end() && pit != node_by_model_id.end())
            scene.nodes[static_cast<size_t>(cit->second)].parent = pit->second;
    }
    if (meshes_read == 0) {
        err = "FBX file contains no mesh geometry kiln can read";
        return -1;
    }
    return meshes_read;
}

// ---------------------------------------------------------------------------
// STEP AP214 + IGES (H15) — faceted subset
// ---------------------------------------------------------------------------
//
// STEP: each triangle becomes an ADVANCED_FACE with a PLANE surface
// and a POLY_LOOP-equivalent EDGE_LOOP of three LINE EDGE_CURVEs, all
// faces gathered into a CLOSED_SHELL / MANIFOLD_SOLID_BREP per mesh.
// Units are millimetres (STEP AP214 convention here is stated in the
// file: SI_UNIT .MILLI. .METRE.). The reader parses exactly this
// faceted subset back into triangles; a NURBS B-rep is refused with
// the reason named, never approximated as faceted.
// IGES: each triangle becomes a type 128 rational B-spline surface,
// degree 1x1, with a degenerate control net (P00, P10, P01, P11=C),
// which is the standard way to carry a planar triangle in IGES.
// Units are millimetres (unit flag 2).

namespace {

std::string step_num(double v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.17g", v);
    return buf;
}

}  // namespace

bool step_write(const Scene& scene, const std::string& path, std::string& err) {
    const std::vector<RenderMesh> meshes = render_meshes(scene);
    if (meshes.empty()) {
        err = "nothing to write: the scene has no mesh nodes";
        return false;
    }
    // Positions are scaled x1000: STEP AP214 files carry millimetres,
    // and kiln's world unit is the metre. The reader divides by 1000.
    std::ostringstream out;
    out << "ISO-10303-21;\nHEADER;\n";
    out << "FILE_DESCRIPTION(('Faceted B-rep exported by Kilnz'), '2;1');\n";
    out << "FILE_NAME('" << path << "', '2026-12-08T00:00:00', ('Kilnz'), ('mem20'), "
        << "'Kilnz cleanroom STEP writer 1.0', '', '');\n";
    out << "FILE_SCHEMA(('AUTOMOTIVE_DESIGN { 1 0 103 1 }'));\n";
    out << "ENDSEC;\nDATA;\n";
    int next_id = 1;
    auto nid = [&]() { return next_id++; };
    // Context entities, in dependency order.
    const int ctx = nid();
    out << "#" << ctx << " = GEOMETRIC_REPRESENTATION_CONTEXT(3);\n";
    const int len_unit = nid();
    out << "#" << len_unit << " = (LENGTH_UNIT() NAMED_UNIT(*) SI_UNIT(.MILLI., .METRE.));\n";
    const int ang_unit = nid();
    out << "#" << ang_unit << " = (NAMED_UNIT(*) PLANE_ANGLE_UNIT() SI_UNIT($, .RADIAN.));\n";
    const int unit_ctx = nid();
    out << "#" << unit_ctx << " = GLOBAL_UNIT_ASSIGNED_CONTEXT((#" << len_unit << ", #"
        << ang_unit << "), (#" << ctx << "));\n";
    const int unc_len = nid();
    out << "#" << unc_len << " = UNCERTAINTY_MEASURE_WITH_UNIT(LENGTH_MEASURE(1.0E-2), #"
        << len_unit << ", 'distance accuracy value', '');\n";
    const int unc_ang = nid();
    out << "#" << unc_ang
        << " = UNCERTAINTY_MEASURE_WITH_UNIT(PLANE_ANGLE_MEASURE(1.74532925199433E-4), #"
        << ang_unit << ", 'angular accuracy value', '');\n";
    const int unc_ctx = nid();
    out << "#" << unc_ctx << " = GLOBAL_UNCERTAINTY_ASSIGNED_CONTEXT((#" << ctx << "), (#"
        << unc_len << ", #" << unc_ang << "));\n";
    (void)unit_ctx;
    (void)unc_ctx;

    for (const RenderMesh& rm : meshes) {
        // Dedupe vertices by exact position (the render mesh already
        // welds, so shared corners share bits).
        std::map<std::tuple<float, float, float>, int> point_ids;  // position -> CARTESIAN_POINT id
        std::map<std::tuple<float, float, float>, int> vpoint_ids;  // position -> VERTEX_POINT id
        std::map<std::tuple<float, float, float>, Vec3> pos_of;
        auto vertex_point = [&](const Vec3& p) {
            const auto key = std::make_tuple(p.x, p.y, p.z);
            auto it = vpoint_ids.find(key);
            if (it != vpoint_ids.end()) return it->second;
            const int pid = nid();
            const int vpid = nid();
            point_ids[key] = pid;
            vpoint_ids[key] = vpid;
            pos_of[key] = p;
            out << "#" << pid << " = CARTESIAN_POINT('', (" << step_num(p.x) << ", "
                << step_num(p.y) << ", " << step_num(p.z) << "));\n";
            out << "#" << vpid << " = VERTEX_POINT('', #" << pid << ");\n";
            return vpid;
        };
        // A LINE's direction is a DIRECTION entity; dedupe those too.
        std::map<std::tuple<float, float, float>, int> dir_ids;
        auto direction = [&](const Vec3& d) {
            const auto key = std::make_tuple(d.x, d.y, d.z);
            auto it = dir_ids.find(key);
            if (it != dir_ids.end()) return it->second;
            const int did = nid();
            dir_ids[key] = did;
            out << "#" << did << " = DIRECTION('', (" << step_num(d.x) << ", "
                << step_num(d.y) << ", " << step_num(d.z) << "));\n";
            return did;
        };
        std::vector<int> face_ids;
        for (size_t i = 0; i + 2 < rm.idx.size(); i += 3) {
            Vec3 tri[3];
            for (int k = 0; k < 3; ++k) tri[k] = rm.pos[rm.idx[i + k]] * 1000.0f;
            const int vp[3] = {vertex_point(tri[0]), vertex_point(tri[1]),
                               vertex_point(tri[2])};
            // Face normal and reference direction from the triangle.
            Vec3 n{0, 0, 1};
            {
                const Vec3 u{tri[1].x - tri[0].x, tri[1].y - tri[0].y, tri[1].z - tri[0].z};
                const Vec3 v{tri[2].x - tri[0].x, tri[2].y - tri[0].y, tri[2].z - tri[0].z};
                n = {u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
                const float len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
                if (len > 1e-9f) {
                    n.x /= len;
                    n.y /= len;
                    n.z /= len;
                }
            }
            Vec3 ref{tri[1].x - tri[0].x, tri[1].y - tri[0].y, tri[1].z - tri[0].z};
            const float rlen = std::sqrt(ref.x * ref.x + ref.y * ref.y + ref.z * ref.z);
            if (rlen < 1e-9f) ref = {1, 0, 0};
            else {
                ref.x /= rlen;
                ref.y /= rlen;
                ref.z /= rlen;
            }
            const int loc = nid();
            out << "#" << loc << " = CARTESIAN_POINT('', (" << step_num(tri[0].x) << ", "
                << step_num(tri[0].y) << ", " << step_num(tri[0].z) << "));\n";
            const int placement = nid();
            out << "#" << placement << " = AXIS2_PLACEMENT_3D('', #" << loc << ", #"
                << direction(n) << ", #" << direction(ref) << ");\n";
            const int plane = nid();
            out << "#" << plane << " = PLANE('', #" << placement << ");\n";
            std::vector<int> oriented;
            for (int k = 0; k < 3; ++k) {
                const Vec3& a = tri[k];
                const Vec3& b = tri[(k + 1) % 3];
                Vec3 d{b.x - a.x, b.y - a.y, b.z - a.z};
                const float dlen = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
                if (dlen < 1e-9f) d = {1, 0, 0};
                else {
                    d.x /= dlen;
                    d.y /= dlen;
                    d.z /= dlen;
                }
                const int line = nid();
                // LINE takes the start point (a CARTESIAN_POINT) and a
                // direction; the point here is a fresh one at the edge
                // start, so the entity is self-contained.
                const int lp = nid();
                out << "#" << lp << " = CARTESIAN_POINT('', (" << step_num(a.x) << ", "
                    << step_num(a.y) << ", " << step_num(a.z) << "));\n";
                out << "#" << line << " = LINE('', #" << lp << ", #" << direction(d) << ");\n";
                const int edge = nid();
                out << "#" << edge << " = EDGE_CURVE('', #" << vp[k] << ", #" << vp[(k + 1) % 3]
                    << ", #" << line << ", .T.);\n";
                const int oe = nid();
                out << "#" << oe << " = ORIENTED_EDGE('', *, *, #" << edge << ", .T.);\n";
                oriented.push_back(oe);
            }
            const int loop = nid();
            out << "#" << loop << " = EDGE_LOOP('', (#" << oriented[0] << ", #" << oriented[1]
                << ", #" << oriented[2] << "));\n";
            const int bound = nid();
            out << "#" << bound << " = FACE_OUTER_BOUND('', #" << loop << ", .T.);\n";
            const int face = nid();
            out << "#" << face << " = ADVANCED_FACE('', (#" << bound << "), #" << plane
                << ", .T.);\n";
            face_ids.push_back(face);
        }
        const int shell = nid();
        out << "#" << shell << " = CLOSED_SHELL('', (";
        for (size_t i = 0; i < face_ids.size(); ++i) out << (i ? ", #" : "#") << face_ids[i];
        out << "));\n";
        const int brep = nid();
        out << "#" << brep << " = MANIFOLD_SOLID_BREP('" << rm.name << "', #" << shell << ");\n";
        const int rep = nid();
        out << "#" << rep << " = ADVANCED_BREP_SHAPE_REPRESENTATION('" << rm.name << "', (#"
            << brep << "), #" << ctx << ");\n";
        const int product = nid();
        out << "#" << product << " = PRODUCT('" << rm.name << "', '" << rm.name << "', $, $);\n";
        const int formation = nid();
        out << "#" << formation << " = PRODUCT_DEFINITION_FORMATION('', $, #" << product
            << ");\n";
        const int definition = nid();
        out << "#" << definition << " = PRODUCT_DEFINITION('design', '', #" << formation
            << ", #" << ctx << ");\n";
        const int pds = nid();
        out << "#" << pds << " = PRODUCT_DEFINITION_SHAPE('', '', #" << definition << ");\n";
        out << "#" << nid() << " = SHAPE_DEFINITION_REPRESENTATION(#" << pds << ", #" << rep
            << ");\n";
    }
    out << "ENDSEC;\nEND-ISO-10303-21;\n";
    const std::string text = out.str();
    std::vector<uint8_t> bytes(text.begin(), text.end());
    return write_file_bytes(path, bytes, err);
}

// --- STEP reader ----------------------------------------------------------
//
// Parses the faceted subset: CARTESIAN_POINT, VERTEX_POINT, LINE,
// EDGE_CURVE, ORIENTED_EDGE, EDGE_LOOP, FACE_OUTER_BOUND,
// ADVANCED_FACE, CLOSED_SHELL, MANIFOLD_SOLID_BREP. A file whose
// faces reference B-spline or other non-planar surfaces is refused
// with the reason named.

namespace {

struct StepEntity {
    std::string type;
    std::string body;  // text between the parens, without the outer parens
};

// Split a STEP DATA section into id -> entity. Handles multi-line
// entities (a statement ends with ';').
bool step_parse_entities(const std::string& text, std::map<int, StepEntity>& out,
                         std::string& err) {
    const size_t data = text.find("DATA;");
    if (data == std::string::npos) {
        err = "STEP file has no DATA section";
        return false;
    }
    const size_t end = text.find("ENDSEC;", data);
    const std::string body = text.substr(data + 5, (end == std::string::npos ? text.size() : end) - (data + 5));
    size_t pos = 0;
    while (pos < body.size()) {
        // Skip whitespace and comments (/* ... */).
        while (pos < body.size() && std::isspace(static_cast<unsigned char>(body[pos]))) ++pos;
        if (pos + 1 < body.size() && body[pos] == '/' && body[pos + 1] == '*') {
            const size_t close = body.find("*/", pos + 2);
            if (close == std::string::npos) break;
            pos = close + 2;
            continue;
        }
        if (pos >= body.size() || body[pos] != '#') break;
        ++pos;
        size_t id_start = pos;
        while (pos < body.size() && std::isdigit(static_cast<unsigned char>(body[pos]))) ++pos;
        if (pos == id_start) {
            err = "STEP entity without an id";
            return false;
        }
        const int id = std::stoi(body.substr(id_start, pos - id_start));
        while (pos < body.size() && std::isspace(static_cast<unsigned char>(body[pos]))) ++pos;
        if (pos >= body.size() || body[pos] != '=') {
            err = "STEP entity #" + std::to_string(id) + " has no '='";
            return false;
        }
        ++pos;
        while (pos < body.size() && std::isspace(static_cast<unsigned char>(body[pos]))) ++pos;
        // Complex entity instances start with '('.
        std::string stmt;
        if (pos < body.size() && body[pos] == '(') {
            int depth = 0;
            while (pos < body.size()) {
                const char c = body[pos++];
                stmt.push_back(c);
                if (c == '(') ++depth;
                if (c == ')') {
                    if (--depth == 0) break;
                }
                if (c == ';' && depth == 0) break;
            }
            // A complex instance has no single type; skip it.
            while (pos < body.size() && body[pos] != ';') ++pos;
            if (pos < body.size()) ++pos;
            continue;
        }
        const size_t type_start = pos;
        while (pos < body.size() &&
               (std::isalnum(static_cast<unsigned char>(body[pos])) || body[pos] == '_'))
            ++pos;
        const std::string type = body.substr(type_start, pos - type_start);
        // Body runs to the matching close paren, then ';'.
        int depth = 0;
        size_t bstart = pos;
        while (pos < body.size()) {
            const char c = body[pos];
            if (c == '(') ++depth;
            if (c == ')') {
                --depth;
                if (depth == 0) {
                    ++pos;
                    break;
                }
            }
            if (c == ';' && depth == 0) break;
            ++pos;
        }
        std::string b = body.substr(bstart, pos - bstart);
        // Strip the outer parens.
        if (!b.empty() && b.front() == '(' && b.back() == ')') b = b.substr(1, b.size() - 2);
        while (pos < body.size() && body[pos] != ';') ++pos;
        if (pos < body.size()) ++pos;
        StepEntity e;
        e.type = type;
        e.body = b;
        out[id] = e;
    }
    return true;
}

// Top-level comma split that respects nested parens and quotes.
std::vector<std::string> step_split_top(const std::string& s) {
    std::vector<std::string> parts;
    int depth = 0;
    bool in_str = false;
    size_t start = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '\'') in_str = !in_str;
        if (in_str) continue;
        if (c == '(') ++depth;
        if (c == ')') --depth;
        if (c == ',' && depth == 0) {
            parts.push_back(s.substr(start, i - start));
            start = i + 1;
        }
    }
    parts.push_back(s.substr(start));
    return parts;
}

std::string step_trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

bool step_ref(const std::string& s, int& id) {
    const std::string t = step_trim(s);
    if (t.empty() || t[0] != '#') return false;
    size_t i = 1;
    while (i < t.size() && std::isdigit(static_cast<unsigned char>(t[i]))) ++i;
    if (i == 1) return false;
    id = std::stoi(t.substr(1, i - 1));
    return true;
}

bool step_num_list(const std::string& s, std::vector<double>& nums) {
    // A parenthesised list of numbers, e.g. "(1.0, 2.0, 3.0)".
    const std::string t = step_trim(s);
    if (t.size() < 2 || t.front() != '(' || t.back() != ')') return false;
    for (const std::string& part : step_split_top(t.substr(1, t.size() - 2))) {
        try {
            nums.push_back(std::stod(step_trim(part)));
        } catch (...) {
            return false;
        }
    }
    return true;
}

bool step_ref_list(const std::string& s, std::vector<int>& ids) {
    const std::string t = step_trim(s);
    if (t.size() < 2 || t.front() != '(' || t.back() != ')') return false;
    for (const std::string& part : step_split_top(t.substr(1, t.size() - 2))) {
        int id = 0;
        if (!step_ref(part, id)) return false;
        ids.push_back(id);
    }
    return true;
}

}  // namespace

int step_read(Scene& scene, const std::string& path, std::string& err,
              std::vector<std::string>& notes) {
    std::vector<uint8_t> bytes;
    if (!read_file_bytes(path, bytes, err)) return -1;
    const std::string text(bytes.begin(), bytes.end());
    if (text.find("ISO-10303-21;") == std::string::npos) {
        err = "not a STEP file (missing ISO-10303-21 header)";
        return -1;
    }
    std::map<int, StepEntity> entities;
    if (!step_parse_entities(text, entities, err)) return -1;
    // CARTESIAN_POINT id -> position (mm in the file).
    std::map<int, Vec3> points;
    for (const auto& kv : entities) {
        if (kv.second.type != "CARTESIAN_POINT") continue;
        const std::vector<std::string> parts = step_split_top(kv.second.body);
        if (parts.size() < 2) continue;
        std::vector<double> nums;
        if (!step_num_list(parts[1], nums) || nums.size() < 3) continue;
        points[kv.first] = {static_cast<float>(nums[0]), static_cast<float>(nums[1]),
                            static_cast<float>(nums[2])};
    }
    // VERTEX_POINT id -> CARTESIAN_POINT id.
    std::map<int, int> vertex_point;
    for (const auto& kv : entities) {
        if (kv.second.type != "VERTEX_POINT") continue;
        const std::vector<std::string> parts = step_split_top(kv.second.body);
        if (parts.size() < 2) continue;
        int pid = 0;
        if (step_ref(parts[1], pid)) vertex_point[kv.first] = pid;
    }
    // EDGE_CURVE id -> (start vertex point, end vertex point).
    std::map<int, std::pair<int, int>> edge_curve;
    for (const auto& kv : entities) {
        if (kv.second.type != "EDGE_CURVE") continue;
        const std::vector<std::string> parts = step_split_top(kv.second.body);
        if (parts.size() < 4) continue;
        int a = 0, b = 0;
        if (step_ref(parts[1], a) && step_ref(parts[2], b)) edge_curve[kv.first] = {a, b};
    }
    // ORIENTED_EDGE id -> (edge curve id, orientation).
    std::map<int, std::pair<int, bool>> oriented_edge;
    for (const auto& kv : entities) {
        if (kv.second.type != "ORIENTED_EDGE") continue;
        const std::vector<std::string> parts = step_split_top(kv.second.body);
        if (parts.size() < 4) continue;
        int e = 0;
        if (!step_ref(parts[3], e)) continue;
        const std::string orient = step_trim(parts.back());
        oriented_edge[kv.first] = {e, orient != ".F."};
    }
    // EDGE_LOOP id -> ordered vertex-point ids.
    std::map<int, std::vector<int>> loops;
    for (const auto& kv : entities) {
        if (kv.second.type != "EDGE_LOOP") continue;
        const std::vector<std::string> parts = step_split_top(kv.second.body);
        if (parts.size() < 2) continue;
        std::vector<int> oe_ids;
        if (!step_ref_list(parts[1], oe_ids)) continue;
        std::vector<int> vps;
        for (int oe_id : oe_ids) {
            auto oit = oriented_edge.find(oe_id);
            if (oit == oriented_edge.end()) continue;
            auto eit = edge_curve.find(oit->second.first);
            if (eit == edge_curve.end()) continue;
            const auto& ends = eit->second;
            if (oit->second.second) {
                if (vps.empty() || vps.back() != ends.first) vps.push_back(ends.first);
                vps.push_back(ends.second);
            } else {
                if (vps.empty() || vps.back() != ends.second) vps.push_back(ends.second);
                vps.push_back(ends.first);
            }
        }
        // Drop the closing repeat of the first vertex.
        if (vps.size() > 1 && vps.front() == vps.back()) vps.pop_back();
        loops[kv.first] = vps;
    }
    // ADVANCED_FACE -> FACE_OUTER_BOUND -> EDGE_LOOP -> triangles.
    // Map loop id -> face (via FACE_OUTER_BOUND then ADVANCED_FACE).
    std::map<int, int> bound_loop;
    for (const auto& kv : entities) {
        if (kv.second.type != "FACE_OUTER_BOUND" && kv.second.type != "FACE_BOUND") continue;
        const std::vector<std::string> parts = step_split_top(kv.second.body);
        if (parts.size() < 2) continue;
        int loop = 0;
        if (step_ref(parts[1], loop)) bound_loop[kv.first] = loop;
    }
    struct FaceInfo {
        int bound = -1;
        std::string surface_type;
        int surface = -1;
    };
    std::map<int, FaceInfo> face_info;
    for (const auto& kv : entities) {
        if (kv.second.type != "ADVANCED_FACE") continue;
        const std::vector<std::string> parts = step_split_top(kv.second.body);
        if (parts.size() < 3) continue;
        std::vector<int> bounds;
        if (!step_ref_list(parts[1], bounds) || bounds.empty()) continue;
        FaceInfo fi;
        fi.bound = bounds[0];
        int surf = 0;
        if (step_ref(parts[2], surf)) {
            fi.surface = surf;
            auto sit = entities.find(surf);
            if (sit != entities.end()) fi.surface_type = sit->second.type;
        }
        face_info[kv.first] = fi;
    }
    // CLOSED_SHELL -> face ids -> MANIFOLD_SOLID_BREP -> mesh name.
    std::map<int, std::vector<int>> shells;
    for (const auto& kv : entities) {
        if (kv.second.type != "CLOSED_SHELL") continue;
        const std::vector<std::string> parts = step_split_top(kv.second.body);
        if (parts.size() < 2) continue;
        std::vector<int> fids;
        if (step_ref_list(parts[1], fids)) shells[kv.first] = fids;
    }
    std::map<int, std::pair<std::string, int>> breps;  // brep id -> (name, shell id)
    for (const auto& kv : entities) {
        if (kv.second.type != "MANIFOLD_SOLID_BREP") continue;
        const std::vector<std::string> parts = step_split_top(kv.second.body);
        if (parts.size() < 2) continue;
        std::string name = step_trim(parts[0]);
        if (name.size() >= 2 && name.front() == '\'' && name.back() == '\'')
            name = name.substr(1, name.size() - 2);
        int shell = 0;
        if (step_ref(parts[1], shell)) breps[kv.first] = {name, shell};
    }
    int meshes_read = 0;
    for (const auto& kv : breps) {
        const std::string& name = kv.second.first;
        auto sit = shells.find(kv.second.second);
        if (sit == shells.end()) continue;
        Mesh mesh;
        mesh.name = name.empty() ? "StepMesh" : name;
        std::map<std::tuple<float, float, float>, uint32_t> vert_index;
        auto add_vert = [&](const Vec3& p) {
            const auto key = std::make_tuple(p.x, p.y, p.z);
            auto it = vert_index.find(key);
            if (it != vert_index.end()) return it->second;
            const uint32_t idx = static_cast<uint32_t>(mesh.positions.size());
            mesh.positions.push_back(p);
            vert_index[key] = idx;
            return idx;
        };
        int tris = 0;
        for (int fid : sit->second) {
            auto fit = face_info.find(fid);
            if (fit == face_info.end()) continue;
            if (fit->second.surface_type != "PLANE") {
                notes.push_back("STEP face #" + std::to_string(fid) + " uses " +
                                fit->second.surface_type +
                                " (not a planar face); the faceted reader skips it");
                continue;
            }
            auto bit = bound_loop.find(fit->second.bound);
            if (bit == bound_loop.end()) continue;
            auto lit = loops.find(bit->second);
            if (lit == loops.end()) continue;
            std::vector<Vec3> poly;
            for (int vp : lit->second) {
                auto vit = vertex_point.find(vp);
                if (vit == vertex_point.end()) continue;
                auto pit = points.find(vit->second);
                if (pit == points.end()) continue;
                // File units are mm; kiln's world unit is the metre.
                poly.push_back(pit->second * 0.001f);
            }
            if (poly.size() < 3) continue;
            for (size_t k = 1; k + 1 < poly.size(); ++k) {
                Face f;
                f.v = {add_vert(poly[0]), add_vert(poly[k]), add_vert(poly[k + 1])};
                mesh.faces.push_back(f);
                ++tris;
            }
        }
        if (tris == 0) continue;
        mesh_sync_render(mesh);
        scene.meshes.push_back(std::move(mesh));
        const int mi = static_cast<int>(scene.meshes.size()) - 1;
        Material mat;
        mat.name = "Material";
        scene.materials.push_back(mat);
        Node n;
        n.type = NodeType::Mesh;
        n.name = mesh.name;
        n.mesh = mi;
        n.material = static_cast<int>(scene.materials.size()) - 1;
        scene.add_node(n);
        ++meshes_read;
    }
    if (meshes_read == 0) {
        err = "STEP file contains no faceted solid kiln can read (faces must be planar ADVANCED_FACE)";
        return -1;
    }
    return meshes_read;
}

// ---------------------------------------------------------------------------
// IGES (H15) — type 128 rational B-spline surfaces, degree 1x1
// ---------------------------------------------------------------------------
//
// One type 128 entity per triangle, control net (P00, P10, P01, P11)
// = (A, B, C, C): the degenerate quad is the standard way to carry a
// planar triangle in IGES. Positions are millimetres (unit flag 2),
// so the reader divides by 1000. The file is the fixed 80-column
// form: Start, Global, Directory (two lines per entity), Parameter,
// Terminate.

namespace {

std::string iges_pad80(const std::string& data, char section, int seq) {
    std::string line = data;
    if (line.size() > 72) line = line.substr(0, 72);
    line.resize(72, ' ');
    line.push_back(section);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%7d", seq);
    line += buf;
    line.push_back('\n');
    return line;
}

std::string iges_hollerith(const std::string& s) {
    return std::to_string(s.size()) + "H" + s;
}

std::string iges_num(double v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.15g", v);
    return buf;
}

}  // namespace

bool iges_write(const Scene& scene, const std::string& path, std::string& err) {
    const std::vector<RenderMesh> meshes = render_meshes(scene);
    if (meshes.empty()) {
        err = "nothing to write: the scene has no mesh nodes";
        return false;
    }
    int total_tris = 0;
    for (const RenderMesh& rm : meshes) total_tris += static_cast<int>(rm.idx.size()) / 3;
    if (total_tris == 0) {
        err = "nothing to write: the scene has no triangles";
        return false;
    }
    std::string out;
    // Start section.
    out += iges_pad80("Kilnz cleanroom IGES writer 1.0 - faceted triangles as type 128", 'S', 1);
    out += iges_pad80("rational B-spline surfaces, degree 1x1, units millimetres", 'S', 2);
    // Global section: 25 parameters, Hollerith strings where needed.
    std::string global = "1H,,1H;,";
    global += iges_hollerith("Kilnz") + ",";
    global += iges_hollerith(path) + ",";
    global += iges_hollerith("Kilnz 1.0") + ",";
    global += iges_hollerith("1.0") + ",";
    global += "32,38,7,308,15,";
    global += iges_hollerith("Kilnz") + ",";
    global += "1.0,2,";
    global += iges_hollerith("MM") + ",";
    global += "1,0.0,20261208.000000,0.001,1000.0,";
    global += iges_hollerith("Kilnz") + ",";
    global += iges_hollerith("mem20") + ",";
    global += "11,0,20261208.000000;";
    // Wrap the global section at 72 columns.
    {
        size_t pos = 0;
        int seq = 1;
        while (pos < global.size()) {
            const size_t take = std::min<size_t>(72, global.size() - pos);
            out += iges_pad80(global.substr(pos, take), 'G', seq++);
            pos += take;
        }
    }
    // Parameter data per entity, built first so the directory section
    // can point at it.
    struct IgesEntity {
        std::string params;  // full parameter text, ends with ';'
        int form = 0;
    };
    std::vector<IgesEntity> entities;
    for (const RenderMesh& rm : meshes) {
        for (size_t i = 0; i + 2 < rm.idx.size(); i += 3) {
            Vec3 tri[3];
            for (int k = 0; k < 3; ++k) tri[k] = rm.pos[rm.idx[i + k]] * 1000.0f;
            // Control net: P00=A, P10=B, P01=C, P11=C.
            const Vec3 cp[4] = {tri[0], tri[1], tri[2], tri[2]};
            std::ostringstream p;
            p << "128,2,2,1,1,";
            p << "0.0,0.0,1.0,1.0,";
            p << "0.0,0.0,1.0,1.0,";
            p << "1.0,1.0,1.0,1.0,";
            for (int k = 0; k < 4; ++k)
                p << iges_num(cp[k].x) << "," << iges_num(cp[k].y) << "," << iges_num(cp[k].z)
                  << ",";
            p << "0.0,1.0,0.0,1.0;";
            entities.push_back({p.str(), 0});
        }
    }
    // Directory section: two lines per entity. The parameter pointer
    // is the P-section sequence number of the entity's first line.
    // P lines are 64 data columns; count lines per entity first.
    std::vector<std::vector<std::string>> p_lines;
    for (const IgesEntity& e : entities) {
        std::vector<std::string> lines;
        size_t pos = 0;
        while (pos < e.params.size()) {
            const size_t take = std::min<size_t>(64, e.params.size() - pos);
            lines.push_back(e.params.substr(pos, take));
            pos += take;
        }
        p_lines.push_back(lines);
    }
    int p_seq = 1;
    std::vector<int> p_first;
    for (const auto& lines : p_lines) {
        p_first.push_back(p_seq);
        p_seq += static_cast<int>(lines.size());
    }
    const int total_p_lines = p_seq - 1;
    for (size_t ei = 0; ei < entities.size(); ++ei) {
        char d1[81], d2[81];
        // Line 1: type, param pointer, structure, line font, level,
        // view, transform, label display, status, seq.
        std::snprintf(d1, sizeof(d1), "%8d%8d%8d%8d%8d%8d%8d%8d%8d", 128, p_first[ei], 0, 0, 0,
                      0, 0, 0, 0);
        out += iges_pad80(std::string(d1), 'D', static_cast<int>(ei * 2 + 1));
        // Line 2: type, line weight, color, param line count, form,
        // reserved, reserved, label, subscript, seq.
        std::snprintf(d2, sizeof(d2), "%8d%8d%8d%8d%8d%8d%8d%8d%8d", 128, 0, 0,
                      static_cast<int>(p_lines[ei].size()), entities[ei].form, 0, 0, 0, 0);
        out += iges_pad80(std::string(d2), 'D', static_cast<int>(ei * 2 + 2));
    }
    // Parameter section.
    {
        int seq = 1;
        for (size_t ei = 0; ei < p_lines.size(); ++ei) {
            for (const std::string& chunk : p_lines[ei]) {
                std::string line = chunk;
                line.resize(64, ' ');
                char buf[16];
                std::snprintf(buf, sizeof(buf), "%8d", static_cast<int>(ei * 2 + 1));
                line += buf;
                // Column 73 is the section letter. It was omitted here,
                // so P lines carried a blank there and the reader (which
                // splits sections on that column) found no parameter
                // section and refused the writer's own output.
                line.push_back('P');
                std::snprintf(buf, sizeof(buf), "%7d", seq++);
                line += buf;
                line.push_back('\n');
                out += line;
            }
        }
    }
    // Terminate section.
    {
        std::ostringstream t;
        t << "S" << std::setw(7) << 2 << "G" << std::setw(7) << 1 << "D" << std::setw(7)
          << entities.size() * 2 << "P" << std::setw(7) << total_p_lines;
        out += iges_pad80(t.str(), 'T', 1);
    }
    std::vector<uint8_t> bytes(out.begin(), out.end());
    return write_file_bytes(path, bytes, err);
}

int iges_read(Scene& scene, const std::string& path, std::string& err,
              std::vector<std::string>& notes) {
    std::vector<uint8_t> bytes;
    if (!read_file_bytes(path, bytes, err)) return -1;
    const std::string text(bytes.begin(), bytes.end());
    // Split into 80-column lines by section letter at column 73.
    std::vector<std::string> d_lines, p_lines;
    std::string global_text;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (line.size() < 73) continue;
        const char sec = line[72];
        const std::string data = line.substr(0, 72);
        if (sec == 'D') d_lines.push_back(data);
        if (sec == 'P') p_lines.push_back(line.substr(0, 64));
        if (sec == 'G') global_text += data;
    }
    if (d_lines.empty() || p_lines.empty()) {
        err = "not an IGES file (no directory or parameter section)";
        return -1;
    }
    // Unit flag is global parameter 14; 2 = mm (kiln writes mm).
    double unit_scale = 0.001;
    {
        // Global parameters are comma-separated; Hollerith strings
        // contain commas, so split carefully: walk and skip nH<string>.
        std::vector<std::string> params;
        size_t pos = 0;
        while (pos < global_text.size()) {
            // Skip spaces.
            while (pos < global_text.size() && global_text[pos] == ' ') ++pos;
            if (pos >= global_text.size()) break;
            if (std::isdigit(static_cast<unsigned char>(global_text[pos]))) {
                size_t h = global_text.find('H', pos);
                if (h != std::string::npos) {
                    const int n = std::stoi(global_text.substr(pos, h - pos));
                    params.push_back(global_text.substr(h + 1, static_cast<size_t>(n)));
                    pos = h + 1 + static_cast<size_t>(n);
                    if (pos < global_text.size() && global_text[pos] == ',') ++pos;
                    continue;
                }
            }
            const size_t comma = global_text.find(',', pos);
            const size_t semi = global_text.find(';', pos);
            size_t end = std::string::npos;
            if (comma != std::string::npos) end = comma;
            if (semi != std::string::npos && (end == std::string::npos || semi < end))
                end = semi;
            if (end == std::string::npos) break;
            params.push_back(global_text.substr(pos, end - pos));
            pos = end + 1;
            if (global_text[end] == ';') break;
        }
        if (params.size() >= 14) {
            try {
                const int flag = std::stoi(params[13]);
                // 1 inch, 2 mm, 6 m, 10 cm, 11 microinch.
                if (flag == 1) unit_scale = 0.0254;
                else if (flag == 2) unit_scale = 0.001;
                else if (flag == 6) unit_scale = 1.0;
                else if (flag == 10) unit_scale = 0.01;
                else {
                    notes.push_back("IGES unit flag " + std::to_string(flag) +
                                    " is not one kiln converts; treating coordinates as mm");
                    unit_scale = 0.001;
                }
            } catch (...) {
                notes.push_back("IGES global section did not parse; treating coordinates as mm");
            }
        }
    }
    // Directory entries: pairs of lines. Line 1 fields are 8 columns
    // each: type (0-8), param pointer (8-16), ... Line 2: type, weight,
    // color, param line count (24-32), form (32-40), ...
    struct DirEntry {
        int type = 0;
        int param_ptr = 0;
        int param_lines = 0;
    };
    std::vector<DirEntry> entries;
    for (size_t i = 0; i + 1 < d_lines.size(); i += 2) {
        DirEntry e;
        auto field = [&](const std::string& l, size_t off) {
            if (off + 8 > l.size()) return 0;
            try {
                return std::stoi(l.substr(off, 8));
            } catch (...) {
                return 0;
            }
        };
        e.type = field(d_lines[i], 0);
        e.param_ptr = field(d_lines[i], 8);
        e.param_lines = field(d_lines[i + 1], 24);
        entries.push_back(e);
    }
    Mesh mesh;
    mesh.name = "IgesMesh";
    std::map<std::tuple<float, float, float>, uint32_t> vert_index;
    auto add_vert = [&](const Vec3& p) {
        const auto key = std::make_tuple(p.x, p.y, p.z);
        auto it = vert_index.find(key);
        if (it != vert_index.end()) return it->second;
        const uint32_t idx = static_cast<uint32_t>(mesh.positions.size());
        mesh.positions.push_back(p);
        vert_index[key] = idx;
        return idx;
    };
    int tris = 0;
    for (const DirEntry& e : entries) {
        if (e.type != 128) {
            if (e.type != 0)
                notes.push_back("IGES entity type " + std::to_string(e.type) +
                                " is not a type 128 surface; skipped");
            continue;
        }
        // Parameter lines are 1-based sequence numbers; the pointer is
        // the first line's sequence number.
        if (e.param_ptr < 1 || e.param_ptr > static_cast<int>(p_lines.size())) continue;
        std::string params;
        for (int k = 0; k < e.param_lines && e.param_ptr - 1 + k < static_cast<int>(p_lines.size());
             ++k)
            params += p_lines[static_cast<size_t>(e.param_ptr - 1 + k)];
        // Split on commas (no Hollerith strings in a 128's params).
        std::vector<double> nums;
        {
            std::string cur;
            for (char c : params) {
                if (c == ',' || c == ';') {
                    if (!cur.empty()) {
                        try {
                            nums.push_back(std::stod(cur));
                        } catch (...) {
                        }
                        cur.clear();
                    }
                    if (c == ';') break;
                } else if (c != ' ') {
                    cur.push_back(c);
                }
            }
        }
        // Layout: the parameter data starts with the entity type
        // number (128 for a rational B-spline surface), then IK, JK,
        // MK, NK, U knots (MK+IK+1), V knots (NK+JK+1), weights
        // (IK*JK), control points (IK*JK*3), U0, U1, V0, V1. The
        // leading type number was not skipped here, so IK read as 128
        // and the control-point offset ran past the end of the list,
        // which made the reader find no surfaces in its own output.
        if (nums.size() < 5) continue;
        if (static_cast<int>(nums[0]) != 128) continue;
        const int ik = static_cast<int>(nums[1]);
        const int jk = static_cast<int>(nums[2]);
        const int mk = static_cast<int>(nums[3]);
        const int nk = static_cast<int>(nums[4]);
        const size_t cp_off = 5 + static_cast<size_t>(mk + ik + 1) +
                              static_cast<size_t>(nk + jk + 1) +
                              static_cast<size_t>(ik * jk);
        if (nums.size() < cp_off + 12) continue;
        Vec3 cp[4];
        for (int k = 0; k < 4; ++k)
            cp[k] = {static_cast<float>(nums[cp_off + k * 3] * unit_scale),
                     static_cast<float>(nums[cp_off + k * 3 + 1] * unit_scale),
                     static_cast<float>(nums[cp_off + k * 3 + 2] * unit_scale)};
        Face f;
        f.v = {add_vert(cp[0]), add_vert(cp[1]), add_vert(cp[2])};
        mesh.faces.push_back(f);
        ++tris;
    }
    if (tris == 0) {
        err = "IGES file contains no type 128 surfaces kiln can read";
        return -1;
    }
    mesh_sync_render(mesh);
    scene.meshes.push_back(std::move(mesh));
    const int mi = static_cast<int>(scene.meshes.size()) - 1;
    Material mat;
    mat.name = "Material";
    scene.materials.push_back(mat);
    Node n;
    n.type = NodeType::Mesh;
    n.name = mesh.name;
    n.mesh = mi;
    n.material = static_cast<int>(scene.materials.size()) - 1;
    scene.add_node(n);
    return 1;
}

// ---------------------------------------------------------------------------
// USD / USDZ (H16) — USDA text + stored-entry zip
// ---------------------------------------------------------------------------
//
// USDA: one Xform per scene, one Mesh per render mesh (points,
// faceVertexCounts, faceVertexIndices, normals, primvars:st, uniform
// subdivisionScheme "none"), one UsdPreviewSurface material per
// material, bound by rel material:binding. USDZ is a zip archive
// (stored entries, no compression) containing that USDA text as
// "model.usda". The binary .usd crate format is not written; the
// reader refuses a file only when it starts with the PXR-USDC magic,
// and reads USDA text at a `.usd` path (that is what the writer emits).

namespace {

std::string usd_num(double v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.9g", v);
    return buf;
}

std::string usd_name(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_') out.push_back(c);
        else out.push_back('_');
    }
    if (out.empty()) out = "Mesh";
    if (std::isdigit(static_cast<unsigned char>(out[0]))) out = "_" + out;
    return out;
}

void zip_put_u16(std::vector<uint8_t>& b, uint16_t v) {
    b.push_back(static_cast<uint8_t>(v & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}
void zip_put_u32(std::vector<uint8_t>& b, uint32_t v) {
    for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xFF));
}

// A zip archive with one stored (uncompressed) entry. Enough for a
// USDZ: readers only need the local header, the central directory
// and the end record, all with matching CRCs and offsets.
std::vector<uint8_t> zip_store_one(const std::string& name, const std::vector<uint8_t>& data) {
    std::vector<uint8_t> out;
    const uint32_t crc = static_cast<uint32_t>(crc32(0L, data.data(), static_cast<uInt>(data.size())));
    const uint32_t size = static_cast<uint32_t>(data.size());
    const uint32_t local_off = 0;
    // Local file header.
    zip_put_u32(out, 0x04034b50);
    zip_put_u16(out, 20);   // version needed
    zip_put_u16(out, 0);    // flags
    zip_put_u16(out, 0);    // method: stored
    zip_put_u16(out, 0);    // time
    zip_put_u16(out, 0x21); // date: 1980-01-01
    zip_put_u32(out, crc);
    zip_put_u32(out, size);
    zip_put_u32(out, size);
    zip_put_u16(out, static_cast<uint16_t>(name.size()));
    zip_put_u16(out, 0);
    out.insert(out.end(), name.begin(), name.end());
    out.insert(out.end(), data.begin(), data.end());
    const uint32_t central_off = static_cast<uint32_t>(out.size());
    // Central directory.
    zip_put_u32(out, 0x02014b50);
    zip_put_u16(out, 20);  // version made by
    zip_put_u16(out, 20);  // version needed
    zip_put_u16(out, 0);
    zip_put_u16(out, 0);
    zip_put_u16(out, 0);
    zip_put_u16(out, 0x21);
    zip_put_u32(out, crc);
    zip_put_u32(out, size);
    zip_put_u32(out, size);
    zip_put_u16(out, static_cast<uint16_t>(name.size()));
    zip_put_u16(out, 0);
    zip_put_u16(out, 0);
    zip_put_u16(out, 0);
    zip_put_u16(out, 0);
    zip_put_u32(out, 0);
    zip_put_u32(out, local_off);
    out.insert(out.end(), name.begin(), name.end());
    const uint32_t central_size = static_cast<uint32_t>(out.size()) - central_off;
    // End of central directory.
    zip_put_u32(out, 0x06054b50);
    zip_put_u16(out, 0);
    zip_put_u16(out, 0);
    zip_put_u16(out, 1);
    zip_put_u16(out, 1);
    zip_put_u32(out, central_size);
    zip_put_u32(out, central_off);
    zip_put_u16(out, 0);
    return out;
}

uint16_t zip_rd_u16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0] | (p[1] << 8));
}
uint32_t zip_rd_u32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

// Extract the first .usda entry from a USDZ zip, or the raw bytes
// when the file is already USDA text.
bool usdz_extract_usda(const std::vector<uint8_t>& bytes, std::vector<uint8_t>& usda,
                       std::string& err) {
    if (bytes.size() >= 2 && bytes[0] == 'P' && bytes[1] == 'K') {
        size_t pos = 0;
        while (pos + 30 <= bytes.size()) {
            if (zip_rd_u32(bytes.data() + pos) != 0x04034b50) break;
            const uint16_t method = zip_rd_u16(bytes.data() + pos + 8);
            const uint32_t csize = zip_rd_u32(bytes.data() + pos + 18);
            const uint16_t name_len = zip_rd_u16(bytes.data() + pos + 26);
            const uint16_t extra_len = zip_rd_u16(bytes.data() + pos + 28);
            const size_t data_off = pos + 30 + name_len + extra_len;
            if (data_off + csize > bytes.size()) {
                err = "USDZ zip entry overruns the file";
                return false;
            }
            const std::string name(reinterpret_cast<const char*>(bytes.data() + pos + 30),
                                   name_len);
            if (method != 0) {
                err = "USDZ entry '" + name + "' uses compression method " +
                      std::to_string(method) + " (only stored entries are supported)";
                return false;
            }
            if (name.size() >= 5 && name.substr(name.size() - 5) == ".usda") {
                usda.assign(bytes.begin() + static_cast<long>(data_off),
                            bytes.begin() + static_cast<long>(data_off + csize));
                return true;
            }
            pos = data_off + csize;
        }
        err = "USDZ archive contains no .usda entry";
        return false;
    }
    usda = bytes;
    return true;
}

std::string usd_build_text(const Scene& scene) {
    const std::vector<RenderMesh> meshes = render_meshes(scene);
    std::ostringstream out;
    out << "#usda 1.0\n(\n    defaultPrim = \"Scene\"\n    metersPerUnit = 1\n    upAxis = \"Y\"\n)\n\n";
    out << "def Xform \"Scene\"\n{\n";
    // Materials first so meshes can bind by path.
    std::map<int, std::string> mat_path;
    {
        std::set<int> used;
        for (const RenderMesh& rm : meshes)
            if (rm.material >= 0) used.insert(rm.material);
        for (int mati : used) {
            const Material& mat = scene.materials[static_cast<size_t>(mati)];
            const std::string mname = usd_name(mat.name);
            mat_path[mati] = "/Scene/Material_" + mname;
            const Vec3 lin = albedo_linear(mat);
            out << "    def Material \"Material_" << mname << "\"\n    {\n";
            out << "        token outputs:surface.connect = </Scene/Material_" << mname
                << "/PreviewSurface.outputs:surface>\n";
            out << "        def Shader \"PreviewSurface\"\n        {\n";
            out << "            uniform token info:id = \"UsdPreviewSurface\"\n";
            out << "            color3f inputs:diffuseColor = (" << usd_num(lin.x) << ", "
                << usd_num(lin.y) << ", " << usd_num(lin.z) << ")\n";
            out << "            float inputs:metallic = " << usd_num(mat.metallic) << "\n";
            out << "            float inputs:roughness = " << usd_num(mat.roughness) << "\n";
            out << "            float inputs:opacity = 1\n";
            out << "        }\n    }\n";
        }
    }
    for (const RenderMesh& rm : meshes) {
        out << "    def Mesh \"" << usd_name(rm.name) << "\"\n    {\n";
        auto mit = mat_path.find(rm.material);
        if (mit != mat_path.end())
            out << "        rel material:binding = <" << mit->second << ">\n";
        out << "        point3f[] points = [";
        for (size_t i = 0; i < rm.pos.size(); ++i) {
            if (i) out << ", ";
            out << "(" << usd_num(rm.pos[i].x) << ", " << usd_num(rm.pos[i].y) << ", "
                << usd_num(rm.pos[i].z) << ")";
        }
        out << "]\n";
        out << "        int[] faceVertexCounts = [";
        for (size_t i = 0; i < rm.idx.size(); i += 3) out << (i ? ", 3" : "3");
        out << "]\n";
        out << "        int[] faceVertexIndices = [";
        for (size_t i = 0; i < rm.idx.size(); ++i) {
            if (i) out << ", ";
            out << rm.idx[i];
        }
        out << "]\n";
        out << "        normal3f[] normals = [";
        for (size_t i = 0; i < rm.nrm.size(); ++i) {
            if (i) out << ", ";
            out << "(" << usd_num(rm.nrm[i].x) << ", " << usd_num(rm.nrm[i].y) << ", "
                << usd_num(rm.nrm[i].z) << ")";
        }
        out << "]\n";
        if (rm.has_uv) {
            out << "        texCoord2f[] primvars:st = [";
            for (size_t i = 0; i < rm.uv.size(); ++i) {
                if (i) out << ", ";
                out << "(" << usd_num(rm.uv[i].x) << ", " << usd_num(rm.uv[i].y) << ")";
            }
            out << "]\n";
            out << "        texCoord2f[] primvars:st:indices = [";
            for (size_t i = 0; i < rm.idx.size(); ++i) {
                if (i) out << ", ";
                out << rm.idx[i];
            }
            out << "]\n";
        }
        out << "        uniform token subdivisionScheme = \"none\"\n";
        out << "    }\n";
    }
    out << "}\n";
    return out.str();
}

}  // namespace

bool usd_write(const Scene& scene, const std::string& path, bool usdz, std::string& err) {
    const std::vector<RenderMesh> meshes = render_meshes(scene);
    if (meshes.empty()) {
        err = "nothing to write: the scene has no mesh nodes";
        return false;
    }
    const std::string text = usd_build_text(scene);
    std::vector<uint8_t> bytes;
    if (usdz) {
        const std::vector<uint8_t> usda(text.begin(), text.end());
        bytes = zip_store_one("model.usda", usda);
    } else {
        bytes.assign(text.begin(), text.end());
    }
    return write_file_bytes(path, bytes, err);
}

int usd_read(Scene& scene, const std::string& path, std::string& err,
             std::vector<std::string>& notes) {
    // Sniff content, not extension: kiln's own writer emits USDA text
    // even when the path ends in .usd (the round-trip gate writes
    // roundtrip.usd), so a .usd path is only a binary crate when it
    // actually starts with the PXR-USDC magic.
    std::vector<uint8_t> bytes;
    if (!read_file_bytes(path, bytes, err)) return -1;
    if (bytes.size() >= 8 &&
        std::string(reinterpret_cast<const char*>(bytes.data()), 8) == "PXR-USDC") {
        err = "binary .usd crate files are not supported (write/read USDA text or USDZ)";
        return -1;
    }
    std::vector<uint8_t> usda;
    if (!usdz_extract_usda(bytes, usda, err)) return -1;
    const std::string text(usda.begin(), usda.end());
    if (text.find("#usda") == std::string::npos && text.find("def Mesh") == std::string::npos) {
        err = "not a USDA file (missing #usda header or Mesh prims)";
        return -1;
    }
    // Find each `def Mesh "Name" { ... }` block and parse its arrays.
    // Blocks are matched by brace depth; arrays are `[...]`.
    int meshes_read = 0;
    size_t pos = 0;
    auto find_array = [&](const std::string& block, const std::string& key,
                          std::vector<double>& nums) {
        const size_t k = block.find(key);
        if (k == std::string::npos) return false;
        const size_t open = block.find('[', k);
        if (open == std::string::npos) return false;
        const size_t close = block.find(']', open);
        if (close == std::string::npos) return false;
        const std::string inner = block.substr(open + 1, close - open - 1);
        nums.clear();
        std::string cur;
        for (char c : inner) {
            if (c == ',' || c == '(' || c == ')') {
                if (!cur.empty()) {
                    try {
                        nums.push_back(std::stod(cur));
                    } catch (...) {
                    }
                    cur.clear();
                }
            } else if (c != ' ' && c != '\n' && c != '\t' && c != '\r') {
                cur.push_back(c);
            }
        }
        if (!cur.empty()) {
            try {
                nums.push_back(std::stod(cur));
            } catch (...) {
            }
        }
        return true;
    };
    while (true) {
        const size_t def = text.find("def Mesh", pos);
        if (def == std::string::npos) break;
        size_t name_beg = text.find('"', def);
        size_t name_end = name_beg == std::string::npos ? std::string::npos
                                                        : text.find('"', name_beg + 1);
        std::string mesh_name = "UsdMesh";
        if (name_beg != std::string::npos && name_end != std::string::npos)
            mesh_name = text.substr(name_beg + 1, name_end - name_beg - 1);
        const size_t brace = text.find('{', def);
        if (brace == std::string::npos) break;
        int depth = 0;
        size_t end = brace;
        for (; end < text.size(); ++end) {
            if (text[end] == '{') ++depth;
            if (text[end] == '}') {
                if (--depth == 0) break;
            }
        }
        if (end >= text.size()) break;
        const std::string block = text.substr(brace + 1, end - brace - 1);
        pos = end + 1;
        std::vector<double> points, counts, indices, normals, uvs;
        if (!find_array(block, "points", points) || points.size() % 3 != 0) {
            notes.push_back("USD Mesh '" + mesh_name + "' has no points array; skipped");
            continue;
        }
        if (!find_array(block, "faceVertexIndices", indices)) {
            notes.push_back("USD Mesh '" + mesh_name + "' has no faceVertexIndices; skipped");
            continue;
        }
        find_array(block, "faceVertexCounts", counts);
        find_array(block, "normals", normals);
        find_array(block, "primvars:st", uvs);
        Mesh mesh;
        mesh.name = mesh_name;
        for (size_t i = 0; i + 2 < points.size(); i += 3)
            mesh.positions.push_back({static_cast<float>(points[i]),
                                      static_cast<float>(points[i + 1]),
                                      static_cast<float>(points[i + 2])});
        // Faces from counts + indices; a count other than 3 is fanned.
        size_t ii = 0;
        if (counts.empty()) {
            for (size_t i = 0; i + 2 < indices.size(); i += 3) {
                Face f;
                f.v = {static_cast<uint32_t>(indices[i]), static_cast<uint32_t>(indices[i + 1]),
                       static_cast<uint32_t>(indices[i + 2])};
                mesh.faces.push_back(f);
            }
        } else {
            for (double c : counts) {
                const int n = static_cast<int>(c);
                if (n < 3 || ii + static_cast<size_t>(n) > indices.size()) break;
                for (int k = 1; k + 1 < n; ++k) {
                    Face f;
                    f.v = {static_cast<uint32_t>(indices[ii]),
                           static_cast<uint32_t>(indices[ii + k]),
                           static_cast<uint32_t>(indices[ii + k + 1])};
                    mesh.faces.push_back(f);
                }
                ii += static_cast<size_t>(n);
            }
        }
        if (mesh.faces.empty()) {
            notes.push_back("USD Mesh '" + mesh_name + "' has no faces; skipped");
            continue;
        }
        if (!normals.empty() && normals.size() == mesh.positions.size() * 3 &&
            (!uvs.empty() ? uvs.size() == mesh.positions.size() * 2 : true)) {
            mesh.corner_attr.resize(mesh.faces.size() * 3);
            for (size_t f = 0; f < mesh.faces.size(); ++f) {
                for (int k = 0; k < 3; ++k) {
                    const uint32_t vi = mesh.faces[f].v[k];
                    CornerAttr ca;
                    if (vi * 3 + 2 < normals.size())
                        ca.n = {static_cast<float>(normals[vi * 3]),
                                static_cast<float>(normals[vi * 3 + 1]),
                                static_cast<float>(normals[vi * 3 + 2])};
                    if (vi * 2 + 1 < uvs.size()) {
                        ca.uv = {static_cast<float>(uvs[vi * 2]),
                                 static_cast<float>(uvs[vi * 2 + 1])};
                        ca.has_uv = true;
                    }
                    mesh.corner_attr[f * 3 + k] = ca;
                }
            }
            mesh.has_uv = !uvs.empty();
        }
        mesh_sync_render(mesh);
        scene.meshes.push_back(std::move(mesh));
        const int mi = static_cast<int>(scene.meshes.size()) - 1;
        Material mat;
        mat.name = "Material";
        scene.materials.push_back(mat);
        Node n;
        n.type = NodeType::Mesh;
        n.name = mesh.name;
        n.mesh = mi;
        n.material = static_cast<int>(scene.materials.size()) - 1;
        scene.add_node(n);
        ++meshes_read;
    }
    if (meshes_read == 0) {
        err = "USD file contains no Mesh prims kiln can read";
        return -1;
    }
    return meshes_read;
}

// ---------------------------------------------------------------------------
// Alembic geometry-cache I/O (H17, real SDK)
// ---------------------------------------------------------------------------
//
// Writer: Ogawa .abc via Alembic 1.8.12 (vendored static libs, see
// third_party/alembic/README.md). One OPolyMesh per mesh node; the
// node's world matrix rides on an OXform, skipped when identity so a
// plain mesh at the origin is a bare PolyMesh at the top. Positions
// are the deformed render positions, indices triangulated, normals
// and UVs per-vertex. Static single sample: no animation is written,
// and the op says so.
//
// Reader: IFactory auto-detects Ogawa and HDF5-backed archives.
// Ancestor Xform matrices accumulate down the tree and are baked into
// the imported mesh (kiln nodes are identity after import; the
// transform is in the positions, like usd_read).
//
// Matrix convention, measured against Blender, not assumed: kiln
// Mat4 is column-vector math (p' = M * p) and Alembic/Imath matrices
// are row-vector (p' = p * M), so the Imath form is the transpose of
// the kiln form. The Blender import test pins the translation of a
// transformed cube, so a wrong convention fails loudly.

// Alembic object names are path segments: '/' is the separator, so it
// cannot appear in a name. Everything else passes through unchanged.
std::string abc_name(const std::string& name) {
    std::string out = name;
    for (char& c : out)
        if (c == '/' || static_cast<unsigned char>(c) < 0x20) c = '_';
    if (out.empty()) out = "Mesh";
    return out;
}

bool mat4_is_identity(const Mat4& m) {
    for (int i = 0; i < 16; ++i) {
        const float want = (i % 5 == 0) ? 1.0f : 0.0f;
        if (std::abs(m.m[i] - want) > 1e-6f) return false;
    }
    return true;
}

// Kiln Mat4 is column-vector math (p' = M * p); Alembic/Imath
// matrices are row-vector (p' = p * M). Each form is the transpose
// of the other.
Imath::M44d kiln_to_abc(const Mat4& m) {
    Imath::M44d out;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) out[r][c] = static_cast<double>(m.at(c, r));
    return out;
}

Mat4 abc_to_kiln(const Imath::M44d& m) {
    Mat4 out = Mat4::identity();
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) out.at(r, c) = static_cast<float>(m[c][r]);
    return out;
}

Mat4 transpose_mat(const Mat4& m) {
    Mat4 out;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) out.at(r, c) = m.at(c, r);
    return out;
}

// Write one mesh under `parent` (the top object, or an OXform when
// the node has a non-identity world transform). `counts` and `fuv`
// are built by the caller and must outlive the archive (see
// abc_write): the Ogawa writer keeps the sample arrays' pointers
// until the archive flushes.
void abc_write_mesh(Alembic::AbcGeom::OObject parent, const std::string& name,
                    const RenderMesh& rm,
                    const std::vector<int32_t>& counts,
                    const std::vector<Imath::V2f>& fuv) {
    namespace Abc = Alembic::Abc;
    namespace AbcG = Alembic::AbcGeom;
    AbcG::OPolyMesh meshObj(parent, name);
    AbcG::OPolyMeshSchema::Sample samp;
    samp.setPositions(Abc::P3fArraySample(
        reinterpret_cast<const Imath::V3f*>(rm.pos.data()), rm.pos.size()));
    samp.setFaceCounts(Abc::Int32ArraySample(counts.data(), counts.size()));
    samp.setFaceIndices(Abc::Int32ArraySample(
        reinterpret_cast<const int32_t*>(rm.idx.data()), rm.idx.size()));
    if (rm.nrm.size() == rm.pos.size())
        samp.setNormals(AbcG::ON3fGeomParam::Sample(
            Abc::N3fArraySample(reinterpret_cast<const Imath::V3f*>(rm.nrm.data()),
                                rm.nrm.size()),
            AbcG::kVertexScope));
    if (!fuv.empty()) {
        // UVs are facevarying (one per triangle corner), expanded
        // through the index array: that is the Alembic convention
        // for UVs, and Blender's importer reads only facevarying
        // UVs — a vertex-scope `uv` arrives there as all zeros
        // (verified against Blender 5.2.0). The render mesh is
        // already split at UV seams, so expanding the per-vertex
        // UVs through the indices gives the correct per-corner
        // values, seams included.
        samp.setUVs(AbcG::OV2fGeomParam::Sample(
            Abc::V2fArraySample(fuv.data(), fuv.size()),
            AbcG::kFacevaryingScope));
    }
    meshObj.getSchema().set(samp);
}

bool abc_write(const Scene& scene, const std::string& path, std::string& err) {
    const std::vector<RenderMesh> meshes = render_meshes(scene);
    if (meshes.empty()) {
        err = "nothing to write: the scene has no mesh nodes";
        return false;
    }
    // Per-mesh sample arrays, built before the archive and kept alive
    // until it is destroyed: the Ogawa writer keeps the sample
    // arrays' pointers until the archive flushes, so an array built
    // inside abc_write_mesh would be freed on return and its first
    // entries come back overwritten (seen live: the first two UVs of
    // a cube read back as garbage that changed run to run, while the
    // render mesh's own UVs — verified via the GLB export — were
    // correct). The RenderMesh arrays already outlive the archive;
    // these two are built here for the same reason.
    std::vector<std::vector<int32_t>> all_counts;
    std::vector<std::vector<Imath::V2f>> all_fuv;
    all_counts.reserve(meshes.size());
    all_fuv.reserve(meshes.size());
    for (const RenderMesh& rm : meshes) {
        all_counts.emplace_back(rm.idx.size() / 3, 3);
        std::vector<Imath::V2f> fuv;
        if (rm.has_uv && rm.uv.size() == rm.pos.size()) {
            fuv.reserve(rm.idx.size());
            for (uint32_t vi : rm.idx)
                fuv.emplace_back(rm.uv[vi].x, rm.uv[vi].y);
        }
        all_fuv.push_back(std::move(fuv));
    }
    try {
        namespace Abc = Alembic::Abc;
        namespace AbcG = Alembic::AbcGeom;
        Abc::MetaData md;
        md.set("Application", "Kilnz 3.0");
        AbcG::OArchive archive(Alembic::AbcCoreOgawa::WriteArchive(), path, md);
        AbcG::OObject top(archive, Abc::kTop);
        int written = 0;
        for (size_t mi = 0; mi < meshes.size(); ++mi) {
            const RenderMesh& rm = meshes[mi];
            if (rm.pos.empty() || rm.idx.empty() || rm.idx.size() % 3 != 0) continue;
            const std::string name = abc_name(rm.name);
            const Mat4 world = scene.world_matrix(rm.node);
            if (mat4_is_identity(world)) {
                abc_write_mesh(top, name, rm, all_counts[mi], all_fuv[mi]);
            } else {
                AbcG::OXform xform(top, name);
                AbcG::XformSample xs;
                xs.setMatrix(kiln_to_abc(world));
                xform.getSchema().set(xs);
                abc_write_mesh(xform, name, rm, all_counts[mi], all_fuv[mi]);
            }
            ++written;
        }
        if (written == 0) {
            err = "nothing to write: no mesh node had usable geometry";
            return false;
        }
        return true;
    } catch (const std::exception& e) {
        err = std::string("Alembic write failed: ") + e.what();
        return false;
    }
}

// One corner of one fanned triangle, with the face-vertex index its
// facevarying attributes live at in the file's arrays.
struct AbcCorner {
    uint32_t v;
    size_t fv;
};

// Read one PolyMesh object (already matched) into the scene, baking
// the accumulated ancestor Xform `acc`. Returns true when a mesh was
// appended.
bool abc_read_mesh(Scene& scene, const Alembic::AbcGeom::IObject& obj,
                   const Imath::M44d& acc, int& meshes_read,
                   std::vector<std::string>& notes) {
    namespace Abc = Alembic::Abc;
    namespace AbcG = Alembic::AbcGeom;
    const std::string name = obj.getName();
    AbcG::IPolyMesh mesh(obj);
    AbcG::IPolyMeshSchema& schema = mesh.getSchema();
    AbcG::IPolyMeshSchema::Sample samp = schema.getValue();
    if (!samp.valid() || !samp.getPositions() || samp.getPositions()->size() == 0 ||
        !samp.getFaceIndices() || !samp.getFaceCounts()) {
        notes.push_back("Alembic PolyMesh '" + name + "' has no geometry sample; skipped");
        return false;
    }
    const auto pos = samp.getPositions();
    const auto idx = samp.getFaceIndices();
    const auto cnt = samp.getFaceCounts();
    const Mat4 K = abc_to_kiln(acc);
    // Normals transform by the inverse-transpose (column-vector math);
    // invert_affine returns identity for a singular matrix, which is
    // the honest fallback rather than a crash.
    const Mat4 Kn = transpose_mat(invert_affine(K));

    // Normals and UVs: vertex scope (one per vertex) or facevarying
    // scope (one per face-vertex, resolved through the index array
    // when the param carries one). Any other scope is ignored and the
    // normals are recomputed from the faces below.
    std::vector<Vec3> nrm_v;
    std::vector<Vec3> nrm_fv;
    bool nrm_fv_scope = false;
    AbcG::IN3fGeomParam nparam = schema.getNormalsParam();
    if (nparam.valid()) {
        // getExpandedValue resolves an indexed param through its index
        // array, so the values are already per-vertex / per-face-vertex.
        const auto ns = nparam.getExpandedValue();
        const auto vals = ns.getVals();
        if (vals) {
            auto at_n = [&](size_t i) {
                if (i >= vals->size()) return Vec3{0, 0, 0};
                return normalize(transform_dir(
                    Kn, {(*vals)[i].x, (*vals)[i].y, (*vals)[i].z}));
            };
            if (ns.getScope() == AbcG::kVertexScope) {
                for (size_t i = 0; i < vals->size(); ++i) nrm_v.push_back(at_n(i));
            } else if (ns.getScope() == AbcG::kFacevaryingScope) {
                nrm_fv.resize(idx->size());
                for (size_t i = 0; i < idx->size(); ++i) nrm_fv[i] = at_n(i);
                nrm_fv_scope = true;
            }
        }
    }
    std::vector<Vec2> uv_v;
    std::vector<Vec2> uv_fv;
    bool uv_fv_scope = false;
    AbcG::IV2fGeomParam uparam = schema.getUVsParam();
    if (uparam.valid()) {
        // getExpandedValue resolves an indexed param through its index
        // array, so the values are already per-vertex / per-face-vertex.
        const auto us = uparam.getExpandedValue();
        const auto vals = us.getVals();
        if (vals) {
            auto at_uv = [&](size_t i) {
                if (i >= vals->size()) return Vec2{0, 0};
                return Vec2{(*vals)[i].x, (*vals)[i].y};
            };
            if (us.getScope() == AbcG::kVertexScope) {
                for (size_t i = 0; i < vals->size(); ++i) uv_v.push_back(at_uv(i));
            } else if (us.getScope() == AbcG::kFacevaryingScope) {
                uv_fv.resize(idx->size());
                for (size_t i = 0; i < idx->size(); ++i) uv_fv[i] = at_uv(i);
                uv_fv_scope = true;
            }
        }
    }

    Mesh m;
    m.name = name;
    for (size_t i = 0; i < pos->size(); ++i)
        m.positions.push_back(
            transform_point(K, {(*pos)[i].x, (*pos)[i].y, (*pos)[i].z}));
    // Fan polygons to triangles, tracking each corner's face-vertex
    // index so facevarying attributes map onto the fanned corners.
    std::vector<std::array<AbcCorner, 3>> tris;
    size_t off = 0;
    for (size_t f = 0; f < cnt->size(); ++f) {
        const int n = (*cnt)[f];
        if (n < 3 || off + static_cast<size_t>(n) > idx->size()) {
            notes.push_back("Alembic PolyMesh '" + name + "': face " +
                            std::to_string(f) + " has an invalid count; stopped here");
            break;
        }
        bool bad = false;
        for (int k = 0; k < n; ++k)
            if ((*idx)[off + k] < 0 ||
                static_cast<size_t>((*idx)[off + k]) >= pos->size())
                bad = true;
        if (bad) {
            notes.push_back("Alembic PolyMesh '" + name + "': face " +
                            std::to_string(f) + " references a missing vertex; skipped");
            off += static_cast<size_t>(n);
            continue;
        }
        for (int k = 1; k + 1 < n; ++k) {
            Face face;
            face.v = {static_cast<uint32_t>((*idx)[off]),
                      static_cast<uint32_t>((*idx)[off + k]),
                      static_cast<uint32_t>((*idx)[off + k + 1])};
            m.faces.push_back(face);
            tris.push_back({AbcCorner{face.v[0], off},
                            AbcCorner{face.v[1], off + static_cast<size_t>(k)},
                            AbcCorner{face.v[2], off + static_cast<size_t>(k) + 1}});
        }
        off += static_cast<size_t>(n);
    }
    if (m.faces.empty()) {
        notes.push_back("Alembic PolyMesh '" + name + "' has no usable faces; skipped");
        return false;
    }
    if (!nrm_v.empty() || nrm_fv_scope || !uv_v.empty() || uv_fv_scope) {
        // Corner attributes must be exactly three per triangle, in fan
        // order, or mesh_sync_render clears them (see edit.cpp).
        m.corner_attr.resize(m.faces.size() * 3);
        for (size_t f = 0; f < m.faces.size(); ++f) {
            const Vec3 a = m.positions[m.faces[f].v[0]];
            const Vec3 b = m.positions[m.faces[f].v[1]];
            const Vec3 c = m.positions[m.faces[f].v[2]];
            const Vec3 fn = normalize(cross(b - a, c - a));
            for (int k = 0; k < 3; ++k) {
                const AbcCorner& cr = tris[f][static_cast<size_t>(k)];
                CornerAttr ca;
                if (nrm_fv_scope && cr.fv < nrm_fv.size()) ca.n = nrm_fv[cr.fv];
                else if (!nrm_v.empty() && cr.v < nrm_v.size()) ca.n = nrm_v[cr.v];
                else ca.n = fn;
                if (uv_fv_scope && cr.fv < uv_fv.size()) {
                    ca.uv = uv_fv[cr.fv];
                    ca.has_uv = true;
                } else if (!uv_v.empty() && cr.v < uv_v.size()) {
                    ca.uv = uv_v[cr.v];
                    ca.has_uv = true;
                }
                m.corner_attr[f * 3 + static_cast<size_t>(k)] = ca;
            }
        }
        for (const CornerAttr& ca : m.corner_attr)
            if (ca.has_uv) {
                m.has_uv = true;
                break;
            }
    }
    mesh_sync_render(m);
    scene.meshes.push_back(std::move(m));
    const int mi = static_cast<int>(scene.meshes.size()) - 1;
    Material mat;
    mat.name = "Material";
    scene.materials.push_back(mat);
    Node n;
    n.type = NodeType::Mesh;
    n.name = name;
    n.mesh = mi;
    n.material = static_cast<int>(scene.materials.size()) - 1;
    scene.add_node(n);
    ++meshes_read;
    return true;
}

// Recursive walk for abc_read: `acc` is the accumulated ancestor
// Xform product in Alembic (row-vector) order, so a child's world
// matrix is M_child * acc.
void abc_walk(Scene& scene, const Alembic::AbcGeom::IObject& obj,
              const Imath::M44d& acc, int& meshes_read,
              std::vector<std::string>& notes) {
    namespace AbcG = Alembic::AbcGeom;
    Imath::M44d child_acc = acc;
    if (AbcG::IXform::matches(obj.getHeader())) {
        AbcG::IXform xform(obj);
        child_acc = xform.getSchema().getValue().getMatrix() * acc;
    }
    if (AbcG::IPolyMesh::matches(obj.getHeader()))
        abc_read_mesh(scene, obj, child_acc, meshes_read, notes);
    for (size_t i = 0; i < obj.getNumChildren(); ++i)
        abc_walk(scene, obj.getChild(i), child_acc, meshes_read, notes);
}

int abc_read(Scene& scene, const std::string& path, std::string& err,
             std::vector<std::string>& notes) {
    // Pre-flight the file's magic before handing it to the SDK: the
    // Ogawa reader memory-maps by default and segfaults on a tiny
    // non-archive file instead of refusing it, so kiln refuses
    // anything that is not an Ogawa ("Ogawa") or HDF5 (89 48 44 46
    // 0d 0a 1a 0a) archive first, and reads Ogawa through file
    // streams (kFileStreams) so even a truncated magic-matching file
    // throws instead of faulting.
    {
        std::ifstream in(path, std::ios::binary);
        if (!in) {
            err = "cannot open Alembic file '" + path + "'";
            return -1;
        }
        char magic[8] = {};
        in.read(magic, 8);
        const std::streamsize got = in.gcount();
        const bool ogawa = got >= 5 && std::memcmp(magic, "Ogawa", 5) == 0;
        const bool hdf5 = got >= 8 && magic[0] == '\x89' && magic[1] == 'H' &&
                          magic[2] == 'D' && magic[3] == 'F' && magic[4] == '\r' &&
                          magic[5] == '\n' && magic[6] == '\x1a' && magic[7] == '\n';
        if (!ogawa && !hdf5) {
            err = "not an Alembic archive: '" + path +
                  "' has neither the Ogawa nor the HDF5 signature";
            return -1;
        }
    }
    try {
        namespace Abc = Alembic::Abc;
        namespace AbcG = Alembic::AbcGeom;
        Alembic::AbcCoreFactory::IFactory factory;
        factory.setOgawaReadStrategy(
            Alembic::AbcCoreFactory::IFactory::kFileStreams);
        Abc::IArchive archive = factory.getArchive(path);
        AbcG::IObject top(archive, Abc::kTop);
        int meshes_read = 0;
        abc_walk(scene, top, Imath::M44d(), meshes_read, notes);
        if (meshes_read == 0) {
            err = "Alembic file contains no PolyMesh objects kiln can read";
            return -1;
        }
        return meshes_read;
    } catch (const std::exception& e) {
        err = std::string("Alembic read failed: ") + e.what();
        return -1;
    }
}

// ---------------------------------------------------------------------------
// Op implementations (H01-H18)
// ---------------------------------------------------------------------------

namespace {

// Target-engine rule tables (H04/H18). Fixed, documented rules over
// measured scene values — the same standing as Family F's gate
// tables. No Unity, Godot or Unreal install exists on this host, so
// these predict what the importers' documented rules do.
struct TargetIssue {
    std::string code;
    std::string severity;  // "error", "warning", "info"
    std::string message;
    std::string fix_op;
    nlohmann::json fix_params = nlohmann::json::object();
};

std::vector<TargetIssue> target_checks(const Scene& scene, const std::string& target) {
    const std::string t = lower_str(target);
    std::vector<TargetIssue> issues;
    const std::vector<RenderMesh> meshes = render_meshes(scene);
    const bool has_uvs = scene_has_uvs(scene);
    const bool has_skin = scene_has_skin(scene);
    const bool has_clips = scene_has_clips(scene);
    int max_verts = 0, max_tris = 0, max_tex = 0;
    for (const RenderMesh& rm : meshes) {
        max_verts = std::max(max_verts, static_cast<int>(rm.pos.size()));
        max_tris = std::max(max_tris, static_cast<int>(rm.idx.size()) / 3);
    }
    for (const Texture& tex : scene.textures)
        max_tex = std::max(max_tex, std::max(tex.width, tex.height));
    (void)max_tris;
    if (t == "unity") {
        if (!has_uvs && !meshes.empty())
            issues.push_back({"unity_no_uvs", "error",
                              "Unity's standard shader needs UVs; a mesh without them renders "
                              "with a broken material",
                              "uv_box", {}});
        if (max_verts > 65535)
            issues.push_back({"unity_vertex_limit", "error",
                              "a mesh has " + std::to_string(max_verts) +
                                  " vertices; Unity splits meshes over 65535 vertices into "
                                  "sub-meshes on import",
                              "decimate", {}});
        if (max_tex > 4096)
            issues.push_back({"unity_texture_size", "warning",
                              "a texture is " + std::to_string(max_tex) +
                                  "px; Unity's default max size is 4096 and larger textures "
                                  "are downscaled on import",
                              "texture_create", {}});
        if (has_skin)
            issues.push_back({"unity_skinning", "info",
                              "skinned meshes import through FBX; use the assimp-based "
                              "export_fbx, not the cleanroom writer, for skinning",
                              "export_fbx", {}});
        issues.push_back({"unity_handedness", "info",
                          "Unity is left-handed Y-up; FBX import mirrors handedness, so a "
                          "right-handed kiln scene converts on import",
                          "", {}});
    } else if (t == "godot") {
        if (!has_uvs && !meshes.empty())
            issues.push_back({"godot_no_uvs", "error",
                              "Godot's glTF importer warns on meshes without UVs and the "
                              "standard material renders flat",
                              "uv_box", {}});
        if (max_tex > 4096)
            issues.push_back({"godot_texture_size", "warning",
                              "a texture is " + std::to_string(max_tex) +
                                  "px; Godot's default import caps at 4096",
                              "texture_create", {}});
        if (has_clips)
            issues.push_back({"godot_animation", "info",
                              "animation clips import through glTF; kiln writes them to GLB "
                              "with the clip name",
                              "export", {}});
        issues.push_back({"godot_format", "info", "Godot's best-supported kiln format is GLB",
                          "export", {}});
    } else if (t == "unreal") {
        if (!has_uvs && !meshes.empty())
            issues.push_back({"unreal_no_uvs", "error",
                              "Unreal requires a UV channel for lightmaps; a mesh without one "
                              "fails the static-mesh import checks",
                              "uv_box", {}});
        if (max_verts > 65535)
            issues.push_back({"unreal_vertex_limit", "warning",
                              "a mesh has " + std::to_string(max_verts) +
                                  " vertices; Unreal imports it but the editor warns above "
                                  "65535",
                              "decimate", {}});
        issues.push_back({"unreal_units", "info",
                          "Unreal imports FBX in centimetres; a 1-metre kiln mesh arrives as "
                          "100 units unless the import scale is set",
                          "interop_unit_normalize", {}});
        if (has_skin)
            issues.push_back({"unreal_skinning", "info",
                              "skinned meshes import through FBX; use the assimp-based "
                              "export_fbx, not the cleanroom writer, for skinning",
                              "export_fbx", {}});
    } else if (t == "blender") {
        if (!has_uvs && !meshes.empty())
            issues.push_back({"blender_no_uvs", "warning",
                              "Blender imports the mesh fine, but a mesh without UVs has no "
                              "texture coordinates to paint on",
                              "uv_box", {}});
        if (max_tex > 8192)
            issues.push_back({"blender_texture_size", "warning",
                              "a texture is " + std::to_string(max_tex) +
                                  "px; Blender handles it but viewport performance drops",
                              "texture_create", {}});
        issues.push_back({"blender_format", "info", "Blender's best-supported kiln format is GLB",
                          "export", {}});
    }
    return issues;
}

nlohmann::json issue_json(const TargetIssue& i) {
    nlohmann::json j = {{"code", i.code}, {"severity", i.severity}, {"message", i.message}};
    if (!i.fix_op.empty()) {
        j["fix_op"] = i.fix_op;
        j["fix_params"] = i.fix_params;
    }
    return j;
}

// Format recommendation table (H03). Base score per (target,
// format); the scene then adjusts it: a format that cannot carry
// something the scene has loses points instead of being silently
// recommended anyway.
int base_format_score(const std::string& target, const std::string& format) {
    if (target == "unity") {
        if (format == "fbx") return 100;
        if (format == "glb") return 70;
        if (format == "obj") return 40;
        if (format == "usd") return 30;
        return 10;
    }
    if (target == "godot") {
        if (format == "glb") return 100;
        if (format == "fbx") return 60;
        if (format == "obj") return 40;
        if (format == "usd") return 20;
        return 10;
    }
    if (target == "unreal") {
        if (format == "fbx") return 100;
        if (format == "glb") return 60;
        if (format == "obj") return 30;
        if (format == "usd") return 40;
        return 10;
    }
    // blender
    if (format == "glb") return 100;
    if (format == "fbx") return 80;
    if (format == "obj") return 60;
    if (format == "usd") return 50;
    return 10;
}

bool valid_target(const std::string& t) {
    return t == "unity" || t == "godot" || t == "unreal" || t == "blender";
}

// ---------------------------------------------------------------------------
// STL (P3) — cleanroom binary + ASCII read/write, no new dependency.
//
// STL is a triangle soup: one solid, no nodes, no UVs, no materials,
// no skinning, no animation. The writer bakes every mesh node's world
// matrix into the triangles (there is nowhere else to put it) and
// stores one facet normal per triangle, computed from the geometry.
// The reader sniffs ASCII vs binary the way every STL reader must:
// a file starting with "solid" is ASCII only when it parses as ASCII
// facets — a binary file whose 80-byte header happens to start with
// "solid" is still binary, and the binary size check decides that.
// ---------------------------------------------------------------------------

struct StlTri {
    Vec3 n, a, b, c;
};

Vec3 stl_facet_normal(const Vec3& a, const Vec3& b, const Vec3& c) {
    const Vec3 u{b.x - a.x, b.y - a.y, b.z - a.z};
    const Vec3 v{c.x - a.x, c.y - a.y, c.z - a.z};
    Vec3 n{u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
    const float len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
    // A degenerate triangle gets a flat normal rather than a zero one:
    // a zero normal in a render vertex poisons every exporter after it.
    if (len < 1e-9f) return {0, 0, 1};
    return {n.x / len, n.y / len, n.z / len};
}

Vec3 stl_apply_mat(const Mat4& m, const Vec3& p) {
    return {m.at(0, 0) * p.x + m.at(0, 1) * p.y + m.at(0, 2) * p.z + m.at(0, 3),
            m.at(1, 0) * p.x + m.at(1, 1) * p.y + m.at(1, 2) * p.z + m.at(1, 3),
            m.at(2, 0) * p.x + m.at(2, 1) * p.y + m.at(2, 2) * p.z + m.at(2, 3)};
}

Vec3 stl_xform_normal(const Mat4& w, const Vec3& v) {
    // Normals transform by the inverse-transpose (same as bake_transforms).
    const Mat4 inv = invert_affine(w);
    Vec3 r{inv.at(0, 0) * v.x + inv.at(1, 0) * v.y + inv.at(2, 0) * v.z,
           inv.at(0, 1) * v.x + inv.at(1, 1) * v.y + inv.at(2, 1) * v.z,
           inv.at(0, 2) * v.x + inv.at(1, 2) * v.y + inv.at(2, 2) * v.z};
    const float l = std::sqrt(r.x * r.x + r.y * r.y + r.z * r.z);
    return l > 1e-9f ? Vec3{r.x / l, r.y / l, r.z / l} : v;
}

std::string file_stem(const std::string& path) {
    const size_t slash = path.find_last_of("/\\");
    const std::string base = slash == std::string::npos ? path : path.substr(slash + 1);
    const size_t dot = base.rfind('.');
    return dot == std::string::npos ? base : base.substr(0, dot);
}

void stl_put_f32(std::vector<uint8_t>& out, float v) {
    uint32_t bits = 0;
    std::memcpy(&bits, &v, sizeof(bits));
    out.push_back(static_cast<uint8_t>(bits & 0xff));
    out.push_back(static_cast<uint8_t>((bits >> 8) & 0xff));
    out.push_back(static_cast<uint8_t>((bits >> 16) & 0xff));
    out.push_back(static_cast<uint8_t>((bits >> 24) & 0xff));
}

void stl_put_u32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xff));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xff));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xff));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xff));
}

float stl_rd_f32(const uint8_t* p) {
    const uint32_t bits = static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
                          (static_cast<uint32_t>(p[2]) << 16) |
                          (static_cast<uint32_t>(p[3]) << 24);
    float v = 0.0f;
    std::memcpy(&v, &bits, sizeof(v));
    return v;
}

std::string stl_num(double v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.9g", v);
    return buf;
}

}  // namespace

bool stl_write(const Scene& scene, const std::string& path, bool ascii, std::string& err) {
    const std::vector<RenderMesh> meshes = render_meshes(scene);
    if (meshes.empty()) {
        err = "nothing to write: the scene has no mesh nodes";
        return false;
    }
    std::vector<StlTri> tris;
    for (const RenderMesh& rm : meshes) {
        const Mat4 w = scene.world_matrix(rm.node);
        for (size_t i = 0; i + 2 < rm.idx.size(); i += 3) {
            const Vec3 a = stl_apply_mat(w, rm.pos[rm.idx[i]]);
            const Vec3 b = stl_apply_mat(w, rm.pos[rm.idx[i + 1]]);
            const Vec3 c = stl_apply_mat(w, rm.pos[rm.idx[i + 2]]);
            tris.push_back({stl_facet_normal(a, b, c), a, b, c});
        }
    }
    if (tris.empty()) {
        err = "nothing to write: the scene has no triangles";
        return false;
    }
    if (ascii) {
        std::ostringstream out;
        out << "solid kilnz\n";
        for (const StlTri& t : tris) {
            out << " facet normal " << stl_num(t.n.x) << " " << stl_num(t.n.y) << " "
                << stl_num(t.n.z) << "\n";
            out << "  outer loop\n";
            out << "   vertex " << stl_num(t.a.x) << " " << stl_num(t.a.y) << " " << stl_num(t.a.z)
                << "\n";
            out << "   vertex " << stl_num(t.b.x) << " " << stl_num(t.b.y) << " " << stl_num(t.b.z)
                << "\n";
            out << "   vertex " << stl_num(t.c.x) << " " << stl_num(t.c.y) << " " << stl_num(t.c.z)
                << "\n";
            out << "  endloop\n";
            out << " endfacet\n";
        }
        out << "endsolid kilnz\n";
        const std::string text = out.str();
        return write_file_bytes(path, std::vector<uint8_t>(text.begin(), text.end()), err);
    }
    std::vector<uint8_t> bytes;
    const std::string header = "Kilnz STL export (binary)";
    bytes.insert(bytes.end(), header.begin(), header.end());
    bytes.resize(80, 0);
    stl_put_u32(bytes, static_cast<uint32_t>(tris.size()));
    for (const StlTri& t : tris) {
        stl_put_f32(bytes, t.n.x);
        stl_put_f32(bytes, t.n.y);
        stl_put_f32(bytes, t.n.z);
        stl_put_f32(bytes, t.a.x);
        stl_put_f32(bytes, t.a.y);
        stl_put_f32(bytes, t.a.z);
        stl_put_f32(bytes, t.b.x);
        stl_put_f32(bytes, t.b.y);
        stl_put_f32(bytes, t.b.z);
        stl_put_f32(bytes, t.c.x);
        stl_put_f32(bytes, t.c.y);
        stl_put_f32(bytes, t.c.z);
        bytes.push_back(0);
        bytes.push_back(0);  // attribute byte count
    }
    return write_file_bytes(path, bytes, err);
}

bool stl_starts_word(const std::string& s, const char* w) {
    const size_t n = std::strlen(w);
    return s.size() >= n && s.compare(0, n, w) == 0 &&
           (s.size() == n || s[n] == ' ' || s[n] == '\t');
}

bool stl_parse_ascii(const std::string& text, std::vector<StlTri>& tris, std::string& err) {
    // Strict line grammar: solid / facet normal / outer loop / 3x vertex /
    // endloop / endfacet / endsolid. A file that deviates is malformed,
    // not a reason to guess — and a binary file never survives this
    // grammar, which is what makes the sniff safe.
    std::istringstream in(text);
    std::string line;
    auto next_line = [&]() -> bool {
        while (std::getline(in, line)) {
            const size_t b = line.find_first_not_of(" \t\r");
            if (b == std::string::npos) continue;
            const size_t e = line.find_last_not_of(" \t\r");
            line = line.substr(b, e - b + 1);
            return true;
        }
        return false;
    };
    auto parse_vec3 = [](const std::string& s, Vec3& v) {
        std::istringstream ss(s);
        return static_cast<bool>(ss >> v.x >> v.y >> v.z);
    };
    if (!next_line() || !stl_starts_word(line, "solid")) {
        err = "not an ASCII STL file (missing 'solid')";
        return false;
    }
    while (next_line()) {
        if (stl_starts_word(line, "endsolid")) return true;
        if (!stl_starts_word(line, "facet normal")) {
            err = "malformed ASCII STL: expected 'facet normal', got '" + line + "'";
            return false;
        }
        StlTri t;
        if (!parse_vec3(line.substr(12), t.n)) {
            err = "malformed ASCII STL: bad facet normal '" + line + "'";
            return false;
        }
        if (!next_line() || line != "outer loop") {
            err = "malformed ASCII STL: expected 'outer loop'";
            return false;
        }
        Vec3* v[3] = {&t.a, &t.b, &t.c};
        for (int k = 0; k < 3; ++k) {
            if (!next_line() || !stl_starts_word(line, "vertex") ||
                !parse_vec3(line.substr(6), *v[k])) {
                err = "malformed ASCII STL: expected 'vertex x y z'";
                return false;
            }
        }
        if (!next_line() || line != "endloop") {
            err = "malformed ASCII STL: expected 'endloop'";
            return false;
        }
        if (!next_line() || line != "endfacet") {
            err = "malformed ASCII STL: expected 'endfacet'";
            return false;
        }
        tris.push_back(t);
    }
    err = "malformed ASCII STL: missing 'endsolid'";
    return false;
}

int stl_read(Scene& scene, const std::string& path, std::string& err,
             std::vector<std::string>& notes) {
    std::vector<uint8_t> bytes;
    if (!read_file_bytes(path, bytes, err)) return -1;
    if (bytes.empty()) {
        err = "empty STL file";
        return -1;
    }
    std::vector<StlTri> tris;
    bool ascii = false;
    {
        const std::string text(bytes.begin(), bytes.end());
        size_t i = 0;
        while (i < text.size() &&
               (text[i] == ' ' || text[i] == '\t' || text[i] == '\r' || text[i] == '\n'))
            ++i;
        const bool starts_solid = text.size() - i >= 5 && text.compare(i, 5, "solid") == 0;
        std::string perr;
        if (starts_solid && stl_parse_ascii(text, tris, perr)) {
            ascii = true;
        } else if (starts_solid) {
            // A binary file whose header starts with "solid" lands
            // here: the ASCII parse fails and the binary size check
            // below decides. The note names the failed parse so the
            // fallback is visible instead of silent.
            notes.push_back("STL header starts with 'solid' but the ASCII form does not parse (" +
                            perr + "); reading as binary");
        }
    }
    if (!ascii) {
        if (bytes.size() < 84) {
            err = "not a valid STL file (too small for a binary header)";
            return -1;
        }
        const uint32_t count = fbx_rd_u32(bytes.data() + 80);
        if (bytes.size() != 84 + static_cast<size_t>(count) * 50) {
            err = "not a valid STL file (binary triangle count " + std::to_string(count) +
                  " does not match the file size)";
            return -1;
        }
        tris.clear();
        for (uint32_t t = 0; t < count; ++t) {
            const uint8_t* r = bytes.data() + 84 + static_cast<size_t>(t) * 50;
            StlTri tri;
            tri.n = {stl_rd_f32(r), stl_rd_f32(r + 4), stl_rd_f32(r + 8)};
            tri.a = {stl_rd_f32(r + 12), stl_rd_f32(r + 16), stl_rd_f32(r + 20)};
            tri.b = {stl_rd_f32(r + 24), stl_rd_f32(r + 28), stl_rd_f32(r + 32)};
            tri.c = {stl_rd_f32(r + 36), stl_rd_f32(r + 40), stl_rd_f32(r + 44)};
            tris.push_back(tri);
        }
    }
    if (tris.empty()) {
        err = "STL file contains no triangles";
        return -1;
    }
    Mesh mesh;
    mesh.name = file_stem(path);
    for (const StlTri& t : tris) {
        const uint32_t base = static_cast<uint32_t>(mesh.positions.size());
        mesh.positions.push_back(t.a);
        mesh.positions.push_back(t.b);
        mesh.positions.push_back(t.c);
        Face f;
        f.v = {base, base + 1, base + 2};
        mesh.faces.push_back(f);
        // The stored facet normal is honoured when it is a real
        // direction; a zero stored normal falls back to the computed
        // one so no render vertex ends up with a zero normal.
        const float nl = std::sqrt(t.n.x * t.n.x + t.n.y * t.n.y + t.n.z * t.n.z);
        const Vec3 use = nl > 1e-9f ? Vec3{t.n.x / nl, t.n.y / nl, t.n.z / nl}
                                    : stl_facet_normal(t.a, t.b, t.c);
        for (int k = 0; k < 3; ++k) mesh.corner_attr.push_back(CornerAttr{use, {0, 0}, false});
    }
    mesh_sync_render(mesh);
    scene.meshes.push_back(std::move(mesh));
    const int mi = static_cast<int>(scene.meshes.size()) - 1;
    Material mat;
    mat.name = "Material";
    scene.materials.push_back(mat);
    Node n;
    n.type = NodeType::Mesh;
    n.name = scene.meshes[static_cast<size_t>(mi)].name;
    n.mesh = mi;
    n.material = static_cast<int>(scene.materials.size()) - 1;
    scene.add_node(n);
    notes.push_back("STL (" + std::string(ascii ? "ASCII" : "binary") + "): " +
                    std::to_string(tris.size()) +
                    " triangles in one merged mesh; flat shading reconstructed from facet normals");
    return 1;
}

// ---------------------------------------------------------------------------
// PLY (P3) — cleanroom PLY 1.0: ASCII write, ASCII + binary
// little-endian read, no new dependency.
//
// PLY is the one mesh format here that carries per-vertex data: normals,
// UVs and colours. The writer emits one merged vertex/face list with
// world transforms baked, quads preserved as 4-index faces (rebuilt
// from the render mesh's tri_face fan groups), per-vertex normals and
// UVs where the scene has them, and vertex colours from each mesh
// node's material albedo. The reader is property-driven: it reads
// whatever properties a file declares (x/y/z/nx/ny/nz/u/v or
// texture_u/texture_v/red/green/blue), skips unknown properties by
// type size, and refuses files it cannot represent instead of
// guessing. Vertex colours come back as the mean colour on the
// material albedo, and the note says so.
// ---------------------------------------------------------------------------

std::string ply_num(double v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.9g", v);
    return buf;
}

size_t ply_type_size(const std::string& t) {
    if (t == "char" || t == "uchar" || t == "int8" || t == "uint8") return 1;
    if (t == "short" || t == "ushort" || t == "int16" || t == "uint16") return 2;
    if (t == "int" || t == "uint" || t == "int32" || t == "uint32" || t == "float" ||
        t == "float32")
        return 4;
    if (t == "double" || t == "float64") return 8;
    return 0;
}

bool ply_type_is_int(const std::string& t) {
    return t == "char" || t == "uchar" || t == "int8" || t == "uint8" || t == "short" ||
           t == "ushort" || t == "int16" || t == "uint16" || t == "int" || t == "uint" ||
           t == "int32" || t == "uint32";
}

bool ply_write(const Scene& scene, const std::string& path, std::string& err) {
    struct PlyVert {
        Vec3 p, n;
        Vec2 uv;
        uint8_t r, g, b;
    };
    struct PlyFace {
        std::vector<uint32_t> v;
    };
    std::vector<PlyVert> verts;
    std::vector<PlyFace> faces;
    bool any_uv = false;
    for (size_t ni = 0; ni < scene.nodes.size(); ++ni) {
        const Node& node = scene.nodes[ni];
        if (node.type != NodeType::Mesh || node.mesh < 0 ||
            static_cast<size_t>(node.mesh) >= scene.meshes.size())
            continue;
        Mesh m = scene.meshes[static_cast<size_t>(node.mesh)];
        std::vector<Vec3> def;
        deform_positions(scene, static_cast<int>(ni), def);
        if (def.size() == m.positions.size()) m.positions = std::move(def);
        mesh_sync_render(m);
        if (m.indices.empty() || m.vertices.empty()) continue;
        const Mat4 w = scene.world_matrix(static_cast<int>(ni));
        const uint32_t base = static_cast<uint32_t>(verts.size());
        Vec3 rgb{0.72f, 0.73f, 0.76f};  // the default material albedo
        if (node.material >= 0 &&
            static_cast<size_t>(node.material) < scene.materials.size()) {
            const Material& mat = scene.materials[static_cast<size_t>(node.material)];
            rgb = mat.albedo_space == ColorSpace::Linear ? linear_to_srgb(mat.albedo)
                                                         : mat.albedo;
        }
        auto to_uchar = [](float c) {
            const float cl = std::max(0.0f, std::min(1.0f, c));
            return static_cast<uint8_t>(std::lround(cl * 255.0f));
        };
        const uint8_t cr = to_uchar(rgb.x), cg = to_uchar(rgb.y), cb = to_uchar(rgb.z);
        for (const Vertex& v : m.vertices) {
            PlyVert pv;
            pv.p = stl_apply_mat(w, v.p);
            pv.n = stl_xform_normal(w, v.n);
            pv.uv = v.uv;
            pv.r = cr;
            pv.g = cg;
            pv.b = cb;
            verts.push_back(pv);
        }
        if (m.has_uv) any_uv = true;
        // Rebuild the source faces from the tri_face fan groups: a
        // quad contributes two adjacent triangles sharing the fan
        // centre, so the polygon is the first triangle plus, for each
        // following triangle, the vertex that is neither the centre
        // nor the last polygon vertex.
        size_t t = 0;
        while (t < m.indices.size() / 3) {
            const int fi = m.tri_face[t];
            std::vector<uint32_t> poly;
            poly.push_back(m.indices[3 * t]);
            poly.push_back(m.indices[3 * t + 1]);
            poly.push_back(m.indices[3 * t + 2]);
            ++t;
            while (t < m.indices.size() / 3 && m.tri_face[t] == fi) {
                const uint32_t cand[3] = {m.indices[3 * t], m.indices[3 * t + 1],
                                          m.indices[3 * t + 2]};
                for (int k = 0; k < 3; ++k)
                    if (cand[k] != poly[0] && cand[k] != poly.back())
                        poly.push_back(cand[k]);
                ++t;
            }
            for (uint32_t& idx : poly) idx += base;
            faces.push_back({std::move(poly)});
        }
    }
    if (verts.empty() || faces.empty()) {
        err = "nothing to write: the scene has no triangles";
        return false;
    }
    std::ostringstream out;
    out << "ply\nformat ascii 1.0\ncomment exported by Kilnz (cleanroom PLY writer 1.0)\n";
    out << "element vertex " << verts.size() << "\n";
    out << "property float x\nproperty float y\nproperty float z\n";
    out << "property float nx\nproperty float ny\nproperty float nz\n";
    if (any_uv) out << "property float u\nproperty float v\n";
    out << "property uchar red\nproperty uchar green\nproperty uchar blue\n";
    out << "element face " << faces.size() << "\n";
    out << "property list uchar int vertex_indices\n";
    out << "end_header\n";
    for (const PlyVert& v : verts) {
        out << ply_num(v.p.x) << " " << ply_num(v.p.y) << " " << ply_num(v.p.z) << " "
            << ply_num(v.n.x) << " " << ply_num(v.n.y) << " " << ply_num(v.n.z);
        if (any_uv) out << " " << ply_num(v.uv.x) << " " << ply_num(v.uv.y);
        out << " " << static_cast<int>(v.r) << " " << static_cast<int>(v.g) << " "
            << static_cast<int>(v.b) << "\n";
    }
    for (const PlyFace& f : faces) {
        out << f.v.size();
        for (uint32_t idx : f.v) out << " " << idx;
        out << "\n";
    }
    const std::string text = out.str();
    return write_file_bytes(path, std::vector<uint8_t>(text.begin(), text.end()), err);
}

struct PlyProp {
    std::string name;
    std::string type;        // scalar type, or "" for a list
    bool is_list = false;
    std::string count_type;  // list only
    std::string item_type;   // list only
};

struct PlyElem {
    std::string name;
    int count = 0;
    std::vector<PlyProp> props;
};

int ply_read(Scene& scene, const std::string& path, std::string& err,
             std::vector<std::string>& notes) {
    std::vector<uint8_t> bytes;
    if (!read_file_bytes(path, bytes, err)) return -1;
    if (bytes.empty()) {
        err = "empty PLY file";
        return -1;
    }
    // Header: line-based, up to end_header. `pos` ends up at the
    // first body byte, which the binary path needs exactly.
    size_t pos = 0;
    auto next_header_line = [&](std::string& line) -> bool {
        if (pos >= bytes.size()) return false;
        size_t eol = pos;
        while (eol < bytes.size() && bytes[eol] != '\n') ++eol;
        line.assign(reinterpret_cast<const char*>(bytes.data() + pos), eol - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        pos = eol + 1;
        return true;
    };
    std::string line;
    if (!next_header_line(line) || line != "ply") {
        err = "not a PLY file (missing 'ply' magic)";
        return -1;
    }
    bool ascii = false, binary_le = false, saw_format = false;
    std::vector<PlyElem> elems;
    while (next_header_line(line)) {
        if (line == "end_header") break;
        std::istringstream ss(line);
        std::string kw;
        ss >> kw;
        if (kw == "comment" || kw == "obj_info") continue;
        if (kw == "format") {
            std::string fmt, ver;
            ss >> fmt >> ver;
            if (ver != "1.0") {
                err = "unsupported PLY version '" + ver + "' (only 1.0)";
                return -1;
            }
            if (fmt == "ascii") ascii = true;
            else if (fmt == "binary_little_endian") binary_le = true;
            else {
                err = "unsupported PLY format '" + fmt +
                      "' (ascii and binary_little_endian only)";
                return -1;
            }
            saw_format = true;
        } else if (kw == "element") {
            PlyElem e;
            ss >> e.name >> e.count;
            if (e.name.empty() || ss.fail() || e.count < 0) {
                err = "malformed PLY element line '" + line + "'";
                return -1;
            }
            elems.push_back(std::move(e));
        } else if (kw == "property") {
            if (elems.empty()) {
                err = "PLY property before any element";
                return -1;
            }
            std::string a;
            ss >> a;
            PlyProp p;
            if (a == "list") {
                ss >> p.count_type >> p.item_type >> p.name;
                p.is_list = true;
                if (p.count_type.empty() || p.item_type.empty() || p.name.empty()) {
                    err = "malformed PLY list property '" + line + "'";
                    return -1;
                }
            } else {
                p.type = a;
                ss >> p.name;
                p.is_list = false;
                if (p.name.empty()) {
                    err = "malformed PLY property '" + line + "'";
                    return -1;
                }
            }
            elems.back().props.push_back(std::move(p));
        } else {
            err = "unsupported PLY header line '" + line + "'";
            return -1;
        }
    }
    if (line != "end_header") {
        err = "malformed PLY file (missing 'end_header')";
        return -1;
    }
    if (!saw_format) {
        err = "malformed PLY file (missing 'format')";
        return -1;
    }
    const PlyElem* ve = nullptr;
    const PlyElem* fe = nullptr;
    for (const PlyElem& e : elems) {
        if (e.name == "vertex" && !ve) ve = &e;
        if (e.name == "face" && !fe) fe = &e;
    }
    if (!ve) {
        err = "PLY file has no vertex element";
        return -1;
    }
    auto prop_idx = [](const PlyElem& e, const std::string& name) -> int {
        for (size_t i = 0; i < e.props.size(); ++i)
            if (e.props[i].name == name) return static_cast<int>(i);
        return -1;
    };
    const int ix = prop_idx(*ve, "x"), iy = prop_idx(*ve, "y"), iz = prop_idx(*ve, "z");
    if (ix < 0 || iy < 0 || iz < 0) {
        err = "PLY vertex element has no x/y/z properties";
        return -1;
    }
    const int inx = prop_idx(*ve, "nx"), iny = prop_idx(*ve, "ny"), inz = prop_idx(*ve, "nz");
    int iu = prop_idx(*ve, "u");
    if (iu < 0) iu = prop_idx(*ve, "texture_u");
    int iv = prop_idx(*ve, "v");
    if (iv < 0) iv = prop_idx(*ve, "texture_v");
    const int ir = prop_idx(*ve, "red"), ig = prop_idx(*ve, "green"),
              ib = prop_idx(*ve, "blue");
    int face_list = -1;
    if (fe)
        for (size_t i = 0; i < fe->props.size(); ++i)
            if (fe->props[i].is_list &&
                (fe->props[i].name == "vertex_indices" || fe->props[i].name == "vertex_index"))
                face_list = static_cast<int>(i);
    if (!fe || face_list < 0) {
        err = "PLY file has no face vertex_indices list";
        return -1;
    }
    // Body: one row per element, in header order. ASCII reads tokens,
    // binary reads typed values; both produce the same four arrays.
    std::vector<Vec3> positions;
    std::vector<Vec3> normals;
    std::vector<Vec2> uvs;
    std::vector<std::array<int, 3>> colors;
    std::vector<std::vector<uint32_t>> faces;
    const bool want_normals = inx >= 0 && iny >= 0 && inz >= 0;
    const bool want_uvs = iu >= 0 && iv >= 0;
    const bool want_colors = ir >= 0 && ig >= 0 && ib >= 0;
    if (ascii) {
        std::istringstream body(std::string(
            reinterpret_cast<const char*>(bytes.data() + pos), bytes.size() - pos));
        auto next_token = [&](std::string& tok) -> bool {
            return static_cast<bool>(body >> tok);
        };
        auto next_num = [&](double& v) -> bool {
            std::string tok;
            if (!next_token(tok)) return false;
            try {
                size_t used = 0;
                v = std::stod(tok, &used);
                return used == tok.size();
            } catch (...) {
                return false;
            }
        };
        for (const PlyElem& e : elems) {
            const bool is_vertex = (&e == ve);
            const bool is_face = (&e == fe);
            for (int r = 0; r < e.count; ++r) {
                if (is_vertex) {
                    Vec3 p{0, 0, 0}, n{0, 0, 0};
                    Vec2 uv{0, 0};
                    std::array<int, 3> col{0, 0, 0};
                    for (size_t pi = 0; pi < e.props.size(); ++pi) {
                        double v = 0.0;
                        if (!next_num(v)) {
                            err = "truncated PLY file (vertex data ends early)";
                            return -1;
                        }
                        const int i = static_cast<int>(pi);
                        if (i == ix) p.x = static_cast<float>(v);
                        if (i == iy) p.y = static_cast<float>(v);
                        if (i == iz) p.z = static_cast<float>(v);
                        if (i == inx) n.x = static_cast<float>(v);
                        if (i == iny) n.y = static_cast<float>(v);
                        if (i == inz) n.z = static_cast<float>(v);
                        if (i == iu) uv.x = static_cast<float>(v);
                        if (i == iv) uv.y = static_cast<float>(v);
                        if (i == ir) col[0] = static_cast<int>(std::lround(v));
                        if (i == ig) col[1] = static_cast<int>(std::lround(v));
                        if (i == ib) col[2] = static_cast<int>(std::lround(v));
                    }
                    positions.push_back(p);
                    if (want_normals) normals.push_back(n);
                    if (want_uvs) uvs.push_back(uv);
                    if (want_colors) colors.push_back(col);
                } else if (is_face) {
                    std::vector<uint32_t> idx;
                    for (size_t pi = 0; pi < e.props.size(); ++pi) {
                        const PlyProp& pr = e.props[pi];
                        if (pr.is_list) {
                            double c = 0.0;
                            if (!next_num(c) || c < 0.0 || c > 1024.0) {
                                err = "malformed PLY face list";
                                return -1;
                            }
                            const int n = static_cast<int>(c);
                            for (int k = 0; k < n; ++k) {
                                double v = 0.0;
                                if (!next_num(v)) {
                                    err = "truncated PLY file (face data ends early)";
                                    return -1;
                                }
                                if (static_cast<int>(pi) == face_list)
                                    idx.push_back(static_cast<uint32_t>(v));
                            }
                        } else {
                            double v = 0.0;
                            if (!next_num(v)) {
                                err = "truncated PLY file (face data ends early)";
                                return -1;
                            }
                        }
                    }
                    faces.push_back(std::move(idx));
                } else {
                    // Any other element (edge, material, ...): consume
                    // its rows and ignore them.
                    for (size_t pi = 0; pi < e.props.size(); ++pi) {
                        const PlyProp& pr = e.props[pi];
                        if (pr.is_list) {
                            double c = 0.0;
                            if (!next_num(c) || c < 0.0 || c > 1024.0) {
                                err = "malformed PLY list property";
                                return -1;
                            }
                            for (int k = 0; k < static_cast<int>(c); ++k) {
                                double v = 0.0;
                                if (!next_num(v)) {
                                    err = "truncated PLY file";
                                    return -1;
                                }
                            }
                        } else {
                            double v = 0.0;
                            if (!next_num(v)) {
                                err = "truncated PLY file";
                                return -1;
                            }
                        }
                    }
                }
            }
        }
    } else if (binary_le) {
        const uint8_t* p = bytes.data() + pos;
        const uint8_t* end = bytes.data() + bytes.size();
        auto read_scalar = [&](const std::string& type, double& v) -> bool {
            const size_t n = ply_type_size(type);
            if (n == 0 || static_cast<size_t>(end - p) < n) return false;
            if (type == "float" || type == "float32") {
                float f = 0.0f;
                std::memcpy(&f, p, 4);
                v = f;
            } else if (type == "double" || type == "float64") {
                double d = 0.0;
                std::memcpy(&d, p, 8);
                v = d;
            } else if (n == 1) {
                v = ply_type_is_int(type) && (type == "char" || type == "int8")
                        ? static_cast<int8_t>(*p)
                        : *p;
            } else if (n == 2) {
                uint16_t u = static_cast<uint16_t>(p[0] | (p[1] << 8));
                v = (type == "short" || type == "int16") ? static_cast<int16_t>(u) : u;
            } else {
                uint32_t u = static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
                             (static_cast<uint32_t>(p[2]) << 16) |
                             (static_cast<uint32_t>(p[3]) << 24);
                v = (type == "int" || type == "int32") ? static_cast<int32_t>(u) : u;
            }
            p += n;
            return true;
        };
        for (const PlyElem& e : elems) {
            const bool is_vertex = (&e == ve);
            const bool is_face = (&e == fe);
            for (int r = 0; r < e.count; ++r) {
                if (is_vertex) {
                    Vec3 pnt{0, 0, 0}, nrm{0, 0, 0};
                    Vec2 uv{0, 0};
                    std::array<int, 3> col{0, 0, 0};
                    for (size_t pi = 0; pi < e.props.size(); ++pi) {
                        double v = 0.0;
                        if (!read_scalar(e.props[pi].type, v)) {
                            err = "truncated PLY file (vertex data ends early)";
                            return -1;
                        }
                        const int i = static_cast<int>(pi);
                        if (i == ix) pnt.x = static_cast<float>(v);
                        if (i == iy) pnt.y = static_cast<float>(v);
                        if (i == iz) pnt.z = static_cast<float>(v);
                        if (i == inx) nrm.x = static_cast<float>(v);
                        if (i == iny) nrm.y = static_cast<float>(v);
                        if (i == inz) nrm.z = static_cast<float>(v);
                        if (i == iu) uv.x = static_cast<float>(v);
                        if (i == iv) uv.y = static_cast<float>(v);
                        if (i == ir) col[0] = static_cast<int>(std::lround(v));
                        if (i == ig) col[1] = static_cast<int>(std::lround(v));
                        if (i == ib) col[2] = static_cast<int>(std::lround(v));
                    }
                    positions.push_back(pnt);
                    if (want_normals) normals.push_back(nrm);
                    if (want_uvs) uvs.push_back(uv);
                    if (want_colors) colors.push_back(col);
                } else if (is_face) {
                    std::vector<uint32_t> idx;
                    for (size_t pi = 0; pi < e.props.size(); ++pi) {
                        const PlyProp& pr = e.props[pi];
                        if (pr.is_list) {
                            if (!ply_type_is_int(pr.count_type) || ply_type_size(pr.count_type) == 0 ||
                                ply_type_size(pr.item_type) == 0) {
                                err = "malformed PLY face list (bad list types)";
                                return -1;
                            }
                            double c = 0.0;
                            if (!read_scalar(pr.count_type, c) || c < 0.0 || c > 1024.0) {
                                err = "malformed PLY face list";
                                return -1;
                            }
                            for (int k = 0; k < static_cast<int>(c); ++k) {
                                double v = 0.0;
                                if (!read_scalar(pr.item_type, v)) {
                                    err = "truncated PLY file (face data ends early)";
                                    return -1;
                                }
                                if (static_cast<int>(pi) == face_list)
                                    idx.push_back(static_cast<uint32_t>(v));
                            }
                        } else {
                            double v = 0.0;
                            if (!read_scalar(pr.type, v)) {
                                err = "truncated PLY file (face data ends early)";
                                return -1;
                            }
                        }
                    }
                    faces.push_back(std::move(idx));
                } else {
                    for (size_t pi = 0; pi < e.props.size(); ++pi) {
                        const PlyProp& pr = e.props[pi];
                        if (pr.is_list) {
                            if (!ply_type_is_int(pr.count_type) || ply_type_size(pr.count_type) == 0 ||
                                ply_type_size(pr.item_type) == 0) {
                                err = "malformed PLY list property";
                                return -1;
                            }
                            double c = 0.0;
                            if (!read_scalar(pr.count_type, c) || c < 0.0 || c > 1024.0) {
                                err = "malformed PLY list property";
                                return -1;
                            }
                            for (int k = 0; k < static_cast<int>(c); ++k) {
                                double v = 0.0;
                                if (!read_scalar(pr.item_type, v)) {
                                    err = "truncated PLY file";
                                    return -1;
                                }
                            }
                        } else {
                            double v = 0.0;
                            if (!read_scalar(pr.type, v)) {
                                err = "truncated PLY file";
                                return -1;
                            }
                        }
                    }
                }
            }
        }
    } else {
        err = "malformed PLY file (no usable format line)";
        return -1;
    }
    if (faces.empty()) {
        err = "PLY file contains no faces";
        return -1;
    }
    Mesh mesh;
    mesh.name = file_stem(path);
    mesh.positions = positions;
    int dropped = 0;
    for (const auto& f : faces) {
        if (f.size() < 3) {
            ++dropped;
            continue;
        }
        for (uint32_t idx : f)
            if (idx >= positions.size()) {
                err = "PLY face references vertex " + std::to_string(idx) + " of " +
                      std::to_string(positions.size());
                return -1;
            }
        Face face;
        face.v = f;
        mesh.faces.push_back(face);
        // Corner attributes, three per fan triangle, in fan order —
        // the layout mesh_sync_render requires.
        for (size_t k = 1; k + 1 < f.size(); ++k) {
            const uint32_t tri[3] = {f[0], f[k], f[k + 1]};
            const Vec3 gn = stl_facet_normal(positions[tri[0]], positions[tri[1]],
                                             positions[tri[2]]);
            for (int c = 0; c < 3; ++c) {
                CornerAttr ca;
                ca.n = (want_normals && tri[c] < normals.size()) ? normals[tri[c]] : gn;
                if (want_uvs && tri[c] < uvs.size()) {
                    ca.uv = uvs[tri[c]];
                    ca.has_uv = true;
                }
                mesh.corner_attr.push_back(ca);
            }
        }
    }
    if (mesh.faces.empty()) {
        err = "PLY file contains no usable faces";
        return -1;
    }
    mesh_sync_render(mesh);
    scene.meshes.push_back(std::move(mesh));
    const int mi = static_cast<int>(scene.meshes.size()) - 1;
    Material mat;
    mat.name = "Material";
    if (want_colors && !colors.empty()) {
        double sr = 0.0, sg = 0.0, sb = 0.0;
        for (const auto& c : colors) {
            sr += c[0];
            sg += c[1];
            sb += c[2];
        }
        const double n = static_cast<double>(colors.size());
        const int mr = static_cast<int>(std::lround(sr / n));
        const int mg = static_cast<int>(std::lround(sg / n));
        const int mb = static_cast<int>(std::lround(sb / n));
        mat.albedo = {static_cast<float>(mr) / 255.0f, static_cast<float>(mg) / 255.0f,
                      static_cast<float>(mb) / 255.0f};
        mat.albedo_space = ColorSpace::SRGB;
        notes.push_back("mean vertex colour (" + std::to_string(mr) + ", " + std::to_string(mg) +
                        ", " + std::to_string(mb) +
                        ") applied to the material albedo; per-vertex colours are not stored "
                        "separately");
    }
    scene.materials.push_back(mat);
    Node node;
    node.type = NodeType::Mesh;
    node.name = scene.meshes[static_cast<size_t>(mi)].name;
    node.mesh = mi;
    node.material = static_cast<int>(scene.materials.size()) - 1;
    scene.add_node(node);
    if (dropped > 0)
        notes.push_back("dropped " + std::to_string(dropped) +
                        " degenerate face(s) with fewer than 3 indices");
    notes.push_back("PLY (" + std::string(ascii ? "ASCII" : "binary_little_endian") + "): " +
                    std::to_string(mesh.faces.size()) + " face(s), " +
                    std::to_string(positions.size()) + " vertices in one merged mesh");
    return 1;
}

InteropResult interop_lossy_predict_op(const Scene& scene, const nlohmann::json& op) {
    const std::string format = lower_str(json_str(op, "format", ""));
    if (format.empty()) return fail_result("interop_lossy_predict needs 'format'");
    const FormatCaps* caps = find_caps(format);
    if (!caps)
        return fail_result("interop_lossy_predict: unknown format '" + format +
                           "' (glb, fbx, obj, step, iges, usd, usdz, abc, stl, ply)");
    const std::vector<LossItem> lost = predict_loss(scene, *caps);
    nlohmann::json d;
    d["format"] = caps->format;
    d["lossy"] = !lost.empty();
    d["lost"] = loss_json(lost);
    d["lost_count"] = static_cast<int>(lost.size());
    d["note"] = caps->loss_note;
    return ok_result(std::string("format ") + caps->format + (lost.empty() ? " is lossless for this scene"
                                                                          : " loses " +
                                                                                std::to_string(lost.size()) +
                                                                                " intent item(s)"),
                     d);
}

InteropResult interop_intent_preserving_op(const Scene& scene, const nlohmann::json& op) {
    const std::string format = lower_str(json_str(op, "format", ""));
    if (format.empty()) return fail_result("interop_intent_preserving needs 'format'");
    const FormatCaps* caps = find_caps(format);
    if (!caps)
        return fail_result("interop_intent_preserving: unknown format '" + format +
                           "' (glb, fbx, obj, step, iges, usd, usdz, abc, stl, ply)");
    const std::vector<LossItem> lost = predict_loss(scene, *caps);
    nlohmann::json d;
    d["format"] = caps->format;
    d["lost"] = loss_json(lost);
    d["lost_count"] = static_cast<int>(lost.size());
    std::vector<std::string> preserved;
    if (caps->geometry) preserved.push_back("geometry");
    if (caps->uv && scene_has_uvs(scene)) preserved.push_back("UVs");
    if (caps->normals) preserved.push_back("normals");
    if (caps->skin && scene_has_skin(scene)) preserved.push_back("skinning");
    if (caps->animation && scene_has_clips(scene)) preserved.push_back("animation");
    if (caps->pbr) preserved.push_back("PBR materials");
    else if (caps->phong)
        preserved.push_back("materials as Phong (diffuse/specular/shininess)");
    if (caps->hierarchy) preserved.push_back("node hierarchy");
    if (caps->lights && scene_has_lights(scene)) preserved.push_back("lights");
    d["preserved"] = preserved;
    nlohmann::json approx = nlohmann::json::array();
    for (const LossItem& l : lost)
        if (!l.approximation.empty())
            approx.push_back({{"item", l.item}, {"approximation", l.approximation}});
    d["approximated"] = approx;
    const std::string path = json_str(op, "path", "");
    d["written"] = false;
    if (!path.empty()) {
        std::string err;
        if (!write_format(scene, format, path, err))
            return fail_result("interop_intent_preserving: " + err);
        d["written"] = true;
        d["path"] = path;
    }
    return ok_result(std::string("format ") + caps->format + ": " +
                         std::to_string(preserved.size()) + " intent item(s) preserved, " +
                         std::to_string(lost.size()) + " lost" +
                         (path.empty() ? " (dry run, no file written)" : " (written to " + path + ")"),
                     d);
}

InteropResult interop_auto_format_op(const Scene& scene, const nlohmann::json& op) {
    const std::string target = lower_str(json_str(op, "target", ""));
    if (target.empty()) return fail_result("interop_auto_format needs 'target'");
    if (!valid_target(target))
        return fail_result("interop_auto_format: unknown target '" + target +
                           "' (unity, godot, unreal, blender)");
    const std::vector<std::string> formats = {"glb", "fbx", "obj", "step", "iges",
                                              "usd", "usdz", "abc", "stl", "ply"};
    struct Scored {
        std::string format;
        int score;
        std::vector<std::string> adjustments;
    };
    std::vector<Scored> scored;
    for (const std::string& f : formats) {
        const FormatCaps* caps = find_caps(f);
        int score = base_format_score(target, f);
        std::vector<std::string> adj;
        if (scene_has_skin(scene) && !caps->skin) {
            score -= 50;
            adj.push_back("scene is skinned and " + f + " carries no skinning (-50)");
        }
        if (scene_has_clips(scene) && !caps->animation) {
            score -= 50;
            adj.push_back("scene is animated and " + f + " carries no animation (-50)");
        }
        if (scene_has_textures(scene) && !caps->textures_embedded) {
            score -= 10;
            adj.push_back("scene has textures and " + f + " does not embed them (-10)");
        }
        if (scene_has_lights(scene) && !caps->lights) {
            score -= 10;
            adj.push_back("scene has lights and " + f + " carries no lights (-10)");
        }
        scored.push_back({f, score, adj});
    }
    std::sort(scored.begin(), scored.end(),
              [](const Scored& a, const Scored& b) { return a.score > b.score; });
    nlohmann::json ranking = nlohmann::json::array();
    for (const Scored& s : scored)
        ranking.push_back(
            {{"format", s.format}, {"score", s.score}, {"adjustments", s.adjustments}});
    nlohmann::json d;
    d["target"] = target;
    d["recommended"] = scored.front().format;
    d["ranking"] = ranking;
    return ok_result("recommended format for " + target + " is " + scored.front().format +
                         " (score " + std::to_string(scored.front().score) + ")",
                     d);
}

InteropResult interop_multi_target_op(const Scene& scene, const nlohmann::json& op) {
    std::vector<std::string> targets = {"unity", "godot", "unreal"};
    if (op.contains("targets") && op["targets"].is_array()) {
        targets.clear();
        for (const auto& t : op["targets"])
            if (t.is_string()) targets.push_back(lower_str(t.get<std::string>()));
    }
    if (targets.empty()) return fail_result("interop_multi_target: no targets given");
    nlohmann::json per_target = nlohmann::json::object();
    int errors = 0, warnings = 0;
    for (const std::string& t : targets) {
        if (!valid_target(t))
            return fail_result("interop_multi_target: unknown target '" + t + "'");
        const std::vector<TargetIssue> issues = target_checks(scene, t);
        nlohmann::json arr = nlohmann::json::array();
        int e = 0, w = 0;
        for (const TargetIssue& i : issues) {
            arr.push_back(issue_json(i));
            if (i.severity == "error") ++e;
            if (i.severity == "warning") ++w;
        }
        errors += e;
        warnings += w;
        per_target[t] = {{"errors", e}, {"warnings", w}, {"issues", arr}};
    }
    nlohmann::json d;
    d["targets"] = targets;
    d["per_target"] = per_target;
    d["errors"] = errors;
    d["warnings"] = warnings;
    d["pass"] = errors == 0;
    return ok_result(errors == 0
                         ? "asset passes all " + std::to_string(targets.size()) +
                               " targets (" + std::to_string(warnings) + " warning(s))"
                         : "asset fails " + std::to_string(errors) + " check(s) across " +
                               std::to_string(targets.size()) + " targets",
                     d);
}

namespace {

// Scratch files honour TMPDIR (the host /tmp can be a small tmpfs;
// a full one truncates exports and reads as a format failure).
std::string scratch_dir() {
    const char* tmp = std::getenv("TMPDIR");
    std::string dir = tmp && *tmp ? tmp : "/tmp";
    while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
    return dir;
}
}  // namespace

InteropResult interop_roundtrip_gate_op(const Scene& scene, const nlohmann::json& op) {
    std::vector<std::string> formats = {"glb", "fbx", "obj", "step", "iges",
                                        "usd", "usdz", "abc", "stl", "ply"};
    if (op.contains("formats") && op["formats"].is_array()) {
        formats.clear();
        for (const auto& f : op["formats"])
            if (f.is_string()) formats.push_back(lower_str(f.get<std::string>()));
    }
    if (formats.empty()) return fail_result("interop_roundtrip_gate: no formats given");
    const std::string dir = json_str(op, "dir", scratch_dir() + "/kilnz-roundtrip");
    // The gate owns its scratch directory: a caller passes a fresh tmp
    // path, and every format failing on a missing directory would make
    // the gate report a format problem that is really a setup problem.
    {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        if (ec)
            return fail_result("interop_roundtrip_gate: cannot create directory '" + dir +
                               "': " + ec.message());
    }
    // The gate compares geometry only: mesh/triangle/vertex counts,
    // volume and bounds. UVs, normals and materials are the loss
    // model's job (H01/H02), not the round-trip gate's.
    auto measure = [](const Scene& s) {
        nlohmann::json m;
        const std::vector<RenderMesh> meshes = render_meshes(s);
        int tris = 0;
        size_t verts = 0;
        double vol = 0.0;
        Vec3 lo{0, 0, 0}, hi{0, 0, 0};
        bool first = true;
        for (const RenderMesh& rm : meshes) {
            tris += static_cast<int>(rm.idx.size()) / 3;
            verts += rm.pos.size();
            vol += std::fabs(mesh_volume(rm));
            Vec3 l, h;
            mesh_bounds(rm, l, h);
            if (first) {
                lo = l;
                hi = h;
                first = false;
            } else {
                lo.x = std::min(lo.x, l.x);
                lo.y = std::min(lo.y, l.y);
                lo.z = std::min(lo.z, l.z);
                hi.x = std::max(hi.x, h.x);
                hi.y = std::max(hi.y, h.y);
                hi.z = std::max(hi.z, h.z);
            }
        }
        m["meshes"] = static_cast<int>(meshes.size());
        m["triangles"] = tris;
        m["vertices"] = static_cast<int>(verts);
        m["volume"] = vol;
        m["bounds_min"] = {lo.x, lo.y, lo.z};
        m["bounds_max"] = {hi.x, hi.y, hi.z};
        return m;
    };
    const nlohmann::json before = measure(scene);
    nlohmann::json results = nlohmann::json::array();
    bool all_pass = true;
    for (const std::string& f : formats) {
        const FormatCaps* caps = find_caps(f);
        if (!caps) {
            results.push_back({{"format", f}, {"pass", false}, {"error", "unknown format"}});
            all_pass = false;
            continue;
        }
        const std::string ext = f == "fbx" ? "fbx" : f;
        const std::string path = dir + "/roundtrip." + ext;
        std::string err;
        nlohmann::json r;
        r["format"] = f;
        if (!write_format(scene, f, path, err)) {
            r["pass"] = false;
            r["error"] = "write failed: " + err;
            results.push_back(r);
            all_pass = false;
            continue;
        }
        Scene scratch;
        std::vector<std::string> notes;
        const int read = read_format(scratch, f, path, err, notes);
        if (read < 0) {
            r["pass"] = false;
            r["error"] = "read failed: " + err;
            results.push_back(r);
            all_pass = false;
            continue;
        }
        const nlohmann::json after = measure(scratch);
        const int tri_diff = std::abs(after["triangles"].get<int>() - before["triangles"].get<int>());
        const double vol_before = before["volume"].get<double>();
        const double vol_after = after["volume"].get<double>();
        const double vol_err = vol_before > 0.0 ? std::fabs(vol_after - vol_before) / vol_before : 0.0;
        double bound_err = 0.0;
        for (int k = 0; k < 3; ++k) {
            const double b0 = before["bounds_max"][k].get<double>() - before["bounds_min"][k].get<double>();
            const double b1 = after["bounds_max"][k].get<double>() - after["bounds_min"][k].get<double>();
            if (b0 > 0.0) bound_err = std::max(bound_err, std::fabs(b1 - b0) / b0);
        }
        // A format that merges every mesh into one (STL, PLY, IGES)
        // cannot preserve the mesh count; triangles, volume and
        // bounds are the comparison for those, and the result says so.
        const bool pass = tri_diff == 0 && vol_err <= 0.01 && bound_err <= 0.01 &&
                          (caps->merges_meshes ||
                           after["meshes"].get<int>() == before["meshes"].get<int>());
        r["pass"] = pass;
        if (caps->merges_meshes)
            r["note"] = "format stores a single merged mesh; mesh count is not compared";
        r["triangles_before"] = before["triangles"];
        r["triangles_after"] = after["triangles"];
        r["volume_error"] = vol_err;
        r["bounds_error"] = bound_err;
        r["meshes_after"] = after["meshes"];
        if (!notes.empty()) r["notes"] = notes;
        if (!pass) all_pass = false;
        results.push_back(r);
    }
    nlohmann::json d;
    d["pass"] = all_pass;
    d["formats"] = results;
    d["dir"] = dir;
    return ok_result(all_pass ? "round-trip gate passes for all formats"
                             : "round-trip gate fails for one or more formats",
                     d);
}

InteropResult interop_extension_aware_op(const Scene& scene, const nlohmann::json& op) {
    (void)scene;
    const std::string path = json_str(op, "path", "");
    if (path.empty()) return fail_result("interop_extension_aware needs 'path'");
    std::vector<uint8_t> bytes;
    std::string err;
    if (!read_file_bytes(path, bytes, err)) return fail_result(err);
    nlohmann::json doc;
    const std::string ext = file_ext_lower(path);
    if (ext == ".glb") {
        // GLB: 12-byte header, then chunks (length u32, type u32).
        if (bytes.size() < 20 || std::memcmp(bytes.data(), "glTF", 4) != 0)
            return fail_result("not a GLB file (missing glTF magic)");
        const uint32_t chunk_len = fbx_rd_u32(bytes.data() + 12);
        const uint32_t chunk_type = fbx_rd_u32(bytes.data() + 16);
        if (chunk_type != 0x4E4F534A || 20 + chunk_len > bytes.size())
            return fail_result("GLB file has no JSON chunk");
        try {
            doc = nlohmann::json::parse(bytes.begin() + 20, bytes.begin() + 20 + chunk_len);
        } catch (const std::exception& e) {
            return fail_result(std::string("GLB JSON chunk does not parse: ") + e.what());
        }
    } else if (ext == ".gltf") {
        try {
            doc = nlohmann::json::parse(bytes.begin(), bytes.end());
        } catch (const std::exception& e) {
            return fail_result(std::string("glTF file does not parse: ") + e.what());
        }
    } else {
        return fail_result("interop_extension_aware expects a .glb or .gltf file, got '" + ext + "'");
    }
    // Extensions used anywhere: top level, per mesh primitive, per
    // texture, per material.
    std::set<std::string> used, required;
    auto collect = [&](const nlohmann::json& j) {
        if (j.contains("extensionsUsed") && j["extensionsUsed"].is_array())
            for (const auto& e : j["extensionsUsed"])
                if (e.is_string()) used.insert(e.get<std::string>());
        if (j.contains("extensionsRequired") && j["extensionsRequired"].is_array())
            for (const auto& e : j["extensionsRequired"])
                if (e.is_string()) required.insert(e.get<std::string>());
    };
    collect(doc);
    std::map<std::string, int> meshes_affected;
    auto scan_ext = [&](const nlohmann::json& j) {
        if (!j.is_object() || !j.contains("extensions")) return;
        for (auto it = j["extensions"].begin(); it != j["extensions"].end(); ++it)
            used.insert(it.key());
    };
    if (doc.contains("meshes") && doc["meshes"].is_array()) {
        for (const auto& m : doc["meshes"]) {
            if (!m.contains("primitives")) continue;
            for (const auto& p : m["primitives"]) {
                scan_ext(p);
                if (p.contains("extensions")) {
                    for (auto it = p["extensions"].begin(); it != p["extensions"].end(); ++it)
                        meshes_affected[it.key()]++;
                }
            }
        }
    }
    if (doc.contains("textures") && doc["textures"].is_array())
        for (const auto& t : doc["textures"]) scan_ext(t);
    if (doc.contains("materials") && doc["materials"].is_array())
        for (const auto& m : doc["materials"]) scan_ext(m);
    // Support verdicts. The three compression extensions are the
    // proposal's named set; kiln has no decoder for any of them
    // (libdraco headers are not installed, no meshopt decoder, no
    // BasisU decoder), so a mesh that exists only in compressed form
    // is unusable here — reported, never silently dropped.
    nlohmann::json arr = nlohmann::json::array();
    for (const std::string& e : used) {
        std::string support, handling;
        if (e == "KHR_draco_mesh_compression") {
            support = "unsupported";
            handling = "no Draco decoder in kiln (libdraco headers are not installed); "
                       "primitives compressed with Draco have no uncompressed fallback and "
                       "cannot be read — the file must be re-exported without Draco";
        } else if (e == "EXT_meshopt_compression") {
            support = "unsupported";
            handling = "no meshopt decoder in kiln; meshopt-compressed buffer views cannot "
                       "be read — re-export without meshopt compression";
        } else if (e == "KHR_texture_basisu") {
            support = "unsupported";
            handling = "no BasisU/KTX2 decoder in kiln; textures in KTX2 form cannot be "
                       "decoded — re-export with PNG/JPEG textures";
        } else if (e == "KHR_lights_punctual") {
            support = "supported";
            handling = "kiln's glTF reader imports punctual lights";
        } else if (e == "KHR_materials_transmission" ||
                   e == "KHR_materials_volume" || e == "KHR_materials_ior" ||
                   e == "KHR_materials_specular") {
            support = "supported";
            handling = "kiln carries transmission/volume/ior/specular factors "
                       "field-for-field (v5 slice 6); texture forms are named "
                       "in dropped_attributes, factors still imported";
        } else if (e == "KHR_materials_pbrSpecularGlossiness" ||
                   e == "KHR_materials_unlit" || e == "KHR_materials_clearcoat") {
            support = "partial";
            handling = "kiln's glTF reader records the extension as unsupported and keeps the "
                       "base PBR material; the extension's extra channels are not carried";
        } else if (e == "KHR_texture_transform") {
            support = "partial";
            handling = "kiln's glTF reader records the extension; UV transform offsets are "
                       "not applied on import";
        } else {
            support = "unknown";
            handling = "kiln has no verdict for this extension; it is left to the glTF reader, "
                       "which names unsupported extensions in its import stats";
        }
        nlohmann::json item = {{"extension", e},
                               {"required", required.count(e) > 0},
                               {"support", support},
                               {"handling", handling}};
        auto mit = meshes_affected.find(e);
        if (mit != meshes_affected.end()) item["meshes_affected"] = mit->second;
        arr.push_back(item);
    }
    nlohmann::json d;
    d["path"] = path;
    d["extensions"] = arr;
    d["extension_count"] = static_cast<int>(used.size());
    bool blocked = false;
    for (const auto& item : arr)
        if (item["support"] == "unsupported" && item["required"].get<bool>()) blocked = true;
    d["readable"] = !blocked;
    return ok_result(blocked ? "file uses a required compression extension kiln cannot decode"
                            : "file's extensions are handled or reported",
                     d);
}

// --- Shared rig helpers (H09/H10) ------------------------------------------

std::string norm_bone_name(const std::string& s) {
    // Lowercase, drop separators, strip a side marker (left/right,
    // or a bare L/R that the original wrote as a separate token such
    // as "L_Arm" — a leading l/r is only stripped when the remainder
    // is a known bone word, so "leg" never becomes "eg").
    static const std::set<std::string> known = {
        "upperarm", "forearm", "arm",   "thigh", "shin",   "calf",  "leg",
        "hand",     "wrist",    "foot", "ankle", "spine",  "torso", "chest",
        "back",     "hips",     "pelvis", "hip", "head",   "skull", "neck",
        "throat",   "shoulder", "clavicle", "toe", "toes", "finger", "fingers",
        "root",     "hips",     "pelvis",
    };
    std::string out;
    for (char c : s) {
        if (c == '_' || c == '-' || c == ' ' || c == '.') continue;
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    if (out.size() > 4 && out.rfind("left", 0) == 0) out = out.substr(4);
    if (out.size() > 5 && out.rfind("right", 0) == 0) out = out.substr(5);
    if (out.size() > 4 && out.substr(out.size() - 4) == "left")
        out = out.substr(0, out.size() - 4);
    if (out.size() > 5 && out.substr(out.size() - 5) == "right")
        out = out.substr(0, out.size() - 5);
    if (out.size() > 1 && (out[0] == 'l' || out[0] == 'r')) {
        const std::string rest = out.substr(1);
        if (known.count(rest)) out = rest;
    }
    if (out.size() > 1 && (out.back() == 'l' || out.back() == 'r')) {
        const std::string rest = out.substr(0, out.size() - 1);
        if (known.count(rest)) out = rest;
    }
    return out;
}

// Synonym groups: names that mean the same bone in different rigs.
bool bone_synonym(const std::string& a, const std::string& b) {
    static const std::vector<std::vector<std::string>> groups = {
        {"upperarm", "armupper", "arm"},
        {"forearm", "lowerarm", "arm lower"},
        {"thigh", "upperleg", "legupper", "leg"},
        {"shin", "calf", "lowerleg", "leglower"},
        {"hand", "wrist"},
        {"foot", "ankle"},
        {"spine", "torso", "chest", "back"},
        {"hips", "pelvis", "hip"},
        {"head", "skull"},
        {"neck", "throat"},
        {"shoulder", "clavicle"},
        {"toe", "toes"},
        {"finger", "fingers"},
    };
    for (const auto& g : groups) {
        bool has_a = false, has_b = false;
        for (const std::string& w : g) {
            if (a == w) has_a = true;
            if (b == w) has_b = true;
        }
        if (has_a && has_b) return true;
    }
    return false;
}

struct BoneInfo {
    std::string name;
    int index = -1;
    int depth = 0;
    float length = 0.0f;
    std::string parent;
};

// Walk a bone hierarchy from `root` (breadth-first), one entry per bone.
std::vector<BoneInfo> collect_bones(const Scene& scene, const std::string& root) {
    std::vector<BoneInfo> out;
    const int ri = scene.find_node(root);
    if (ri < 0) return out;
    std::vector<std::pair<int, int>> queue = {{ri, 0}};
    std::set<int> seen;
    while (!queue.empty()) {
        const auto cur = queue.front();
        queue.erase(queue.begin());
        const int ni = cur.first;
        if (seen.count(ni)) continue;
        seen.insert(ni);
        const Node& n = scene.nodes[static_cast<size_t>(ni)];
        if (n.type != NodeType::Bone && ni != ri) continue;
        BoneInfo bi;
        bi.name = n.name;
        bi.index = ni;
        bi.depth = cur.second;
        bi.length = n.bone_length;
        if (n.parent >= 0) bi.parent = scene.nodes[static_cast<size_t>(n.parent)].name;
        out.push_back(bi);
        for (size_t i = 0; i < scene.nodes.size(); ++i)
            if (scene.nodes[i].parent == ni) queue.push_back({static_cast<int>(i), cur.second + 1});
    }
    return out;
}

struct BoneMapEntry {
    std::string source;
    std::string target;
    double confidence = 0.0;
    std::string method;
};

std::vector<BoneMapEntry> infer_bone_map(const Scene& scene, const std::string& source_root,
                                         const std::string& target_root,
                                         std::vector<std::string>& unmatched_source,
                                         std::vector<std::string>& unmatched_target) {
    const std::vector<BoneInfo> src = collect_bones(scene, source_root);
    const std::vector<BoneInfo> dst = collect_bones(scene, target_root);
    std::vector<BoneMapEntry> map;
    std::set<std::string> used_target;
    for (const BoneInfo& s : src) {
        const std::string sn = norm_bone_name(s.name);
        // 1. Exact normalised name.
        const BoneInfo* best = nullptr;
        double conf = 0.0;
        std::string method;
        for (const BoneInfo& d : dst) {
            if (used_target.count(d.name)) continue;
            if (norm_bone_name(d.name) == sn) {
                best = &d;
                conf = 1.0;
                method = "name";
                break;
            }
        }
        // 2. Synonym.
        if (!best) {
            for (const BoneInfo& d : dst) {
                if (used_target.count(d.name)) continue;
                if (bone_synonym(sn, norm_bone_name(d.name))) {
                    best = &d;
                    conf = 0.9;
                    method = "synonym";
                    break;
                }
            }
        }
        // 3. Same depth and a bone length within 20%.
        if (!best) {
            for (const BoneInfo& d : dst) {
                if (used_target.count(d.name)) continue;
                if (d.depth != s.depth) continue;
                const float ratio = s.length > 0.0f ? d.length / s.length : 0.0f;
                if (ratio > 0.8f && ratio < 1.25f) {
                    best = &d;
                    conf = 0.7;
                    method = "depth+length";
                    break;
                }
            }
        }
        if (best) {
            map.push_back({s.name, best->name, conf, method});
            used_target.insert(best->name);
        } else {
            unmatched_source.push_back(s.name);
        }
    }
    for (const BoneInfo& d : dst)
        if (!used_target.count(d.name)) unmatched_target.push_back(d.name);
    return map;
}

// Evaluate one track's Vec3 value at a frame (linear interpolation
// between keys; Bezier tangents are ignored and the result says so).
Vec3 track_value_at(const Track& t, int frame) {
    if (t.keys.empty()) return {0, 0, 0};
    if (t.keys.size() == 1) return t.keys[0].value;
    if (frame <= t.keys.front().frame) return t.keys.front().value;
    if (frame >= t.keys.back().frame) return t.keys.back().value;
    for (size_t i = 0; i + 1 < t.keys.size(); ++i) {
        const Keyframe& a = t.keys[i];
        const Keyframe& b = t.keys[i + 1];
        if (frame >= a.frame && frame <= b.frame) {
            const float f = b.frame == a.frame
                                ? 0.0f
                                : static_cast<float>(frame - a.frame) /
                                      static_cast<float>(b.frame - a.frame);
            return {a.value.x + (b.value.x - a.value.x) * f,
                    a.value.y + (b.value.y - a.value.y) * f,
                    a.value.z + (b.value.z - a.value.z) * f};
        }
    }
    return t.keys.back().value;
}

InteropResult interop_unit_normalize_op(Scene& scene, const nlohmann::json& op) {
    const std::string units = lower_str(json_str(op, "units", "m"));
    const std::string up = lower_str(json_str(op, "up", "y"));
    const double target_size = json_num(op, "target_size", 0.0);
    double unit_scale = 0.0;
    if (units == "m") unit_scale = 1.0;
    else if (units == "cm") unit_scale = 0.01;
    else if (units == "mm") unit_scale = 0.001;
    else if (units == "in") unit_scale = 0.0254;
    else
        return fail_result("interop_unit_normalize: unknown units '" + units +
                           "' (m, cm, mm, in)");
    if (up != "y" && up != "z")
        return fail_result("interop_unit_normalize: unknown up axis '" + up + "' (y, z)");
    if (target_size < 0.0)
        return fail_result("interop_unit_normalize: target_size must be >= 0");
    // Z-up -> Y-up is a -90 degree rotation about X: (x, y, z) -> (x, z, -y).
    const Mat4 axis_rot = up == "z" ? rotate_x(deg2rad(-90.0f)) : Mat4::identity();
    auto apply_mat = [](const Mat4& m, const Vec3& p) {
        return Vec3{m.at(0, 0) * p.x + m.at(0, 1) * p.y + m.at(0, 2) * p.z + m.at(0, 3),
                    m.at(1, 0) * p.x + m.at(1, 1) * p.y + m.at(1, 2) * p.z + m.at(1, 3),
                    m.at(2, 0) * p.x + m.at(2, 1) * p.y + m.at(2, 2) * p.z + m.at(2, 3)};
    };
    const std::string target = json_str(op, "target", "");
    std::vector<int> nodes;
    if (!target.empty()) {
        const int ni = scene.find_node(target);
        if (ni < 0) return fail_result("interop_unit_normalize: no node '" + target + "'");
        nodes.push_back(ni);
    } else {
        for (size_t i = 0; i < scene.nodes.size(); ++i)
            if (scene.nodes[i].type == NodeType::Mesh) nodes.push_back(static_cast<int>(i));
    }
    if (nodes.empty())
        return fail_result("interop_unit_normalize: the scene has no mesh nodes");
    // A mesh shared by two nodes cannot be baked per node: the local
    // positions belong to both worlds. Refuse those nodes by name.
    std::map<int, int> mesh_users;
    for (const Node& n : scene.nodes)
        if (n.type == NodeType::Mesh && n.mesh >= 0) mesh_users[n.mesh]++;
    // The conversion A (unit scale, axis rotation, optional rescale)
    // applies in WORLD space: world' = A * world. Baking it into local
    // positions is p' = W^-1 * A * W * p, with the node transform
    // untouched — exact for any hierarchy, and the node keeps meaning
    // the same thing afterwards.
    const Mat4 conv_no_rescale = mul(axis_rot, scale({static_cast<float>(unit_scale),
                                                      static_cast<float>(unit_scale),
                                                      static_cast<float>(unit_scale)}));
    double rescale = 1.0;
    if (target_size > 0.0) {
        Vec3 lo{0, 0, 0}, hi{0, 0, 0};
        bool first = true;
        for (int ni : nodes) {
            const Node& n = scene.nodes[static_cast<size_t>(ni)];
            if (n.mesh < 0) continue;
            const Mesh& m = scene.meshes[static_cast<size_t>(n.mesh)];
            const Mat4 w = scene.world_matrix(ni);
            for (const Vec3& p : m.positions) {
                const Vec3 q = apply_mat(conv_no_rescale, apply_mat(w, p));
                if (first) {
                    lo = hi = q;
                    first = false;
                } else {
                    lo.x = std::min(lo.x, q.x);
                    lo.y = std::min(lo.y, q.y);
                    lo.z = std::min(lo.z, q.z);
                    hi.x = std::max(hi.x, q.x);
                    hi.y = std::max(hi.y, q.y);
                    hi.z = std::max(hi.z, q.z);
                }
            }
        }
        if (!first) {
            const double longest = std::max({static_cast<double>(hi.x - lo.x),
                                             static_cast<double>(hi.y - lo.y),
                                             static_cast<double>(hi.z - lo.z)});
            if (longest > 1e-9) rescale = target_size / longest;
        }
    }
    const Mat4 conv = mul(scale({static_cast<float>(rescale), static_cast<float>(rescale),
                                 static_cast<float>(rescale)}),
                          conv_no_rescale);
    nlohmann::json per_mesh = nlohmann::json::array();
    nlohmann::json refused = nlohmann::json::array();
    for (int ni : nodes) {
        Node& n = scene.nodes[static_cast<size_t>(ni)];
        if (n.mesh < 0) continue;
        if (mesh_users[n.mesh] > 1) {
            refused.push_back({{"node", n.name},
                               {"reason", "mesh is shared by more than one node; baking a "
                                          "per-node conversion into its local positions would "
                                          "move the other node(s) too"}});
            continue;
        }
        Mesh& m = scene.meshes[static_cast<size_t>(n.mesh)];
        const Mat4 w = scene.world_matrix(ni);
        const Mat4 local = mul(mul(invert_affine(w), conv), w);
        const Mat4 inv = invert_affine(local);
        auto xform_normal = [&](const Vec3& v) {
            Vec3 r{inv.at(0, 0) * v.x + inv.at(1, 0) * v.y + inv.at(2, 0) * v.z,
                   inv.at(0, 1) * v.x + inv.at(1, 1) * v.y + inv.at(2, 1) * v.z,
                   inv.at(0, 2) * v.x + inv.at(1, 2) * v.y + inv.at(2, 2) * v.z};
            const float l = std::sqrt(r.x * r.x + r.y * r.y + r.z * r.z);
            return l > 1e-9f ? Vec3{r.x / l, r.y / l, r.z / l} : v;
        };
        for (Vec3& p : m.positions) p = apply_mat(local, p);
        for (CornerAttr& ca : m.corner_attr) ca.n = xform_normal(ca.n);
        mesh_sync_render(m);
        per_mesh.push_back({{"node", n.name},
                            {"unit_scale", unit_scale},
                            {"rescale", rescale}});
    }
    nlohmann::json d;
    d["units_from"] = units;
    d["units_to"] = "m";
    d["up_from"] = up;
    d["up_to"] = "y";
    d["unit_scale"] = unit_scale;
    d["target_size"] = target_size;
    if (target_size > 0.0) d["rescaled_to"] = target_size;
    d["rescale"] = rescale;
    d["meshes"] = per_mesh;
    d["refused"] = refused;
    return ok_result("normalized " + std::to_string(per_mesh.size()) +
                         " mesh(es): units " + units + " -> m, up " + up + " -> y" +
                         (target_size > 0.0 ? ", rescaled to longest edge " +
                                                  std::to_string(target_size)
                                            : "") +
                         (refused.empty() ? "" : ", refused " + std::to_string(refused.size())),
                     d);
}

InteropResult interop_material_intent_op(const Scene& scene, const nlohmann::json& op) {
    const std::string format = lower_str(json_str(op, "format", ""));
    if (format.empty()) return fail_result("interop_material_intent needs 'format'");
    const FormatCaps* caps = find_caps(format);
    if (!caps)
        return fail_result("interop_material_intent: unknown format '" + format +
                           "' (glb, fbx, obj, step, iges, usd, usdz, abc, stl, ply)");
    nlohmann::json mats = nlohmann::json::array();
    for (const Material& mat : scene.materials) {
        nlohmann::json m;
        m["material"] = mat.name;
        nlohmann::json mapped = nlohmann::json::array();
        nlohmann::json dropped = nlohmann::json::array();
        nlohmann::json approx = nlohmann::json::array();
        const Vec3 lin = albedo_linear(mat);
        if (caps->pbr) {
            mapped.push_back({{"slot", "albedo"},
                              {"target", "baseColor"},
                              {"value", {lin.x, lin.y, lin.z}}});
            mapped.push_back({{"slot", "roughness"}, {"target", "roughnessFactor"}, {"value", mat.roughness}});
            mapped.push_back({{"slot", "metallic"}, {"target", "metallicFactor"}, {"value", mat.metallic}});
            mapped.push_back({{"slot", "emission"}, {"target", "emissiveFactor"}, {"value", mat.emission}});
        } else if (caps->phong) {
            mapped.push_back({{"slot", "albedo"},
                              {"target", "diffuse (linear)"},
                              {"value", {lin.x, lin.y, lin.z}}});
            approx.push_back({{"slot", "roughness"},
                              {"target", "Phong shininess"},
                              {"value", 100.0 * (1.0 - mat.roughness) * (1.0 - mat.roughness)},
                              {"note", "shininess = 100 * (1 - roughness)^2"}});
            if (mat.metallic > 0.0f) {
                if (std::string(caps->format) == "fbx")
                    approx.push_back({{"slot", "metallic"},
                                      {"target", "custom property Kilnz_Metallic"},
                                      {"value", mat.metallic},
                                      {"note", "Phong has no metallic slot"}});
                else
                    dropped.push_back({{"slot", "metallic"},
                                       {"reason", "the format has no metallic slot"},
                                       {"value", mat.metallic}});
            }
            if (mat.emission > 0.0f)
                approx.push_back({{"slot", "emission"},
                                  {"target", "emissive colour (no EmissiveFactor)"},
                                  {"value", mat.emission},
                                  {"note", "assimp's FBX importer reads emissive 0 from this file"}});
        } else if (std::string(caps->format) == "ply") {
            // PLY carries no material slots, but the writer writes the
            // albedo as a per-vertex colour, so it is approximated
            // rather than dropped.
            const Vec3 srgb = mat.albedo_space == ColorSpace::Linear
                                  ? linear_to_srgb(mat.albedo)
                                  : mat.albedo;
            approx.push_back({{"slot", "albedo"},
                              {"target", "per-vertex colour (uchar rgb)"},
                              {"value", {srgb.x, srgb.y, srgb.z}},
                              {"note", "one colour per vertex, from the material albedo"}});
            dropped.push_back({{"slot", "roughness"},
                               {"reason", "the format carries no material slots"}});
            dropped.push_back({{"slot", "metallic"},
                               {"reason", "the format carries no material slots"}});
            dropped.push_back({{"slot", "emission"},
                               {"reason", "the format carries no material slots"}});
        } else {
            dropped.push_back({{"slot", "albedo"}, {"reason", "the format carries no materials"}});
            dropped.push_back({{"slot", "roughness"}, {"reason", "the format carries no materials"}});
            dropped.push_back({{"slot", "metallic"}, {"reason", "the format carries no materials"}});
            dropped.push_back({{"slot", "emission"}, {"reason", "the format carries no materials"}});
        }
        if (mat.tex_base_color >= 0) {
            if (caps->textures_embedded)
                mapped.push_back({{"slot", "baseColorTexture"}, {"target", "embedded image"}});
            else if (caps->format == std::string("obj"))
                mapped.push_back({{"slot", "baseColorTexture"},
                                  {"target", "map_Kd in the .mtl, file beside the OBJ"}});
            else
                dropped.push_back({{"slot", "baseColorTexture"},
                                   {"reason", "textures are not embedded by kiln's writer"}});
        }
        if (mat.tex_normal >= 0 && caps->pbr)
            mapped.push_back({{"slot", "normalTexture"}, {"target", "normalTexture"}});
        else if (mat.tex_normal >= 0)
            dropped.push_back(
                {{"slot", "normalTexture"}, {"reason", "the format has no normal-map slot"}});
        m["mapped"] = mapped;
        m["dropped"] = dropped;
        m["approximated"] = approx;
        mats.push_back(m);
    }
    nlohmann::json d;
    d["format"] = caps->format;
    d["materials"] = mats;
    return ok_result("material intent mapped for " + std::to_string(mats.size()) +
                         " material(s) to " + caps->format,
                     d);
}

InteropResult interop_rig_map_infer_op(const Scene& scene, const nlohmann::json& op) {
    const std::string source = json_str(op, "source_root", "");
    const std::string target = json_str(op, "target_root", "");
    if (source.empty() || target.empty())
        return fail_result("interop_rig_map_infer needs 'source_root' and 'target_root'");
    if (scene.find_node(source) < 0)
        return fail_result("interop_rig_map_infer: no bone node '" + source + "'");
    if (scene.find_node(target) < 0)
        return fail_result("interop_rig_map_infer: no bone node '" + target + "'");
    std::vector<std::string> unmatched_source, unmatched_target;
    const std::vector<BoneMapEntry> map =
        infer_bone_map(scene, source, target, unmatched_source, unmatched_target);
    nlohmann::json arr = nlohmann::json::array();
    double conf_sum = 0.0;
    for (const BoneMapEntry& e : map) {
        arr.push_back({{"source", e.source},
                       {"target", e.target},
                       {"confidence", e.confidence},
                       {"method", e.method}});
        conf_sum += e.confidence;
    }
    nlohmann::json d;
    d["source_root"] = source;
    d["target_root"] = target;
    d["map"] = arr;
    d["mapped"] = static_cast<int>(map.size());
    d["mean_confidence"] = map.empty() ? 0.0 : conf_sum / static_cast<double>(map.size());
    d["unmatched_source"] = unmatched_source;
    d["unmatched_target"] = unmatched_target;
    return ok_result("inferred " + std::to_string(map.size()) + " bone map entr" +
                         (map.size() == 1 ? "y" : "ies") + " (" +
                         std::to_string(unmatched_source.size()) + " source bone(s) unmatched, " +
                         std::to_string(unmatched_target.size()) + " target bone(s) unmatched)",
                     d);
}

InteropResult interop_retarget_foot_op(Scene& scene, const nlohmann::json& op) {
    const std::string clip_name = json_str(op, "clip", "");
    const std::string source_root = json_str(op, "source_root", "");
    const std::string target_root = json_str(op, "target_root", "");
    if (clip_name.empty() || source_root.empty() || target_root.empty())
        return fail_result("interop_retarget_foot needs 'clip', 'source_root' and 'target_root'");
    const Clip* clip = nullptr;
    for (const Clip& c : scene.clips)
        if (c.name == clip_name) clip = &c;
    if (!clip) return fail_result("interop_retarget_foot: no clip '" + clip_name + "'");
    if (clip->tracks.empty())
        return fail_result("interop_retarget_foot: clip '" + clip_name + "' has no tracks");
    std::map<std::string, std::string> bone_map;
    if (op.contains("map") && op["map"].is_object()) {
        for (auto it = op["map"].begin(); it != op["map"].end(); ++it)
            if (it.value().is_string()) bone_map[it.key()] = it.value().get<std::string>();
    } else {
        std::vector<std::string> us, ut;
        for (const BoneMapEntry& e : infer_bone_map(scene, source_root, target_root, us, ut))
            bone_map[e.source] = e.target;
    }
    if (bone_map.empty())
        return fail_result("interop_retarget_foot: no bone map could be inferred or supplied");
    // Bone-length ratios for location scaling.
    std::map<std::string, float> length_ratio;
    for (const auto& kv : bone_map) {
        const int si = scene.find_node(kv.first);
        const int ti = scene.find_node(kv.second);
        if (si < 0 || ti < 0) continue;
        const float sl = scene.nodes[static_cast<size_t>(si)].bone_length;
        const float tl = scene.nodes[static_cast<size_t>(ti)].bone_length;
        length_ratio[kv.first] = sl > 0.0f ? tl / sl : 1.0f;
    }
    Clip out;
    out.name = clip_name + "_retargeted";
    out.fps = clip->fps;
    int tracks_mapped = 0, tracks_dropped = 0;
    for (const Track& t : clip->tracks) {
        auto it = bone_map.find(t.node);
        if (it == bone_map.end()) {
            ++tracks_dropped;
            continue;
        }
        Track nt;
        nt.node = it->second;
        nt.channel = t.channel;
        const float ratio = t.channel == Channel::Location
                                ? (length_ratio.count(t.node) ? length_ratio[t.node] : 1.0f)
                                : 1.0f;
        for (const Keyframe& k : t.keys) {
            Keyframe nk = k;
            if (t.channel == Channel::Location) nk.value = k.value * ratio;
            nt.keys.push_back(nk);
        }
        out.tracks.push_back(nt);
        ++tracks_mapped;
    }
    if (out.tracks.empty())
        return fail_result("interop_retarget_foot: no track in clip '" + clip_name +
                           "' maps to the target rig");
    // Foot contact: a frame is planted when the source foot's location
    // track is at its lowest height in the clip. The correction is a
    // vertical offset on the target root's location track at that
    // frame, so the retargeted foot lands at the same ground height.
    // Track-level estimate: root + foot location keys, rotations
    // ignored — the result says so, and the verification below
    // measures what the correction actually achieves.
    std::vector<std::string> foot_bones;
    for (const auto& kv : bone_map) {
        const std::string n = lower_str(kv.first);
        if (n.find("foot") != std::string::npos || n.find("ankle") != std::string::npos)
            foot_bones.push_back(kv.first);
    }
    const double ground = json_num(op, "ground", 0.0);
    std::vector<int> planted_frames;
    std::vector<double> corrections;
    if (!foot_bones.empty()) {
        const int start = clip->start();
        const int end = clip->end();
        // Source foot height per frame (root y + foot y, track level).
        auto foot_height = [&](const Clip& c, const std::string& foot, int frame) {
            double h = 0.0;
            for (const Track& t : c.tracks) {
                if (t.channel != Channel::Location) continue;
                if (t.node == foot || t.node == source_root || t.node == target_root)
                    h += track_value_at(t, frame).y;
            }
            return h;
        };
        std::map<int, double> heights;
        double min_h = 0.0;
        bool first_h = true;
        for (int f = start; f <= end; ++f) {
            double h = std::numeric_limits<double>::max();
            for (const std::string& foot : foot_bones)
                h = std::min(h, foot_height(*clip, foot, f));
            if (h == std::numeric_limits<double>::max()) h = 0.0;
            heights[f] = h;
            if (first_h || h < min_h) {
                min_h = h;
                first_h = false;
            }
        }
        const double epsilon = 0.02;
        for (int f = start; f <= end; ++f) {
            if (heights[f] <= min_h + epsilon) planted_frames.push_back(f);
        }
        // Apply the correction to the target root location track:
        // retargeted foot height is the source height scaled by the
        // foot bone's length ratio; the correction closes the gap to
        // the ground plane.
        Track* root_track = nullptr;
        for (Track& t : out.tracks)
            if (t.node == target_root && t.channel == Channel::Location) root_track = &t;
        if (!root_track) {
            Track nt;
            nt.node = target_root;
            nt.channel = Channel::Location;
            for (int f = start; f <= end; ++f) nt.keys.push_back({f, {0, 0, 0}});
            out.tracks.push_back(nt);
            root_track = &out.tracks.back();
        }
        for (int f : planted_frames) {
            double src_h = std::numeric_limits<double>::max();
            for (const std::string& foot : foot_bones)
                src_h = std::min(src_h, foot_height(*clip, foot, f));
            if (src_h == std::numeric_limits<double>::max()) src_h = 0.0;
            const float ratio =
                length_ratio.count(foot_bones[0]) ? length_ratio[foot_bones[0]] : 1.0f;
            const double retargeted_h = src_h * ratio;
            const double correction = ground - retargeted_h;
            corrections.push_back(correction);
            // Insert or adjust a key at frame f on the root track.
            bool found = false;
            for (Keyframe& k : root_track->keys) {
                if (k.frame == f) {
                    k.value.y += static_cast<float>(correction);
                    found = true;
                }
            }
            if (!found) {
                Keyframe nk;
                nk.frame = f;
                nk.value = track_value_at(*root_track, f);
                nk.value.y += static_cast<float>(correction);
                root_track->keys.push_back(nk);
            }
        }
        std::sort(root_track->keys.begin(), root_track->keys.end(),
                  [](const Keyframe& a, const Keyframe& b) { return a.frame < b.frame; });
    }
    out.sort_keys();
    scene.clips.push_back(out);
    double max_correction = 0.0;
    for (double c : corrections) max_correction = std::max(max_correction, std::fabs(c));
    nlohmann::json d;
    d["clip"] = clip_name;
    d["retargeted_clip"] = clip_name + "_retargeted";
    d["tracks_mapped"] = tracks_mapped;
    d["tracks_dropped"] = tracks_dropped;
    d["planted_frames"] = planted_frames;
    d["corrections"] = corrections;
    d["max_correction"] = max_correction;
    d["foot_bones"] = foot_bones;
    d["note"] = "track-level retarget: location keys scale by bone-length ratio, rotation keys "
                "copy as-is; foot contact is a vertical root correction at planted frames, "
                "not a full IK solve";
    return ok_result("retargeted '" + clip_name + "' to '" + clip_name + "_retargeted' (" +
                         std::to_string(tracks_mapped) + " track(s) mapped, " +
                         std::to_string(planted_frames.size()) + " planted frame(s), max "
                         "correction " + std::to_string(max_correction) + ")",
                     d);
}

InteropResult interop_axis_convert_op(Scene& scene, const nlohmann::json& op) {
    const std::string from_up = lower_str(json_str(op, "from_up", "y"));
    const std::string to_up = lower_str(json_str(op, "to_up", "y"));
    const std::string handedness = lower_str(json_str(op, "handedness", "right"));
    if (from_up != "y" && from_up != "z")
        return fail_result("interop_axis_convert: unknown from_up '" + from_up + "' (y, z)");
    if (to_up != "y" && to_up != "z")
        return fail_result("interop_axis_convert: unknown to_up '" + to_up + "' (y, z)");
    if (handedness != "right" && handedness != "left")
        return fail_result("interop_axis_convert: unknown handedness '" + handedness +
                           "' (right, left)");
    // Kiln's native frame is right-handed Y-up. Anything else is a
    // conversion away from it (or back).
    if (from_up == to_up && handedness == "right")
        return fail_result("interop_axis_convert: nothing to convert (same up axis, right-handed)");
    // Rotation between up axes: Y->Z is +90 deg about X, Z->Y is -90.
    Mat4 rot = Mat4::identity();
    if (from_up == "y" && to_up == "z") rot = rotate_x(deg2rad(90.0f));
    if (from_up == "z" && to_up == "y") rot = rotate_x(deg2rad(-90.0f));
    const bool mirror = handedness == "left";
    auto apply_mat = [](const Mat4& m, const Vec3& p) {
        return Vec3{m.at(0, 0) * p.x + m.at(0, 1) * p.y + m.at(0, 2) * p.z + m.at(0, 3),
                    m.at(1, 0) * p.x + m.at(1, 1) * p.y + m.at(1, 2) * p.z + m.at(1, 3),
                    m.at(2, 0) * p.x + m.at(2, 1) * p.y + m.at(2, 2) * p.z + m.at(2, 3)};
    };
    // Measure before, for the verification.
    const std::vector<RenderMesh> before = render_meshes(scene);
    double vol_before = 0.0;
    for (const RenderMesh& rm : before) vol_before += std::fabs(mesh_volume(rm));
    std::vector<std::vector<Vec3>> positions_before;
    for (const RenderMesh& rm : before) positions_before.push_back(rm.pos);
    for (Mesh& m : scene.meshes) {
        for (Vec3& p : m.positions) {
            p = apply_mat(rot, p);
            if (mirror) p.x = -p.x;
        }
        if (mirror) {
            // Mirroring flips winding; reverse each face so the mesh
            // stays outward-facing.
            for (Face& f : m.faces) std::reverse(f.v.begin(), f.v.end());
        }
        for (CornerAttr& ca : m.corner_attr) {
            ca.n = apply_mat(rot, ca.n);
            if (mirror) ca.n.x = -ca.n.x;
        }
        for (Vertex& v : m.vertices) {
            v.p = apply_mat(rot, v.p);
            if (mirror) v.p.x = -v.p.x;
            v.n = apply_mat(rot, v.n);
            if (mirror) v.n.x = -v.n.x;
        }
        mesh_sync_render(m);
    }
    for (Node& n : scene.nodes) {
        n.translation = apply_mat(rot, n.translation);
        if (mirror) n.translation.x = -n.translation.x;
        Mat4 r = euler_xyz(n.rotation_deg);
        r = mul(rot, r);
        if (mirror) {
            // Mirror M * R * M (M = diag(-1,1,1)) is a rotation; the
            // euler conversion back is exact up to the gimbal branch.
            Mat4 mirror_m = Mat4::identity();
            mirror_m.at(0, 0) = -1.0f;
            r = mul(mul(mirror_m, r), mirror_m);
        }
        n.rotation_deg = mat_to_euler_xyz(r);
    }
    // Verification: volume magnitude preserved, and applying the
    // inverse conversion restores the original positions.
    const std::vector<RenderMesh> after = render_meshes(scene);
    double vol_after = 0.0;
    for (const RenderMesh& rm : after) vol_after += std::fabs(mesh_volume(rm));
    double max_restore_err = 0.0;
    {
        Mat4 inv = invert_affine(rot);
        for (size_t mi = 0; mi < after.size() && mi < positions_before.size(); ++mi) {
            const RenderMesh& rm = after[mi];
            for (size_t i = 0; i < rm.pos.size() && i < positions_before[mi].size(); ++i) {
                Vec3 p = rm.pos[i];
                if (mirror) p.x = -p.x;
                p = apply_mat(inv, p);
                const Vec3& orig = positions_before[mi][i];
                const double e = std::max({std::fabs(static_cast<double>(p.x - orig.x)),
                                           std::fabs(static_cast<double>(p.y - orig.y)),
                                           std::fabs(static_cast<double>(p.z - orig.z))});
                max_restore_err = std::max(max_restore_err, e);
            }
        }
    }
    const double vol_err =
        vol_before > 0.0 ? std::fabs(vol_after - vol_before) / vol_before : 0.0;
    const bool verified = vol_err <= 1e-6 && max_restore_err <= 1e-4;
    nlohmann::json d;
    d["from_up"] = from_up;
    d["to_up"] = to_up;
    d["handedness"] = handedness;
    d["volume_error"] = vol_err;
    d["max_restore_error"] = max_restore_err;
    d["verified"] = verified;
    return ok_result(verified ? "axis converted " + from_up + "-up to " + to_up + "-up" +
                                    (mirror ? ", handedness mirrored" : "") +
                                    " (verified: volume and round-trip within tolerance)"
                             : "axis converted but verification failed (volume error " +
                                   std::to_string(vol_err) + ", restore error " +
                                   std::to_string(max_restore_err) + ")",
                     d);
}

InteropResult interop_bake_transforms_op(Scene& scene, const nlohmann::json& op) {
    const std::string target = json_str(op, "target", "");
    std::vector<int> nodes;
    if (!target.empty()) {
        const int ni = scene.find_node(target);
        if (ni < 0) return fail_result("interop_bake_transforms: no node '" + target + "'");
        nodes.push_back(ni);
    } else {
        for (size_t i = 0; i < scene.nodes.size(); ++i)
            if (scene.nodes[i].type == NodeType::Mesh) nodes.push_back(static_cast<int>(i));
    }
    if (nodes.empty())
        return fail_result("interop_bake_transforms: the scene has no mesh nodes");
    // Snapshot world matrices first: baking one node must not change
    // another node's world matrix in the same call.
    std::map<int, Mat4> worlds;
    for (int ni : nodes) worlds[ni] = scene.world_matrix(ni);
    // A mesh shared by two nodes cannot be baked per node: the local
    // positions belong to both worlds.
    std::map<int, int> mesh_users;
    for (const Node& n : scene.nodes)
        if (n.type == NodeType::Mesh && n.mesh >= 0) mesh_users[n.mesh]++;
    nlohmann::json baked = nlohmann::json::array();
    nlohmann::json refused = nlohmann::json::array();
    auto apply_mat = [](const Mat4& m, const Vec3& p) {
        return Vec3{m.at(0, 0) * p.x + m.at(0, 1) * p.y + m.at(0, 2) * p.z + m.at(0, 3),
                    m.at(1, 0) * p.x + m.at(1, 1) * p.y + m.at(1, 2) * p.z + m.at(1, 3),
                    m.at(2, 0) * p.x + m.at(2, 1) * p.y + m.at(2, 2) * p.z + m.at(2, 3)};
    };
    for (int ni : nodes) {
        Node& n = scene.nodes[static_cast<size_t>(ni)];
        if (n.mesh < 0) continue;
        Mesh& m = scene.meshes[static_cast<size_t>(n.mesh)];
        if (!m.skin.empty()) {
            refused.push_back({{"node", n.name},
                               {"reason", "skinned mesh: baking the world transform would "
                                          "break the skinning (joints and inverse-bind "
                                          "matrices are in the node's local frame)"}});
            continue;
        }
        if (mesh_users[n.mesh] > 1) {
            refused.push_back({{"node", n.name},
                               {"reason", "mesh is shared by more than one node; baking a "
                                          "per-node world transform into its local positions "
                                          "would move the other node(s) too"}});
            continue;
        }
        const Mat4& w = worlds[ni];
        // Shear check: columns of the 3x3, normalised, must be
        // mutually perpendicular (non-uniform scale + rotation shears).
        bool shear = false;
        {
            Vec3 c0{w.at(0, 0), w.at(1, 0), w.at(2, 0)};
            Vec3 c1{w.at(0, 1), w.at(1, 1), w.at(2, 1)};
            Vec3 c2{w.at(0, 2), w.at(1, 2), w.at(2, 2)};
            auto norm = [](Vec3 v) {
                const float l = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
                return l > 1e-9f ? Vec3{v.x / l, v.y / l, v.z / l} : v;
            };
            c0 = norm(c0);
            c1 = norm(c1);
            c2 = norm(c2);
            const double d01 = std::fabs(static_cast<double>(c0.x * c1.x + c0.y * c1.y + c0.z * c1.z));
            const double d02 = std::fabs(static_cast<double>(c0.x * c2.x + c0.y * c2.y + c0.z * c2.z));
            const double d12 = std::fabs(static_cast<double>(c1.x * c2.x + c1.y * c2.y + c1.z * c2.z));
            shear = d01 > 1e-4 || d02 > 1e-4 || d12 > 1e-4;
        }
        if (shear) {
            refused.push_back({{"node", n.name},
                               {"reason", "world transform shears (non-uniform scale combined "
                                          "with rotation); baking would deform the mesh"}});
            continue;
        }
        // Normals transform by the inverse-transpose of the 3x3.
        const Mat4 inv = invert_affine(w);
        auto xform_normal = [&](const Vec3& v) {
            Vec3 r{inv.at(0, 0) * v.x + inv.at(1, 0) * v.y + inv.at(2, 0) * v.z,
                   inv.at(0, 1) * v.x + inv.at(1, 1) * v.y + inv.at(2, 1) * v.z,
                   inv.at(0, 2) * v.x + inv.at(1, 2) * v.y + inv.at(2, 2) * v.z};
            const float l = std::sqrt(r.x * r.x + r.y * r.y + r.z * r.z);
            return l > 1e-9f ? Vec3{r.x / l, r.y / l, r.z / l} : v;
        };
        for (Vec3& p : m.positions) p = apply_mat(w, p);
        for (CornerAttr& ca : m.corner_attr) ca.n = xform_normal(ca.n);
        for (Vertex& v : m.vertices) {
            v.p = apply_mat(w, v.p);
            v.n = xform_normal(v.n);
        }
        const bool had_parent = n.parent >= 0;
        const std::string parent_name =
            had_parent ? scene.nodes[static_cast<size_t>(n.parent)].name : "";
        n.translation = {0, 0, 0};
        n.rotation_deg = {0, 0, 0};
        n.scale = {1, 1, 1};
        n.parent = -1;
        mesh_sync_render(m);
        baked.push_back({{"node", n.name},
                         {"detached_from", had_parent ? parent_name : ""}});
    }
    nlohmann::json d;
    d["baked"] = baked;
    d["refused"] = refused;
    d["baked_count"] = static_cast<int>(baked.size());
    d["refused_count"] = static_cast<int>(refused.size());
    return ok_result("baked " + std::to_string(baked.size()) + " transform(s)" +
                         (refused.empty() ? "" : ", refused " + std::to_string(refused.size())),
                     d);
}

InteropResult interop_fbx_write_op(const Scene& scene, const nlohmann::json& op) {
    const std::string path = json_str(op, "path", "");
    if (path.empty()) return fail_result("interop_fbx_write needs 'path'");
    const std::string format = lower_str(json_str(op, "format", "binary"));
    bool ascii = false;
    if (format == "binary") ascii = false;
    else if (format == "ascii") ascii = true;
    else
        return fail_result("interop_fbx_write: unknown format '" + format + "' (binary, ascii)");
    std::string err;
    if (!fbx_cleanroom_write(scene, path, ascii, err))
        return fail_result("interop_fbx_write: " + err);
    nlohmann::json d;
    d["path"] = path;
    d["format"] = ascii ? "ascii" : "binary";
    d["version"] = 7400;
    d["meshes"] = static_cast<int>(render_meshes(scene).size());
    d["triangles"] = count_tris(scene);
    d["note"] = "cleanroom FBX 7.4 writer: geometry, normals, UVs, Phong materials with PBR "
                "custom properties, hierarchy and transforms; skinning, animation, lights "
                "and embedded textures are not carried (see interop_lossy_predict)";
    return ok_result("wrote cleanroom FBX 7.4 (" + std::string(ascii ? "ascii" : "binary") +
                         ") to " + path,
                     d);
}

InteropResult interop_fbx_read_op(Scene& scene, const nlohmann::json& op) {
    const std::string path = json_str(op, "path", "");
    if (path.empty()) return fail_result("interop_fbx_read needs 'path'");
    std::string err;
    std::vector<std::string> notes;
    const int read = fbx_cleanroom_read(scene, path, err, notes);
    if (read < 0) return fail_result("interop_fbx_read: " + err);
    nlohmann::json d;
    d["path"] = path;
    d["meshes"] = read;
    d["nodes"] = static_cast<int>(scene.nodes.size());
    if (!notes.empty()) d["notes"] = notes;
    return ok_result("read " + std::to_string(read) + " mesh(es) from cleanroom FBX " + path, d);
}

InteropResult interop_step_op(Scene& scene, const nlohmann::json& op) {
    const std::string action = lower_str(json_str(op, "action", "write"));
    const std::string format = lower_str(json_str(op, "format", "step"));
    const std::string path = json_str(op, "path", "");
    if (path.empty()) return fail_result("interop_step needs 'path'");
    if (action != "write" && action != "read")
        return fail_result("interop_step: unknown action '" + action + "' (write, read)");
    if (format != "step" && format != "iges")
        return fail_result("interop_step: unknown format '" + format + "' (step, iges)");
    if (action == "write") {
        std::string err;
        const bool ok = format == "step" ? step_write(scene, path, err)
                                         : iges_write(scene, path, err);
        if (!ok) return fail_result("interop_step: " + err);
        nlohmann::json d;
        d["path"] = path;
        d["format"] = format;
        d["meshes"] = static_cast<int>(render_meshes(scene).size());
        d["triangles"] = count_tris(scene);
        d["note"] = "faceted subset: each triangle is a planar face (STEP AP214 ADVANCED_FACE "
                    "with a PLANE surface; IGES type 128 degree 1x1); units are millimetres; "
                    "UVs, materials, rigs and animation are not carried";
        return ok_result("wrote " + format + " to " + path, d);
    }
    std::string err;
    std::vector<std::string> notes;
    const int read = format == "step" ? step_read(scene, path, err, notes)
                                      : iges_read(scene, path, err, notes);
    if (read < 0) return fail_result("interop_step: " + err);
    nlohmann::json d;
    d["path"] = path;
    d["format"] = format;
    d["meshes"] = read;
    if (!notes.empty()) d["notes"] = notes;
    return ok_result("read " + std::to_string(read) + " mesh(es) from " + format + " " + path, d);
}

InteropResult interop_usd_op(Scene& scene, const nlohmann::json& op) {
    const std::string action = lower_str(json_str(op, "action", "write"));
    const std::string format = lower_str(json_str(op, "format", "usd"));
    const std::string path = json_str(op, "path", "");
    if (path.empty()) return fail_result("interop_usd needs 'path'");
    if (action != "write" && action != "read")
        return fail_result("interop_usd: unknown action '" + action + "' (write, read)");
    if (format != "usd" && format != "usdz")
        return fail_result("interop_usd: unknown format '" + format + "' (usd, usdz)");
    if (action == "write") {
        std::string err;
        if (!usd_write(scene, path, format == "usdz", err))
            return fail_result("interop_usd: " + err);
        nlohmann::json d;
        d["path"] = path;
        d["format"] = format;
        d["meshes"] = static_cast<int>(render_meshes(scene).size());
        d["triangles"] = count_tris(scene);
        d["note"] = "USDA text (UsdGeom Mesh + UsdPreviewSurface); USDZ is a stored-entry zip "
                    "of that text. The binary .usd crate format is not written; skinning and "
                    "animation are not carried in v1";
        return ok_result("wrote " + format + " to " + path, d);
    }
    std::string err;
    std::vector<std::string> notes;
    const int read = usd_read(scene, path, err, notes);
    if (read < 0) return fail_result("interop_usd: " + err);
    nlohmann::json d;
    d["path"] = path;
    d["format"] = format;
    d["meshes"] = read;
    if (!notes.empty()) d["notes"] = notes;
    return ok_result("read " + std::to_string(read) + " mesh(es) from " + format + " " + path, d);
}

InteropResult interop_alembic_op(Scene& scene, const nlohmann::json& op) {
    const std::string action = lower_str(json_str(op, "action", "write"));
    const std::string path = json_str(op, "path", "");
    if (path.empty()) return fail_result("interop_alembic needs 'path'");
    if (action != "write" && action != "read")
        return fail_result("interop_alembic: unknown action '" + action + "' (write, read)");
    if (action == "write") {
        std::string err;
        if (!abc_write(scene, path, err))
            return fail_result("interop_alembic: " + err);
        nlohmann::json d;
        d["path"] = path;
        d["format"] = "abc";
        d["meshes"] = static_cast<int>(render_meshes(scene).size());
        d["triangles"] = count_tris(scene);
        d["note"] = "Ogawa .abc via the real Alembic 1.8.12 SDK (vendored). One OPolyMesh "
                    "per mesh node under an OXform carrying the node's world matrix "
                    "(skipped when identity); per-vertex normals and facevarying "
                    "(per-corner) UVs, so seam UVs survive; static single "
                    "sample. Skinning, animation, materials and lights are not carried; "
                    "node hierarchy is flattened (each mesh carries its own world "
                    "transform)";
        return ok_result("wrote abc to " + path, d);
    }
    std::string err;
    std::vector<std::string> notes;
    const int read = abc_read(scene, path, err, notes);
    if (read < 0) return fail_result("interop_alembic: " + err);
    nlohmann::json d;
    d["path"] = path;
    d["format"] = "abc";
    d["meshes"] = read;
    if (!notes.empty()) d["notes"] = notes;
    return ok_result("read " + std::to_string(read) + " mesh(es) from abc " + path, d);
}

// P3 — STL read/write (cleanroom binary + ASCII).
InteropResult interop_stl_op(Scene& scene, const nlohmann::json& op) {
    const std::string action = lower_str(json_str(op, "action", "write"));
    const std::string format = lower_str(json_str(op, "format", "stl"));
    const std::string path = json_str(op, "path", "");
    if (path.empty()) return fail_result("interop_stl needs 'path'");
    if (action != "write" && action != "read")
        return fail_result("interop_stl: unknown action '" + action + "' (write, read)");
    if (format != "stl" && format != "stl_ascii")
        return fail_result("interop_stl: unknown format '" + format + "' (stl, stl_ascii)");
    if (action == "write") {
        std::string err;
        if (!stl_write(scene, path, format == "stl_ascii", err))
            return fail_result("interop_stl: " + err);
        nlohmann::json d;
        d["path"] = path;
        d["format"] = format;
        d["meshes"] = static_cast<int>(render_meshes(scene).size());
        d["triangles"] = count_tris(scene);
        d["note"] = "Binary STL (triangle soup): one solid, world transforms are baked, facet "
                    "normals are stored per triangle; no UVs, per-vertex normals, materials, "
                    "rigs, animation, lights or hierarchy. ASCII STL is the same geometry as "
                    "text (format stl_ascii)";
        return ok_result("wrote " + format + " to " + path, d);
    }
    const int before = count_tris(scene);
    std::string err;
    std::vector<std::string> notes;
    const int read = stl_read(scene, path, err, notes);
    if (read < 0) return fail_result("interop_stl: " + err);
    nlohmann::json d;
    d["path"] = path;
    d["format"] = format;
    d["meshes"] = read;
    d["triangles"] = count_tris(scene) - before;
    if (!notes.empty()) {
        d["notes"] = notes;
        std::string joined;
        for (size_t i = 0; i < notes.size(); ++i) {
            if (i) joined += "; ";
            joined += notes[i];
        }
        d["note"] = joined;
    }
    return ok_result("read " + std::to_string(read) + " mesh(es) from " + format + " " + path, d);
}

// P3 — PLY read/write (cleanroom ASCII write, ASCII + binary
// little-endian read).
InteropResult interop_ply_op(Scene& scene, const nlohmann::json& op) {
    const std::string action = lower_str(json_str(op, "action", "write"));
    const std::string format = lower_str(json_str(op, "format", "ply"));
    const std::string path = json_str(op, "path", "");
    if (path.empty()) return fail_result("interop_ply needs 'path'");
    if (action != "write" && action != "read")
        return fail_result("interop_ply: unknown action '" + action + "' (write, read)");
    if (format != "ply")
        return fail_result("interop_ply: unknown format '" + format + "' (ply)");
    if (action == "write") {
        std::string err;
        if (!ply_write(scene, path, err))
            return fail_result("interop_ply: " + err);
        nlohmann::json d;
        d["path"] = path;
        d["format"] = format;
        d["meshes"] = static_cast<int>(render_meshes(scene).size());
        d["triangles"] = count_tris(scene);
        d["note"] = "ASCII PLY 1.0: one merged vertex/face list, world transforms are baked, "
                    "quads are preserved as 4-index faces, per-vertex normals and UVs where "
                    "the scene has them, vertex colours from the mesh material albedo; no "
                    "skinning, animation, lights or hierarchy";
        return ok_result("wrote " + format + " to " + path, d);
    }
    const int before = count_tris(scene);
    std::string err;
    std::vector<std::string> notes;
    const int read = ply_read(scene, path, err, notes);
    if (read < 0) return fail_result("interop_ply: " + err);
    nlohmann::json d;
    d["path"] = path;
    d["format"] = format;
    d["meshes"] = read;
    d["triangles"] = count_tris(scene) - before;
    if (!notes.empty()) {
        d["notes"] = notes;
        std::string joined;
        for (size_t i = 0; i < notes.size(); ++i) {
            if (i) joined += "; ";
            joined += notes[i];
        }
        d["note"] = joined;
    }
    return ok_result("read " + std::to_string(read) + " mesh(es) from " + format + " " + path, d);
}

InteropResult interop_compat_report_op(const Scene& scene, const nlohmann::json& op) {
    const std::string target = lower_str(json_str(op, "target", ""));
    if (target.empty()) return fail_result("interop_compat_report needs 'target'");
    if (!valid_target(target))
        return fail_result("interop_compat_report: unknown target '" + target +
                           "' (unity, godot, unreal, blender)");
    const std::vector<TargetIssue> issues = target_checks(scene, target);
    // Recommended format from the same scoring H03 uses.
    InteropResult rec = interop_auto_format_op(scene, {{"target", target}});
    std::string recommended = rec.ok && rec.data.contains("recommended")
                                  ? rec.data["recommended"].get<std::string>()
                                  : "";
    // Material intent against the recommended format.
    InteropResult mat = interop_material_intent_op(scene, {{"format", recommended}});
    int errors = 0, warnings = 0;
    nlohmann::json arr = nlohmann::json::array();
    for (const TargetIssue& i : issues) {
        arr.push_back(issue_json(i));
        if (i.severity == "error") ++errors;
        if (i.severity == "warning") ++warnings;
    }
    int dropped_slots = 0;
    if (mat.ok && mat.data.contains("materials")) {
        for (const auto& m : mat.data["materials"])
            dropped_slots += static_cast<int>(m["dropped"].size());
    }
    nlohmann::json d;
    d["schema"] = "kiln-compat-report/1";
    d["target"] = target;
    d["verdict"] = errors == 0 ? (warnings == 0 ? "pass" : "warn") : "fail";
    d["recommended_format"] = recommended;
    d["issues"] = arr;
    d["errors"] = errors;
    d["warnings"] = warnings;
    d["dropped_material_slots"] = dropped_slots;
    d["meshes"] = static_cast<int>(render_meshes(scene).size());
    d["triangles"] = count_tris(scene);
    d["note"] = "fixed rule tables over measured scene values (see interop.hpp); no target "
                "engine is installed on this host, so this predicts the importer's documented "
                "rules rather than running it";
    return ok_result("compatibility report for " + target + ": " + d["verdict"].get<std::string>() +
                         " (" + std::to_string(errors) + " error(s), " +
                         std::to_string(warnings) + " warning(s), recommended format " +
                         recommended + ")",
                     d);
}

}  // namespace kiln
