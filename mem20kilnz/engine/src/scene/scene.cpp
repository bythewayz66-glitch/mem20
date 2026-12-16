#include "scene.hpp"

#include "nurbs.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <initializer_list>
#include <sstream>

namespace kiln {
namespace {

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Texture bytes are binary, and scene JSON is text, so they are stored
// base64. Standard alphabet with padding; the decoder ignores whitespace
// and rejects characters outside the alphabet rather than guessing.
std::string base64_encode(const std::vector<uint8_t>& data) {
    static const char* kTable =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);
    for (size_t i = 0; i < data.size(); i += 3) {
        const size_t rem = data.size() - i;
        const uint32_t v = (uint32_t(data[i]) << 16) |
                           (rem > 1 ? (uint32_t(data[i + 1]) << 8) : 0) |
                           (rem > 2 ? uint32_t(data[i + 2]) : 0);
        out.push_back(kTable[(v >> 18) & 63]);
        out.push_back(kTable[(v >> 12) & 63]);
        out.push_back(rem > 1 ? kTable[(v >> 6) & 63] : '=');
        out.push_back(rem > 2 ? kTable[v & 63] : '=');
    }
    return out;
}

bool base64_decode(const std::string& s, std::vector<uint8_t>& out) {
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    out.clear();
    int acc = 0, bits = 0;
    for (char c : s) {
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t') continue;
        if (c == '=') break;
        const int v = val(c);
        if (v < 0) return false;
        acc = (acc << 6) | v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((acc >> bits) & 0xFF));
        }
    }
    return true;
}

uint32_t add_pos(Mesh& m, Vec3 p) {
    m.positions.push_back(p);
    return static_cast<uint32_t>(m.positions.size() - 1);
}

void add_face(Mesh& m, std::initializer_list<uint32_t> vs) {
    m.faces.push_back({std::vector<uint32_t>(vs)});
}

/// Per-face corner UVs, parallel to Mesh::faces (issue #584). No
/// primitive generated UVs, so a textured sphere/cube/loft sampled
/// texel (0,0) at every vertex: the zebra previewed plain white, the
/// axolotl plain black, the duck's wing the corner texel's teal.
/// Generators now record a real UV per face corner (seam corners get
/// u=1 where the wrap closes, which per-vertex UVs cannot express);
/// finish() expands them into corner_attr in fan order.
using FaceUvs = std::vector<std::vector<Vec2>>;

void add_face_uv(Mesh& m, FaceUvs& uvs, std::initializer_list<uint32_t> vs,
                 std::vector<Vec2> us) {
    add_face(m, vs);
    uvs.push_back(std::move(us));
}

/// Signed volume of a closed mesh, by the divergence theorem: the sum of the
/// signed tetrahedron volumes from the origin over every triangle. Positive
/// means the faces wind counter-clockwise seen from outside.
double mesh_signed_volume(const Mesh& m) {
    double vol = 0.0;
    for (const Face& f : m.faces) {
        if (f.v.size() < 3) continue;
        const Vec3& a = m.positions[f.v[0]];
        for (size_t k = 1; k + 1 < f.v.size(); ++k) {
            const Vec3& b = m.positions[f.v[k]];
            const Vec3& c = m.positions[f.v[k + 1]];
            vol += static_cast<double>(
                a.x * (b.y * c.z - b.z * c.y) - a.y * (b.x * c.z - b.z * c.x) +
                a.z * (b.x * c.y - b.y * c.x)) / 6.0;
        }
    }
    return vol;
}

/// Close a primitive with a consistent outward orientation.
///
/// Every primitive is authored by hand, and the curved ones (sphere, cylinder,
/// cone, torus) were wound inward while the cube was wound outward. Nothing
/// caught it because the surface area, the edge counts and the watertight test
/// are all orientation-blind -- only the *sign* of the volume shows it, and a
/// negative volume is a real defect the moment a solid kernel or a boolean
/// needs to know which side is inside.
///
/// Rather than hand-fix four generators and leave the next one to repeat the
/// mistake, the invariant is enforced here, at the one place every primitive
/// passes through: if the mesh encloses a negative volume, reverse every face.
/// A mesh with zero volume (a plane, an open sheet) is left alone, because
/// there is no inside to orient toward.
Mesh finish(Mesh m, FaceUvs uvs = {}) {
    if (mesh_signed_volume(m) < 0.0) {
        for (Face& f : m.faces) std::reverse(f.v.begin(), f.v.end());
        // Corner UVs are parallel to the faces; reversing a face's
        // winding reverses which corner is which, so reverse each
        // face's UV list with it and the pairing survives (#584 —
        // this used to drop corner attributes entirely).
        for (auto& fu : uvs) std::reverse(fu.begin(), fu.end());
        m.corner_attr.clear();
    }
    if (uvs.size() == m.faces.size()) {
        m.corner_attr.clear();
        for (size_t fi = 0; fi < m.faces.size(); ++fi) {
            const Face& f = m.faces[fi];
            if (f.v.size() < 3 || uvs[fi].size() != f.v.size()) continue;
            for (size_t k = 1; k + 1 < f.v.size(); ++k) {
                const size_t tri[3] = {0, k, k + 1};
                for (size_t c : tri) {
                    CornerAttr ca;
                    ca.uv = uvs[fi][c];
                    ca.has_uv = true;
                    ca.has_normal = false;  // shading mode decides
                    m.corner_attr.push_back(ca);
                }
            }
        }
    }
    mesh_sync_render(m);
    return m;
}

Mesh cube_mesh(Vec3 size) {
    Mesh m;
    m.name = "Cube";
    Vec3 h = size * 0.5f;
    add_pos(m, {-h.x, -h.y, -h.z});
    add_pos(m, {h.x, -h.y, -h.z});
    add_pos(m, {h.x, -h.y, h.z});
    add_pos(m, {-h.x, -h.y, h.z});
    add_pos(m, {-h.x, h.y, -h.z});
    add_pos(m, {h.x, h.y, -h.z});
    add_pos(m, {h.x, h.y, h.z});
    add_pos(m, {-h.x, h.y, h.z});
    // Cross-atlas UVs (#584): six faces in a 3x2 atlas so charts do
    // not overlap (per-face full-square UVs made every cube warn
    // uv_overlap in the gate) and a texture shows a different sixth
    // on each face, like a dice net.
    FaceUvs uvs;
    auto cell = [](int i) {
        const float cu = float(i % 3) / 3.0f, cv = float(i / 3) / 2.0f;
        return std::vector<Vec2>{{cu, cv},
                                 {cu + 1.0f / 3.0f, cv},
                                 {cu + 1.0f / 3.0f, cv + 0.5f},
                                 {cu, cv + 0.5f}};
    };
    add_face_uv(m, uvs, {3, 2, 6, 7}, cell(0));
    add_face_uv(m, uvs, {1, 0, 4, 5}, cell(1));
    add_face_uv(m, uvs, {0, 3, 7, 4}, cell(2));
    add_face_uv(m, uvs, {2, 1, 5, 6}, cell(3));
    add_face_uv(m, uvs, {7, 6, 5, 4}, cell(4));
    add_face_uv(m, uvs, {0, 1, 2, 3}, cell(5));
    return finish(m, uvs);
}

Mesh plane_mesh(Vec3 size) {
    Mesh m;
    m.name = "Plane";
    float hx = size.x * 0.5f, hz = size.z * 0.5f;
    add_pos(m, {-hx, 0, hz});
    add_pos(m, {hx, 0, hz});
    add_pos(m, {hx, 0, -hz});
    add_pos(m, {-hx, 0, -hz});
    FaceUvs uvs;
    add_face_uv(m, uvs, {0, 1, 2, 3}, {{0, 1}, {1, 1}, {1, 0}, {0, 0}});
    return finish(m, uvs);
}

Mesh sphere_mesh(Vec3 size, int seg) {
    Mesh m;
    m.name = "Sphere";
    int slices = std::max(8, seg);
    int stacks = std::max(6, seg / 2);
    Vec3 r = size * 0.5f;
    auto idx = [&](int i, int j) -> uint32_t {
        if (j == 0) return 0;
        if (j == stacks) return 1;
        return 2 + uint32_t((j - 1) * slices + (i % slices));
    };
    add_pos(m, {0, r.y, 0});
    add_pos(m, {0, -r.y, 0});
    for (int j = 1; j < stacks; ++j) {
        float v = float(j) / stacks;
        float theta = v * 3.14159265f;
        for (int i = 0; i < slices; ++i) {
            float phi = (float(i) / slices) * 6.2831853f;
            Vec3 n{std::sin(theta) * std::cos(phi), std::cos(theta), std::sin(theta) * std::sin(phi)};
            add_pos(m, {n.x * r.x, n.y * r.y, n.z * r.z});
        }
    }
    // Equirectangular UVs (#584): u around the equator (seam corner
    // u=1 where the wrap closes), v=1 at the top pole, 0 at the
    // bottom. Pole corners take the slice-centre u so the fan does
    // not smear one texel across the whole cap.
    FaceUvs uvs;
    auto U = [&](int i) { return float(i) / float(slices); };
    auto V = [&](int j) { return 1.0f - float(j) / float(stacks); };
    for (int i = 0; i < slices; ++i) {
        add_face_uv(m, uvs, {0, idx(i, 1), idx(i + 1, 1)},
                    {{U(i) + 0.5f / slices, 1}, {U(i), V(1)}, {U(i + 1), V(1)}});
        add_face_uv(m, uvs, {idx(i, stacks - 1), 1, idx(i + 1, stacks - 1)},
                    {{U(i), V(stacks - 1)},
                     {U(i) + 0.5f / slices, 0},
                     {U(i + 1), V(stacks - 1)}});
    }
    for (int j = 1; j < stacks - 1; ++j) {
        for (int i = 0; i < slices; ++i) {
            add_face_uv(m, uvs,
                        {idx(i, j), idx(i, j + 1), idx(i + 1, j + 1), idx(i + 1, j)},
                        {{U(i), V(j)}, {U(i), V(j + 1)}, {U(i + 1), V(j + 1)},
                         {U(i + 1), V(j)}});
        }
    }
    return finish(m, uvs);
}

Mesh cylinder_mesh(Vec3 size, int seg) {
    Mesh m;
    m.name = "Cylinder";
    int n = std::max(8, seg);
    float hx = size.x * 0.5f, hy = size.y * 0.5f, hz = size.z * 0.5f;
    uint32_t top = add_pos(m, {0, hy, 0});
    uint32_t bot = add_pos(m, {0, -hy, 0});
    std::vector<uint32_t> ring0, ring1;
    for (int i = 0; i < n; ++i) {
        float a = (float(i) / n) * 6.2831853f;
        ring0.push_back(add_pos(m, {std::cos(a) * hx, -hy, std::sin(a) * hz}));
        ring1.push_back(add_pos(m, {std::cos(a) * hx, hy, std::sin(a) * hz}));
    }
    FaceUvs uvs;
    auto disc = [&](int i) {
        float a = (float(i) / n) * 6.2831853f;
        return Vec2{0.5f + 0.5f * std::cos(a), 0.5f + 0.5f * std::sin(a)};
    };
    for (int i = 0; i < n; ++i) {
        int j = (i + 1) % n;
        float u0 = float(i) / n, u1 = float(i + 1) / n;
        add_face_uv(m, uvs, {ring0[i], ring0[j], ring1[j], ring1[i]},
                    {{u0, 0}, {u1, 0}, {u1, 1}, {u0, 1}});
        add_face_uv(m, uvs, {top, ring1[i], ring1[j]},
                    {{0.5f, 0.5f}, disc(i), disc(i + 1)});
        add_face_uv(m, uvs, {bot, ring0[j], ring0[i]},
                    {{0.5f, 0.5f}, disc(i + 1), disc(i)});
    }
    return finish(m, uvs);
}

Mesh cone_mesh(Vec3 size, int seg) {
    Mesh m;
    m.name = "Cone";
    int n = std::max(8, seg);
    float hx = size.x * 0.5f, hy = size.y * 0.5f, hz = size.z * 0.5f;
    uint32_t tip = add_pos(m, {0, hy, 0});
    uint32_t bot = add_pos(m, {0, -hy, 0});
    std::vector<uint32_t> ring;
    for (int i = 0; i < n; ++i) {
        float a = (float(i) / n) * 6.2831853f;
        ring.push_back(add_pos(m, {std::cos(a) * hx, -hy, std::sin(a) * hz}));
    }
    FaceUvs uvs;
    auto disc = [&](int i) {
        float a = (float(i) / n) * 6.2831853f;
        return Vec2{0.5f + 0.5f * std::cos(a), 0.5f + 0.5f * std::sin(a)};
    };
    for (int i = 0; i < n; ++i) {
        int j = (i + 1) % n;
        float u0 = float(i) / n, u1 = float(i + 1) / n;
        add_face_uv(m, uvs, {ring[i], ring[j], tip},
                    {{u0, 0}, {u1, 0}, {(u0 + u1) * 0.5f, 1}});
        add_face_uv(m, uvs, {bot, ring[j], ring[i]},
                    {{0.5f, 0.5f}, disc(i + 1), disc(i)});
    }
    return finish(m, uvs);
}

Mesh torus_mesh(Vec3 size, int seg) {
    Mesh m;
    m.name = "Torus";
    int segs = std::max(8, seg);
    int tubes = std::max(8, seg / 2);
    float R = size.x * 0.35f;
    float r = size.y * 0.18f;
    auto idx = [&](int i, int j) -> uint32_t {
        return uint32_t((i % segs) * tubes + (j % tubes));
    };
    for (int i = 0; i < segs; ++i) {
        float a = (float(i) / segs) * 6.2831853f;
        for (int j = 0; j < tubes; ++j) {
            float b = (float(j) / tubes) * 6.2831853f;
            add_pos(m, {(R + r * std::cos(b)) * std::cos(a), r * std::sin(b), (R + r * std::cos(b)) * std::sin(a)});
        }
    }
    FaceUvs uvs;
    for (int i = 0; i < segs; ++i) {
        for (int j = 0; j < tubes; ++j) {
            float u0 = float(i) / segs, u1 = float(i + 1) / segs;
            float v0 = float(j) / tubes, v1 = float(j + 1) / tubes;
            add_face_uv(m, uvs,
                        {idx(i, j), idx(i + 1, j), idx(i + 1, j + 1), idx(i, j + 1)},
                        {{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}});
        }
    }
    return finish(m, uvs);
}

nlohmann::json vec3_json(Vec3 v) { return nlohmann::json::array({v.x, v.y, v.z}); }
Vec3 vec3_from(const nlohmann::json& j, Vec3 d = {}) {
    if (!j.is_array() || j.size() < 3) return d;
    return {j[0].get<float>(), j[1].get<float>(), j[2].get<float>()};
}

}  // namespace

Mesh make_primitive(PrimType type, Vec3 size, int segments) {
    switch (type) {
        case PrimType::Cube: return cube_mesh(size);
        case PrimType::Plane: return plane_mesh(size);
        case PrimType::Sphere: return sphere_mesh(size, segments);
        case PrimType::Cylinder: return cylinder_mesh(size, segments);
        case PrimType::Cone: return cone_mesh(size, segments);
        case PrimType::Torus: return torus_mesh(size, segments);
    }
    return cube_mesh(size);
}

const char* prim_name(PrimType t) {
    switch (t) {
        case PrimType::Cube: return "cube";
        case PrimType::Plane: return "plane";
        case PrimType::Sphere: return "sphere";
        case PrimType::Cylinder: return "cylinder";
        case PrimType::Cone: return "cone";
        case PrimType::Torus: return "torus";
    }
    return "cube";
}

bool parse_prim(const std::string& s, PrimType& out) {
    std::string k = lower(s);
    if (k == "cube" || k == "box") out = PrimType::Cube;
    else if (k == "plane" || k == "ground" || k == "floor" || k == "quad") out = PrimType::Plane;
    else if (k == "sphere" || k == "ball" || k == "ico") out = PrimType::Sphere;
    else if (k == "cylinder" || k == "tube") out = PrimType::Cylinder;
    else if (k == "cone") out = PrimType::Cone;
    else if (k == "torus" || k == "donut" || k == "doughnut") out = PrimType::Torus;
    else return false;
    return true;
}

const char* node_type_name(NodeType t) {
    switch (t) {
        case NodeType::Mesh: return "mesh";
        case NodeType::Camera: return "camera";
        case NodeType::Light: return "light";
        case NodeType::Empty: return "empty";
        case NodeType::Bone: return "bone";
    }
    return "empty";
}

int Scene::find_node(const std::string& name) const {
    std::string k = lower(name);
    for (int i = 0; i < static_cast<int>(nodes.size()); ++i) {
        if (lower(nodes[i].name) == k) return i;
    }
    return -1;
}

int Scene::find_node_id(uint32_t id) const {
    for (int i = 0; i < static_cast<int>(nodes.size()); ++i) {
        if (nodes[i].id == id) return i;
    }
    return -1;
}

Node* Scene::node_by_name(const std::string& name) {
    int i = find_node(name);
    return i < 0 ? nullptr : &nodes[i];
}
const Node* Scene::node_by_name(const std::string& name) const {
    int i = find_node(name);
    return i < 0 ? nullptr : &nodes[i];
}

std::string Scene::unique_name(std::string base) const {
    if (base.empty()) base = "Object";
    if (find_node(base) < 0) return base;
    for (int i = 1; i < 10000; ++i) {
        std::ostringstream os;
        os << base << "." << (i < 10 ? "00" : i < 100 ? "0" : "") << i;
        if (find_node(os.str()) < 0) return os.str();
    }
    return base + ".x";
}

int Scene::add_node(Node n) {
    if (n.id == 0) n.id = next_id++;
    else if (n.id >= next_id) next_id = n.id + 1;
    if (n.name.empty()) n.name = unique_name("Object");
    else n.name = unique_name(n.name);
    nodes.push_back(std::move(n));
    return static_cast<int>(nodes.size()) - 1;
}

bool Scene::remove_node_at(int index) {
    if (index < 0 || index >= static_cast<int>(nodes.size())) return false;
    uint32_t id = nodes[index].id;
    for (auto& n : nodes) {
        if (n.parent >= 0 && n.parent < static_cast<int>(nodes.size()) && nodes[n.parent].id == id)
            n.parent = -1;
    }
    nodes.erase(nodes.begin() + index);
    if (selection == index) {
        selection = -1;
        face_sel.clear();
        edge_sel.clear();
        vert_sel.clear();
        edit_mode = EditMode::Object;
    } else if (selection > index)
        --selection;
    if (active_camera == index) active_camera = -1;
    else if (active_camera > index) --active_camera;
    for (auto& n : nodes) {
        if (n.parent > index) --n.parent;
        else if (n.parent == index) n.parent = -1;
    }
    return true;
}

Mat4 Scene::rest_matrix(int index) const {
    if (index < 0 || index >= static_cast<int>(nodes.size())) return Mat4::identity();
    const Node& n = nodes[index];
    Mat4 local = trs(n.translation, n.rotation_deg, n.scale);
    if (n.parent >= 0 && n.parent != index) return mul(rest_matrix(n.parent), local);
    return local;
}

Mat4 Scene::world_matrix(int index) const {
    if (index < 0 || index >= static_cast<int>(nodes.size())) return Mat4::identity();
    const Node& n = nodes[index];
    Mat4 local = trs(n.translation, n.rotation_deg, n.scale);
    if (n.type == NodeType::Bone) local = mul(local, trs(n.pose_loc, n.pose_rot, {1, 1, 1}));
    if (n.parent >= 0 && n.parent != index) return mul(world_matrix(n.parent), local);
    return local;
}

nlohmann::json scene_to_json(const Scene& s) {
    nlohmann::json j;
    j["name"] = s.name;
    j["next_id"] = s.next_id;
    j["selection"] = s.selection;
    j["active_camera"] = s.active_camera;
    j["edit_mode"] = edit_mode_name(s.edit_mode);
    j["face_sel"] = s.face_sel;
    j["vert_sel"] = s.vert_sel;
    // Clips are serialized so a journal can replay a build that animated
    // something. They were not before, which meant a replay silently produced a
    // static scene even though every op had been recorded.
    j["frame"] = s.frame;
    j["active_clip"] = s.active_clip;
    // Render environment (v2.0 P11 slice 2): IBL sky/texture and fog.
    // The env texture is stored by name, not index — indices shift when
    // a texture is added or removed, names are the stable handle. A
    // name that no longer resolves loads as the procedural sky, which
    // is recorded in the loader, not hidden.
    j["environment"] = {
        {"enabled", s.env.enabled},
        {"mode", s.env.mode},
        {"zenith", vec3_json(s.env.zenith)},
        {"horizon", vec3_json(s.env.horizon)},
        {"ground", vec3_json(s.env.ground)},
        {"intensity", s.env.intensity},
        {"color_space", "srgb"},
        {"texture", s.env.tex >= 0 && s.env.tex < static_cast<int>(s.textures.size())
                        ? s.textures[static_cast<size_t>(s.env.tex)].name
                        : ""},
    };
    j["fog"] = {
        {"enabled", s.fog.enabled},
        {"density", s.fog.density},
        {"albedo", vec3_json(s.fog.albedo)},
        {"albedo_space", "srgb"},
        {"g", s.fog.g},
    };
    j["graphs"] = graphs_to_json(s.graphs);
    j["clips"] = nlohmann::json::array();
    for (const Clip& c : s.clips) {
        nlohmann::json jc = nlohmann::json::object();
        jc["name"] = c.name;
        jc["fps"] = c.fps;
        jc["tracks"] = nlohmann::json::array();
        for (const Track& t : c.tracks) {
            nlohmann::json jt = nlohmann::json::object();
            jt["node"] = t.node;
            jt["channel"] = static_cast<int>(t.channel);
            jt["keys"] = nlohmann::json::array();
            for (const Keyframe& k : t.keys) {
                nlohmann::json jk = nlohmann::json::object();
                jk["frame"] = k.frame;
                jk["value"] = nlohmann::json::array({k.value.x, k.value.y, k.value.z});
                jk["interp"] = static_cast<int>(k.interp);
                jk["ease"] = static_cast<int>(k.ease);
                jk["in_tan"] = nlohmann::json::array({k.in_tan.x, k.in_tan.y, k.in_tan.z});
                jk["out_tan"] =
                    nlohmann::json::array({k.out_tan.x, k.out_tan.y, k.out_tan.z});
                if (!k.weights.empty()) jk["weights"] = k.weights;
                jt["keys"].push_back(std::move(jk));
            }
            jc["tracks"].push_back(std::move(jt));
        }
        j["clips"].push_back(std::move(jc));
    }
    // Drivers and NLA strips (v4.0 P6), serialized like the clips.
    j["drivers"] = nlohmann::json::array();
    for (const Driver& d : s.drivers) {
        j["drivers"].push_back({{"name", d.name},
                                {"source_node", d.source_node},
                                {"source_channel", static_cast<int>(d.source_channel)},
                                {"source_axis", d.source_axis},
                                {"target_node", d.target_node},
                                {"target_channel", static_cast<int>(d.target_channel)},
                                {"target_axis", d.target_axis},
                                {"mode", d.mode},
                                {"scale", d.scale},
                                {"offset", d.offset},
                                {"clamp", d.clamp},
                                {"min_value", d.min_value},
                                {"max_value", d.max_value},
                                {"enabled", d.enabled}});
    }
    j["nla_strips"] = nlohmann::json::array();
    for (const NlaStrip& st : s.nla_strips) {
        j["nla_strips"].push_back({{"name", st.name},
                                   {"clip", st.clip},
                                   {"start", st.start},
                                   {"repeat", st.repeat},
                                   {"weight", st.weight},
                                   {"fade_in", st.fade_in},
                                   {"fade_out", st.fade_out},
                                   {"additive", st.additive},
                                   {"enabled", st.enabled}});
    }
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
    j["edge_sel"] = nlohmann::json::array();
    for (auto e : s.edge_sel) {
        nlohmann::json je = nlohmann::json::array();
        je.push_back(e.a);
        je.push_back(e.b);
        j["edge_sel"].push_back(std::move(je));
    }
    j["materials"] = nlohmann::json::array();
    for (const auto& m : s.materials) {
        j["materials"].push_back({
            {"name", m.name},
            {"albedo", vec3_json(m.albedo)},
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
            {"attenuation_color", vec3_json(m.attenuation_color)},
            {"attenuation_distance", m.attenuation_distance},
            {"ior", m.ior},
            {"specular_factor", m.specular_factor},
            {"specular_color", vec3_json(m.specular_color)},
            {"tex_base_color", m.tex_base_color},
            {"tex_metallic_roughness", m.tex_metallic_roughness},
            {"tex_normal", m.tex_normal},
            {"tex_occlusion", m.tex_occlusion},
            {"tex_emissive", m.tex_emissive},
            {"texcoord", m.texcoord}
        });
    }
    j["textures"] = nlohmann::json::array();
    for (const auto& t : s.textures) {
        j["textures"].push_back({
            {"name", t.name},
            {"mime_type", t.mime_type},
            {"source", t.source},
            {"width", t.width},
            {"height", t.height},
            {"data_b64", base64_encode(t.bytes)}
        });
    }
    j["meshes"] = nlohmann::json::array();
    for (const auto& mesh : s.meshes) {
        nlohmann::json jm = nlohmann::json::object();
        jm["name"] = mesh.name;
        jm["positions"] = nlohmann::json::array();
        for (const auto& p : mesh.positions) jm["positions"].push_back(vec3_json(p));
        jm["faces"] = nlohmann::json::array();
        for (const auto& f : mesh.faces) jm["faces"].push_back(f.v);
        jm["lod"] = mesh.lod;
        // Smooth shading rides with the mesh: primitives set it true and
        // mesh_sync_render welds on the smooth normals, so a sphere exports
        // as 266 shared vertices. It was never written, so every save/load
        // and undo/redo round trip dropped it, the mesh re-synced
        // flat-shaded, and the same sphere exported as a 1,104-vertex
        // triangle soup. The default is false, matching Mesh.
        jm["smooth"] = mesh.smooth;
        jm["joints"] = mesh.joints;
        // Corner UVs and normals, in the same triangulated fan order
        // mesh_sync_render reads. Without this a save/load round trip drops
        // every UV a uv_box or uv_planar op just made, and the reloaded mesh
        // exports with no TEXCOORD_0.
        if (!mesh.corner_attr.empty()) {
            jm["corner_attr"] = nlohmann::json::array();
            for (const auto& ca : mesh.corner_attr) {
                jm["corner_attr"].push_back({
                    {"n", vec3_json(ca.n)},
                    {"uv", nlohmann::json::array({ca.uv.x, ca.uv.y})},
                    {"has_uv", ca.has_uv},
                    {"has_normal", ca.has_normal}
                });
            }
        }
        if (!mesh.skin.empty()) {
            jm["skin"] = nlohmann::json::array();
            for (const auto& sv : mesh.skin) {
                nlohmann::json js = nlohmann::json::object();
                js["j"] = nlohmann::json::array({sv.j[0], sv.j[1], sv.j[2], sv.j[3]});
                js["w"] = nlohmann::json::array({sv.w[0], sv.w[1], sv.w[2], sv.w[3]});
                jm["skin"].push_back(std::move(js));
            }
        }
        if (!mesh.inv_bind.empty()) {
            jm["inv_bind"] = nlohmann::json::array();
            for (const auto& M : mesh.inv_bind) {
                nlohmann::json a = nlohmann::json::array();
                for (int i = 0; i < 16; ++i) a.push_back(M.m[i]);
                jm["inv_bind"].push_back(std::move(a));
            }
        }
        jm["shapes"] = nlohmann::json::array();
        for (const auto& sh : mesh.shapes) {
            nlohmann::json js = nlohmann::json::object();
            js["name"] = sh.name;
            js["value"] = sh.value;
            js["delta"] = nlohmann::json::array();
            for (const auto& d : sh.delta) js["delta"].push_back(vec3_json(d));
            jm["shapes"].push_back(std::move(js));
        }
        // Modifier stack (v2.0 P9 slice 1). The base geometry is stored
        // as usual; the stack rides alongside it, so a save/load round
        // trip keeps both the model and the recipe that modifies it.
        if (!mesh.modifiers.empty()) jm["modifiers"] = modifiers_to_json(mesh.modifiers);
        // UV seams (v2.0 P10 slice 1). The cut edges the last uv_unwrap
        // used, so a save/load round trip keeps the unwrap reproducible:
        // re-running uv_unwrap with the stored seams gives the same UVs.
        if (!mesh.uv_seams.empty()) {
            jm["uv_seams"] = nlohmann::json::array();
            for (const Edge& e : mesh.uv_seams)
                jm["uv_seams"].push_back(nlohmann::json::array({e.a, e.b}));
        }
        if (!mesh.attributes.empty()) {
            jm["attributes"] = nlohmann::json::array();
            for (const auto& at : mesh.attributes) {
                jm["attributes"].push_back({
                    {"name", at.name},
                    {"domain", at.domain},
                    {"components", at.components},
                    {"source", at.source},
                    {"values", at.values}
                });
            }
        }
        j["meshes"].push_back(std::move(jm));
    }
    // B-Rep solids (v2.0 P7 slice 1). Vertices and face loops only;
    // normals are re-derived from the winding on load, so a file that
    // disagrees with its own winding is caught by solid_check rather
    // than trusted.
    j["solids"] = nlohmann::json::array();
    for (const auto& solid : s.solids) {
        nlohmann::json js = nlohmann::json::object();
        js["name"] = solid.name;
        js["verts"] = nlohmann::json::array();
        for (const auto& p : solid.verts) js["verts"].push_back(vec3_json(p));
        js["faces"] = nlohmann::json::array();
        for (const auto& f : solid.faces) js["faces"].push_back(f.v);
        j["solids"].push_back(std::move(js));
    }
    // NURBS curves and surfaces (v2.0 P7 slice 2). Degree, control
    // points, knots and weights are stored verbatim; `closed` is
    // re-derived from the points on load, not trusted.
    j["curves"] = nlohmann::json::array();
    for (const auto& c : s.curves) {
        nlohmann::json jc = nlohmann::json::object();
        jc["name"] = c.name;
        jc["degree"] = c.degree;
        jc["points"] = nlohmann::json::array();
        for (const auto& p : c.points) jc["points"].push_back(vec3_json(p));
        jc["knots"] = c.knots;
        jc["weights"] = c.weights;
        j["curves"].push_back(std::move(jc));
    }
    j["surfaces"] = nlohmann::json::array();
    for (const auto& surf : s.surfaces) {
        nlohmann::json js = nlohmann::json::object();
        js["name"] = surf.name;
        js["degree_u"] = surf.degree_u;
        js["degree_v"] = surf.degree_v;
        js["points"] = nlohmann::json::array();
        for (const auto& row : surf.points) {
            nlohmann::json jr = nlohmann::json::array();
            for (const auto& p : row) jr.push_back(vec3_json(p));
            js["points"].push_back(std::move(jr));
        }
        js["knots_u"] = surf.knots_u;
        js["knots_v"] = surf.knots_v;
        js["weights"] = surf.weights;
        j["surfaces"].push_back(std::move(js));
    }
    // 2D sketches (v2.0 P7 slice 4). Geometry parameters and
    // constraints are stored verbatim; the last solve's report
    // (status, residual, degrees of freedom, free variables) is
    // stored with them so a loaded sketch still says how
    // constrained it is.
    j["sketches"] = nlohmann::json::array();
    for (const auto& sk : s.sketches) {
        nlohmann::json jsk = nlohmann::json::object();
        jsk["name"] = sk.name;
        jsk["geoms"] = nlohmann::json::array();
        for (const auto& g : sk.geoms) {
            nlohmann::json jg = nlohmann::json::object();
            jg["kind"] = sketch_geom_kind_name(g.kind);
            jg["params"] = g.p;
            jsk["geoms"].push_back(std::move(jg));
        }
        jsk["constraints"] = nlohmann::json::array();
        for (const auto& c : sk.constraints) {
            nlohmann::json jc = nlohmann::json::object();
            jc["type"] = sketch_constraint_kind_name(c.kind);
            jc["a"] = {c.a.geom, c.a.part};
            jc["b"] = {c.b.geom, c.b.part};
            jc["value"] = c.value;
            jc["at"] = {c.at.x, c.at.y};
            jsk["constraints"].push_back(std::move(jc));
        }
        jsk["status"] = sk.status;
        jsk["max_residual"] = sk.max_residual;
        jsk["dof"] = sk.dof;
        jsk["free_vars"] = sk.free_vars;
        jsk["worst_constraint"] = sk.worst_constraint;
        jsk["solve_iterations"] = sk.solve_iterations;
        j["sketches"].push_back(std::move(jsk));
    }
    // Metaball sets and cloud volumes (v4.0 P8): stored verbatim,
    // validated on load.
    j["metaballs"] = nlohmann::json::array();
    for (const auto& set : s.metaballs) {
        nlohmann::json jm = nlohmann::json::object();
        jm["name"] = set.name;
        jm["threshold"] = set.threshold;
        jm["balls"] = nlohmann::json::array();
        for (const auto& b : set.balls)
            jm["balls"].push_back({{"center", vec3_json(b.center)},
                                   {"radius", b.radius},
                                   {"strength", b.strength}});
        j["metaballs"].push_back(std::move(jm));
    }
    j["clouds"] = nlohmann::json::array();
    for (const auto& c : s.clouds) {
        j["clouds"].push_back({{"name", c.name},
                                {"center", vec3_json(c.center)},
                                {"size", vec3_json(c.size)},
                                {"density", c.density},
                                {"albedo", vec3_json(c.albedo)},
                                {"g", c.g},
                                {"noise", c.noise},
                                {"coverage", c.coverage},
                                {"frequency", c.frequency},
                                {"octaves", c.octaves},
                                {"seed", c.seed},
                                {"falloff", c.falloff}});
    }
    j["nodes"] = nlohmann::json::array();
    for (const auto& n : s.nodes) {
        j["nodes"].push_back({
            {"id", n.id},
            {"name", n.name},
            {"type", node_type_name(n.type)},
            {"translation", vec3_json(n.translation)},
            {"rotation_deg", vec3_json(n.rotation_deg)},
            {"scale", vec3_json(n.scale)},
            {"parent", n.parent},
            {"mesh", n.mesh},
            {"material", n.material},
            {"fov_deg", n.fov_deg},
            {"light", n.light == LightType::Point   ? "point"
                        : n.light == LightType::Spot ? "spot"
                                                     : "sun"},
            {"light_color", vec3_json(n.light_color)},
            {"light_intensity", n.light_intensity},
            {"light_range", n.light_range},
            {"light_angle_deg", n.light_angle_deg},
            {"pose_rot", vec3_json(n.pose_rot)},
            {"pose_loc", vec3_json(n.pose_loc)},
            {"bone_length", n.bone_length}
        });
    }
    // Intent compilation state (v3.0 P13 slice 1). Old saves have no
    // key; the loader leaves the default empty state.
    j["intent"] = intent_state_to_json(s.intent);
    // Provenance state (v3.0 P13 slice 3, Family C). Same rule.
    j["provenance"] = provenance_to_json(s.provenance);
    // Agent-protocol state (v3.0 P13 slice 4, Family D). Same rule.
    j["protocol"] = protocol_to_json(s.protocol);
    // Generation state (v3.0 P13 slice 5, Family E). Same rule.
    j["gen"] = gen_state_to_json(s.gen);
    // mem20 substrate state (v3.0 P13 slice 10, Family J). Same rule.
    j["mem"] = mem_state_to_json(s.mem);
    // MSPaint-floor state (v3.0 P13 slice 11, Family K). Same rule.
    j["ux"] = ux_state_to_json(s.ux);
    // Generative-pipeline state (v3.0 P13 slice 12, Family L). Same rule.
    j["genpipe"] = genpipe_state_to_json(s.genpipe);
    // Factory state (v3.0 P17 slice 1). Same rule.
    j["factory"] = factory_state_to_json(s.factory);
    // Sequencer + motion tracking (v4.0 P14). Same rule.
    j["seq"] = seq_state_to_json(s.seq);
    // FreeCAD tail (v4.0 P15). Same rule.
    j["p15"] = p15_state_to_json(s.p15);
    // Collaborative modelling (beyond v3.0). Same rule.
    j["collab"] = collab_to_json(s.collab);
    // Asset marketplace (beyond v3.0). Same rule.
    j["market"] = market_to_json(s.market);
    // Reference library (v5 slice 2). Same rule.
    j["reflib"] = reflib_to_json(s.reflib);
    j["detail_fields"] = detail_fields_to_json(s.detail_fields);
    j["declared_intents"] = declared_intents_to_json(s.declared_intents);
    j["groom_fields"] = groom_fields_to_json(s.groom_fields);
    j["cloth_bodies"] = cloth_bodies_to_json(s.cloth_bodies);
    j["audio_tracks"] = audio_tracks_to_json(s.audio_tracks);
    j["destruction_bodies"] =
        destruction_bodies_to_json(s.destruction_bodies);
    j["vegetation_plants"] =
        vegetation_plants_to_json(s.vegetation_plants);
    j["architecture_buildings"] =
        architecture_buildings_to_json(s.architecture_buildings);
    j["water_bodies"] = water_bodies_to_json(s.water_bodies);
    j["sim_caches"] = sim_caches_to_json(s.sim_caches);
    j["teamwork"] = teamwork_to_json(s.teamwork);
    j["capstone"] = capstone_to_json(s.capstone);
    j["delivery"] = delivery_to_json(s.delivery);
    // Material shader graphs (v4.0 P5). Same rule.
    j["shaders"] = shaders_to_json(s.shaders);
    return j;
}

bool scene_from_json(const nlohmann::json& j, Scene& s) {
    s = Scene{};
    s.name = j.value("name", "untitled");
    s.next_id = j.value("next_id", 1u);
    s.selection = j.value("selection", -1);
    s.active_camera = j.value("active_camera", -1);
    {
        std::string em = j.value("edit_mode", "object");
        s.edit_mode = em == "face" ? EditMode::Face : em == "edge" ? EditMode::Edge
                       : (em == "vert" || em == "vertex" || em == "verts") ? EditMode::Vert
                       : EditMode::Object;
    }
    if (j.contains("face_sel") && j["face_sel"].is_array()) s.face_sel = j["face_sel"].get<std::vector<int>>();
    if (j.contains("vert_sel") && j["vert_sel"].is_array()) s.vert_sel = j["vert_sel"].get<std::vector<uint32_t>>();
    if (j.contains("edge_sel") && j["edge_sel"].is_array()) {
        for (const auto& je : j["edge_sel"]) {
            if (je.is_array() && je.size() >= 2) s.edge_sel.push_back(make_edge(je[0].get<uint32_t>(), je[1].get<uint32_t>()));
        }
    }
    // The environment texture is stored by name in JSON and resolved
    // after the texture loop below (textures load after this block); a
    // name that no longer resolves falls back to the procedural sky.
    std::string env_tex_name;
    if (j.contains("environment") && j["environment"].is_object()) {
        const auto& je = j["environment"];
        s.env.enabled = je.value("enabled", false);
        s.env.mode = je.value("mode", "sky");
        if (s.env.mode != "sky" && s.env.mode != "texture") s.env.mode = "sky";
        s.env.zenith = vec3_from(je["zenith"], s.env.zenith);
        s.env.horizon = vec3_from(je["horizon"], s.env.horizon);
        s.env.ground = vec3_from(je["ground"], s.env.ground);
        s.env.intensity = je.value("intensity", 1.0f);
        s.env.tex = -1;
        env_tex_name = je.value("texture", "");
    }
    if (j.contains("fog") && j["fog"].is_object()) {
        const auto& jf = j["fog"];
        s.fog.enabled = jf.value("enabled", false);
        s.fog.density = jf.value("density", 0.0f);
        s.fog.albedo = vec3_from(jf["albedo"], s.fog.albedo);
        s.fog.g = jf.value("g", 0.0f);
        if (s.fog.density < 0.0f) s.fog.density = 0.0f;
        if (s.fog.g < -1.0f || s.fog.g > 1.0f) s.fog.g = 0.0f;
    }
    if (j.contains("materials")) {
        for (const auto& jm : j["materials"]) {
            Material m;
            m.name = jm.value("name", "Material");
            m.albedo = vec3_from(jm["albedo"], m.albedo);
            // Files saved before colour-space tracking have no key; their
            // albedo values were written by the DSL path, so sRGB is the
            // correct default, not a guess.
            m.albedo_space = jm.value("albedo_space", "srgb") == "linear"
                                 ? ColorSpace::Linear
                                 : ColorSpace::SRGB;
            m.roughness = jm.value("roughness", 0.45f);
            m.metallic = jm.value("metallic", 0.0f);
            m.emission = jm.value("emission", 0.0f);
            m.sss = jm.value("sss", 0.0f);
            m.sss_scale = jm.value("sss_scale", 0.2f);
            // Files saved before the v4.0 P5 PBR fields have no keys; the
            // defaults are the old behaviour (opaque, single-sided,
            // unit strengths), not a guess.
            m.opacity = jm.value("opacity", 1.0f);
            const std::string am = jm.value("alpha_mode", "opaque");
            m.alpha_mode = am == "mask"    ? Material::AlphaMode::Mask
                           : am == "blend" ? Material::AlphaMode::Blend
                                           : Material::AlphaMode::Opaque;
            m.alpha_cutoff = jm.value("alpha_cutoff", 0.5f);
            m.double_sided = jm.value("double_sided", false);
            m.normal_scale = jm.value("normal_scale", 1.0f);
            m.occlusion_strength = jm.value("occlusion_strength", 1.0f);
            // Files saved before v5 slice 6 transmission have no keys;
            // the defaults are the old behaviour (opaque, ior 1.5).
            m.transmission = jm.value("transmission", 0.0f);
            m.thickness = jm.value("thickness", 0.0f);
            if (jm.contains("attenuation_color"))
                m.attenuation_color = vec3_from(jm["attenuation_color"], m.attenuation_color);
            m.attenuation_distance = jm.value("attenuation_distance", 0.0f);
            m.ior = jm.value("ior", 1.5f);
            m.specular_factor = jm.value("specular_factor", 1.0f);
            if (jm.contains("specular_color"))
                m.specular_color = vec3_from(jm["specular_color"], m.specular_color);
            m.tex_base_color = jm.value("tex_base_color", -1);
            m.tex_metallic_roughness = jm.value("tex_metallic_roughness", -1);
            m.tex_normal = jm.value("tex_normal", -1);
            m.tex_occlusion = jm.value("tex_occlusion", -1);
            m.tex_emissive = jm.value("tex_emissive", -1);
            m.texcoord = jm.value("texcoord", 0);
            s.materials.push_back(m);
        }
    }
    if (j.contains("textures") && j["textures"].is_array()) {
        for (const auto& jt : j["textures"]) {
            Texture t;
            t.name = jt.value("name", "Texture");
            t.mime_type = jt.value("mime_type", "image/png");
            t.source = jt.value("source", "");
            t.width = jt.value("width", 0);
            t.height = jt.value("height", 0);
            std::vector<uint8_t> bytes;
            if (jt.contains("data_b64") && jt["data_b64"].is_string() &&
                base64_decode(jt["data_b64"].get<std::string>(), bytes)) {
                t.bytes = std::move(bytes);
            }
            s.textures.push_back(std::move(t));
        }
    }
    if (s.env.mode == "texture" && !env_tex_name.empty()) {
        s.env.tex = -1;
        for (int ti = 0; ti < static_cast<int>(s.textures.size()); ++ti) {
            if (s.textures[static_cast<size_t>(ti)].name == env_tex_name) {
                s.env.tex = ti;
                break;
            }
        }
        if (s.env.tex < 0) s.env.mode = "sky";
    }
    if (j.contains("meshes")) {
        for (const auto& jm : j["meshes"]) {
            Mesh mesh;
            mesh.name = jm.value("name", "Mesh");
            if (jm.contains("positions")) {
                for (const auto& p : jm["positions"]) mesh.positions.push_back(vec3_from(p));
            }
            if (jm.contains("faces")) {
                for (const auto& f : jm["faces"]) {
                    Face face;
                    if (f.is_array()) face.v = f.get<std::vector<uint32_t>>();
                    mesh.faces.push_back(std::move(face));
                }
            }
            if (jm.contains("vertices")) {
                for (const auto& v : jm["vertices"]) {
                    Vertex vx;
                    vx.p = vec3_from(v["p"]);
                    vx.n = vec3_from(v["n"], {0, 1, 0});
                    if (v.contains("uv") && v["uv"].is_array() && v["uv"].size() >= 2)
                        vx.uv = {v["uv"][0].get<float>(), v["uv"][1].get<float>()};
                    mesh.vertices.push_back(vx);
                }
            }
            if (jm.contains("indices")) mesh.indices = jm["indices"].get<std::vector<uint32_t>>();
            mesh.lod = jm.value("lod", 0);
            mesh.smooth = jm.value("smooth", false);
            if (jm.contains("joints") && jm["joints"].is_array()) mesh.joints = jm["joints"].get<std::vector<int>>();
            if (jm.contains("skin") && jm["skin"].is_array()) {
                for (const auto& js : jm["skin"]) {
                    SkinVert sv;
                    if (js.contains("j") && js["j"].is_array())
                        for (int i = 0; i < 4 && i < int(js["j"].size()); ++i) sv.j[i] = js["j"][i].get<uint16_t>();
                    if (js.contains("w") && js["w"].is_array())
                        for (int i = 0; i < 4 && i < int(js["w"].size()); ++i) sv.w[i] = js["w"][i].get<float>();
                    mesh.skin.push_back(sv);
                }
            }
            if (jm.contains("inv_bind") && jm["inv_bind"].is_array()) {
                for (const auto& a : jm["inv_bind"]) {
                    Mat4 M = Mat4::identity();
                    if (a.is_array())
                        for (int i = 0; i < 16 && i < int(a.size()); ++i) M.m[i] = a[i].get<float>();
                    mesh.inv_bind.push_back(M);
                }
            }
            if (jm.contains("shapes") && jm["shapes"].is_array()) {
                for (const auto& js : jm["shapes"]) {
                    ShapeKey sh;
                    sh.name = js.value("name", "key");
                    sh.value = js.value("value", 0.0f);
                    if (js.contains("delta"))
                        for (const auto& d : js["delta"]) sh.delta.push_back(vec3_from(d));
                    mesh.shapes.push_back(std::move(sh));
                }
            }
            if (jm.contains("corner_attr") && jm["corner_attr"].is_array()) {
                size_t tri_total = 0;
                for (const auto& f : mesh.faces)
                    if (f.v.size() >= 3) tri_total += f.v.size() - 2;
                if (jm["corner_attr"].size() == tri_total * 3) {
                    for (const auto& jc : jm["corner_attr"]) {
                        CornerAttr ca;
                        ca.n = vec3_from(jc["n"], {0, 1, 0});
                        if (jc.contains("uv") && jc["uv"].is_array() && jc["uv"].size() >= 2)
                            ca.uv = {jc["uv"][0].get<float>(), jc["uv"][1].get<float>()};
                        ca.has_uv = jc.value("has_uv", false);
                        ca.has_normal = jc.value("has_normal", true);
                        mesh.corner_attr.push_back(ca);
                    }
                }
            }
            // Modifier stack (v2.0 P9 slice 1). An entry that fails
            // validation is dropped, never silently repaired; a duplicate
            // name is dropped too, because find-by-name must stay unique.
            if (jm.contains("modifiers") && jm["modifiers"].is_array()) {
                for (const auto& jmod : jm["modifiers"]) {
                    Modifier mod;
                    std::string merr;
                    if (!modifier_from_json(jmod, mod, merr)) continue;
                    bool dupe = false;
                    for (const auto& have : mesh.modifiers)
                        if (have.name == mod.name) dupe = true;
                    if (!dupe) mesh.modifiers.push_back(std::move(mod));
                }
            }
            // UV seams (v2.0 P10 slice 1). An entry naming a vertex the
            // mesh does not have, or a degenerate edge, is dropped, never
            // silently repaired; a duplicate is dropped too.
            if (jm.contains("uv_seams") && jm["uv_seams"].is_array()) {
                for (const auto& je : jm["uv_seams"]) {
                    if (!je.is_array() || je.size() < 2) continue;
                    const uint32_t a = je[0].get<uint32_t>(), b = je[1].get<uint32_t>();
                    if (a >= mesh.positions.size() || b >= mesh.positions.size() || a == b)
                        continue;
                    const Edge e = make_edge(a, b);
                    bool dupe = false;
                    for (const Edge& have : mesh.uv_seams)
                        if (have == e) dupe = true;
                    if (!dupe) mesh.uv_seams.push_back(e);
                }
            }
            // Named attribute layers (v7 slice 7). A malformed or
            // duplicate entry is dropped, never silently repaired;
            // a size-stale layer is kept so the audit can measure it.
            if (jm.contains("attributes") && jm["attributes"].is_array()) {
                for (const auto& ja : jm["attributes"]) {
                    if (!ja.is_object()) continue;
                    MeshAttribute at;
                    at.name = ja.value("name", "");
                    at.domain = ja.value("domain", "");
                    at.components = ja.value("components", 0);
                    at.source = ja.value("source", "");
                    if (at.name.empty()) continue;
                    if (at.domain != "vertex" && at.domain != "face" &&
                        at.domain != "corner") continue;
                    if (at.components != 1 && at.components != 3) continue;
                    if (!ja.contains("values") || !ja["values"].is_array())
                        continue;
                    bool bad = false;
                    for (const auto& jv : ja["values"]) {
                        if (!jv.is_number()) { bad = true; break; }
                        at.values.push_back(jv.get<double>());
                    }
                    if (bad) continue;
                    bool dupe = false;
                    for (const auto& have : mesh.attributes)
                        if (have.name == at.name) dupe = true;
                    if (!dupe) mesh.attributes.push_back(std::move(at));
                }
            }
            mesh_ensure_faces(mesh);
            s.meshes.push_back(std::move(mesh));
        }
    }
    if (j.contains("solids") && j["solids"].is_array()) {
        for (const auto& js : j["solids"]) {
            Solid solid;
            solid.name = js.value("name", "Solid");
            if (js.contains("verts")) {
                for (const auto& p : js["verts"]) solid.verts.push_back(vec3_from(p));
            }
            if (js.contains("faces")) {
                for (const auto& jf : js["faces"]) {
                    SolidFace f;
                    if (jf.is_array()) f.v = jf.get<std::vector<uint32_t>>();
                    if (f.v.size() < 3) continue;
                    // Normal from the winding; a stored normal is never
                    // trusted over the geometry that produced it. The
                    // Newell normal over the whole polygon, not the
                    // first triangle: a polygon whose first three
                    // vertices are nearly collinear gets a noise normal
                    // from the first triangle, which solid_check then
                    // rightly rejects as disagreeing with the winding.
                    Vec3 n{0, 0, 0};
                    for (size_t i = 0; i < f.v.size(); ++i) {
                        const Vec3 a = solid.verts[f.v[i]];
                        const Vec3 b = solid.verts[f.v[(i + 1) % f.v.size()]];
                        n = n + cross(a, b);
                    }
                    if (length(n) < 1e-12f) {
                        const Vec3 a = solid.verts[f.v[0]];
                        const Vec3 b = solid.verts[f.v[1]];
                        const Vec3 c = solid.verts[f.v[2]];
                        f.normal = normalize(cross(b - a, c - a));
                    } else {
                        f.normal = normalize(n);
                    }
                    solid.faces.push_back(std::move(f));
                }
            }
            SolidStats sst;
            std::string serr;
            if (solid_check(solid, sst, serr)) s.solids.push_back(std::move(solid));
        }
    }
    // NURBS curves and surfaces (v2.0 P7 slice 2). An entry that
    // fails validation is dropped, never silently repaired; `closed`
    // is re-derived from the points.
    if (j.contains("curves") && j["curves"].is_array()) {
        for (const auto& jc : j["curves"]) {
            NurbsCurve c;
            c.name = jc.value("name", "Curve");
            c.degree = jc.value("degree", 0);
            if (jc.contains("points"))
                for (const auto& p : jc["points"]) c.points.push_back(vec3_from(p));
            if (jc.contains("knots")) c.knots = jc["knots"].get<std::vector<double>>();
            if (jc.contains("weights")) c.weights = jc["weights"].get<std::vector<double>>();
            std::string verr;
            if (c.points.size() >= 2)
                c.closed = length(c.points.front() - c.points.back()) <= 1e-9f;
            if (nurbs_validate_curve(c, verr)) s.curves.push_back(std::move(c));
        }
    }
    if (j.contains("surfaces") && j["surfaces"].is_array()) {
        for (const auto& js : j["surfaces"]) {
            NurbsSurface surf;
            surf.name = js.value("name", "Surface");
            surf.degree_u = js.value("degree_u", 0);
            surf.degree_v = js.value("degree_v", 0);
            if (js.contains("points"))
                for (const auto& jr : js["points"]) {
                    std::vector<Vec3> row;
                    if (jr.is_array())
                        for (const auto& p : jr) row.push_back(vec3_from(p));
                    surf.points.push_back(std::move(row));
                }
            if (js.contains("knots_u")) surf.knots_u = js["knots_u"].get<std::vector<double>>();
            if (js.contains("knots_v")) surf.knots_v = js["knots_v"].get<std::vector<double>>();
            if (js.contains("weights"))
                surf.weights = js["weights"].get<std::vector<std::vector<double>>>();
            std::string verr;
            if (nurbs_validate_surface(surf, verr)) s.surfaces.push_back(std::move(surf));
        }
    }
    // 2D sketches (v2.0 P7 slice 4). An entry whose geometry or
    // constraints fail validation is dropped as a whole, never
    // silently repaired; the stored solve report is informational
    // and is kept verbatim.
    if (j.contains("sketches") && j["sketches"].is_array()) {
        for (const auto& jsk : j["sketches"]) {
            Sketch sk;
            sk.name = jsk.value("name", "Sketch");
            bool ok = true;
            if (jsk.contains("geoms")) {
                for (const auto& jg : jsk["geoms"]) {
                    SketchGeom g;
                    const std::string kind = jg.value("kind", "");
                    if (kind == "point") g.kind = SketchGeomKind::Point;
                    else if (kind == "line") g.kind = SketchGeomKind::Line;
                    else if (kind == "circle") g.kind = SketchGeomKind::Circle;
                    else if (kind == "arc") g.kind = SketchGeomKind::Arc;
                    else { ok = false; break; }
                    if (jg.contains("params")) g.p = jg["params"].get<std::vector<double>>();
                    std::string verr;
                    if (!sketch_validate_geom(g, verr)) { ok = false; break; }
                    sk.geoms.push_back(std::move(g));
                }
            }
            auto parse_ref = [](const nlohmann::json& jr) {
                SketchRef ref;
                if (jr.is_array() && !jr.empty() && jr[0].is_number_integer())
                    ref.geom = jr[0].get<int>();
                if (jr.is_array() && jr.size() >= 2 && jr[1].is_string())
                    ref.part = jr[1].get<std::string>();
                return ref;
            };
            if (ok && jsk.contains("constraints")) {
                for (const auto& jc : jsk["constraints"]) {
                    SketchConstraint c;
                    const std::string type = jc.value("type", "");
                    if (type == "coincident") c.kind = SketchConstraintKind::Coincident;
                    else if (type == "horizontal") c.kind = SketchConstraintKind::Horizontal;
                    else if (type == "vertical") c.kind = SketchConstraintKind::Vertical;
                    else if (type == "parallel") c.kind = SketchConstraintKind::Parallel;
                    else if (type == "perpendicular") c.kind = SketchConstraintKind::Perpendicular;
                    else if (type == "equal") c.kind = SketchConstraintKind::Equal;
                    else if (type == "distance") c.kind = SketchConstraintKind::Distance;
                    else if (type == "fixed") c.kind = SketchConstraintKind::Fixed;
                    else { ok = false; break; }
                    if (jc.contains("a")) c.a = parse_ref(jc["a"]);
                    if (jc.contains("b")) c.b = parse_ref(jc["b"]);
                    c.value = jc.value("value", 0.0);
                    if (jc.contains("at") && jc["at"].is_array() && jc["at"].size() >= 2) {
                        c.at.x = jc["at"][0].get<double>();
                        c.at.y = jc["at"][1].get<double>();
                    }
                    std::string verr;
                    if (!sketch_validate_constraint(sk, c, verr)) { ok = false; break; }
                    sk.constraints.push_back(std::move(c));
                }
            }
            if (!ok) continue;
            sk.status = jsk.value("status", "");
            sk.max_residual = jsk.value("max_residual", 0.0);
            sk.dof = jsk.value("dof", -1);
            if (jsk.contains("free_vars")) sk.free_vars = jsk["free_vars"].get<std::vector<std::string>>();
            sk.worst_constraint = jsk.value("worst_constraint", "");
            sk.solve_iterations = jsk.value("solve_iterations", 0);
            s.sketches.push_back(std::move(sk));
        }
    }
    // Metaball sets and cloud volumes (v4.0 P8). An entry that
    // fails validation is dropped, never silently repaired. Field
    // reads are type-checked: a malformed entry drops instead of
    // throwing out of the load.
    auto json_str = [](const nlohmann::json& o, const char* k,
                       const std::string& d) {
        return o.contains(k) && o[k].is_string() ? o[k].get<std::string>() : d;
    };
    auto json_num = [](const nlohmann::json& o, const char* k, double d) {
        return o.contains(k) && o[k].is_number() ? o[k].get<double>() : d;
    };
    if (j.contains("metaballs") && j["metaballs"].is_array()) {
        for (const auto& jm : j["metaballs"]) {
            if (!jm.is_object()) continue;
            MetaballSet set;
            set.name = json_str(jm, "name", "");
            set.threshold = float(json_num(jm, "threshold", 0.5));
            if (jm.contains("balls") && jm["balls"].is_array()) {
                for (const auto& jb : jm["balls"]) {
                    if (!jb.is_object()) continue;
                    Metaball b;
                    if (jb.contains("center")) b.center = vec3_from(jb["center"]);
                    b.radius = float(json_num(jb, "radius", 1.0));
                    b.strength = float(json_num(jb, "strength", 1.0));
                    set.balls.push_back(b);
                }
            }
            std::string verr;
            if (metaball_validate(set, verr))
                s.metaballs.push_back(std::move(set));
        }
    }
    if (j.contains("clouds") && j["clouds"].is_array()) {
        for (const auto& jc : j["clouds"]) {
            if (!jc.is_object()) continue;
            CloudVolume c;
            c.name = json_str(jc, "name", "");
            if (jc.contains("center")) c.center = vec3_from(jc["center"]);
            if (jc.contains("size")) c.size = vec3_from(jc["size"], c.size);
            c.density = float(json_num(jc, "density", 1.0));
            if (jc.contains("albedo")) c.albedo = vec3_from(jc["albedo"], c.albedo);
            c.g = float(json_num(jc, "g", 0.0));
            c.noise = float(json_num(jc, "noise", 1.0));
            c.coverage = float(json_num(jc, "coverage", 0.0));
            c.frequency = float(json_num(jc, "frequency", 1.0));
            c.octaves = int(json_num(jc, "octaves", 4));
            c.seed = int(json_num(jc, "seed", 1));
            c.falloff = float(json_num(jc, "falloff", 0.25));
            std::string verr;
            if (cloud_validate(c, verr)) s.clouds.push_back(std::move(c));
        }
    }
    graphs_from_json(j.contains("graphs") ? j["graphs"] : nlohmann::json::array(),
                       s.graphs);
    // Read clips back. Without this a replay of a journal that contained a clip
    // produced a static scene.
    if (j.contains("clips") && j["clips"].is_array()) {
        s.clips.clear();
        for (const auto& jc : j["clips"]) {
            Clip c;
            c.name = jc.value("name", "Clip");
            c.fps = jc.value("fps", 24.0f);
            if (!(c.fps > 0.0f)) c.fps = 24.0f;
            if (jc.contains("tracks") && jc["tracks"].is_array()) {
                for (const auto& jt : jc["tracks"]) {
                    Track t;
                    t.node = jt.value("node", "");
                    t.channel = static_cast<Channel>(jt.value("channel", 0));
                    if (jt.contains("keys") && jt["keys"].is_array()) {
                        for (const auto& jk : jt["keys"]) {
                            Keyframe k;
                            k.frame = jk.value("frame", 1);
                            if (jk.contains("value")) k.value = vec3_from(jk["value"]);
                            k.interp = static_cast<Interp>(jk.value("interp", 1));
                            const int ease_i = jk.value("ease", 0);
                            k.ease = ease_i >= 0 && ease_i <= 27
                                         ? static_cast<Ease>(ease_i)
                                         : Ease::None;
                            if (jk.contains("in_tan")) k.in_tan = vec3_from(jk["in_tan"]);
                            if (jk.contains("out_tan")) k.out_tan = vec3_from(jk["out_tan"]);
                            if (jk.contains("weights") && jk["weights"].is_array())
                                for (const auto& w : jk["weights"])
                                    if (w.is_number())
                                        k.weights.push_back(w.get<float>());
                            t.keys.push_back(k);
                        }
                    }
                    if (!t.node.empty() && !t.keys.empty()) c.tracks.push_back(std::move(t));
                }
            }
            c.sort_keys();
            s.clips.push_back(std::move(c));
        }
        s.active_clip = j.value("active_clip", s.clips.empty() ? -1 : 0);
        if (s.active_clip >= static_cast<int>(s.clips.size())) {
            s.active_clip = s.clips.empty() ? -1 : 0;
        }
    }
    // Drivers and NLA strips (v4.0 P6). Entries with out-of-range
    // channel/axis or a non-positive repeat are dropped on load,
    // never silently repaired; a missing node/clip name is kept and
    // skipped at evaluation (it may resolve after an import).
    if (j.contains("drivers") && j["drivers"].is_array()) {
        s.drivers.clear();
        for (const auto& jd : j["drivers"]) {
            Driver d;
            d.name = jd.value("name", "");
            d.source_node = jd.value("source_node", "");
            d.target_node = jd.value("target_node", "");
            const int sc = jd.value("source_channel", 0);
            const int tc = jd.value("target_channel", 0);
            d.source_axis = jd.value("source_axis", 0);
            d.target_axis = jd.value("target_axis", 0);
            if (d.name.empty() || d.source_node.empty() || d.target_node.empty() ||
                sc < 0 || sc > 2 || tc < 0 || tc > 2 || d.source_axis < 0 ||
                d.source_axis > 2 || d.target_axis < 0 || d.target_axis > 2)
                continue;
            d.source_channel = static_cast<Channel>(sc);
            d.target_channel = static_cast<Channel>(tc);
            d.mode = jd.value("mode", "linear");
            d.scale = jd.value("scale", 1.0);
            d.offset = jd.value("offset", 0.0);
            d.clamp = jd.value("clamp", false);
            d.min_value = jd.value("min_value", 0.0);
            d.max_value = jd.value("max_value", 0.0);
            d.enabled = jd.value("enabled", true);
            s.drivers.push_back(std::move(d));
        }
    }
    if (j.contains("nla_strips") && j["nla_strips"].is_array()) {
        s.nla_strips.clear();
        for (const auto& js : j["nla_strips"]) {
            NlaStrip st;
            st.name = js.value("name", "");
            st.clip = js.value("clip", "");
            st.start = js.value("start", 1);
            st.repeat = js.value("repeat", 1.0);
            st.weight = js.value("weight", 1.0);
            st.fade_in = js.value("fade_in", 0);
            st.fade_out = js.value("fade_out", 0);
            st.additive = js.value("additive", false);
            st.enabled = js.value("enabled", true);
            if (st.name.empty() || st.clip.empty() || !(st.repeat > 0.0) ||
                st.weight < 0.0 || st.weight > 1.0 || st.fade_in < 0 ||
                st.fade_out < 0)
                continue;
            s.nla_strips.push_back(std::move(st));
        }
    }
    if (j.contains("constraints") && j["constraints"].is_array()) {
        s.constraints.clear();
        for (const auto& jc : j["constraints"]) {
            Constraint c;
            c.name = jc.value("name", "");
            const std::string t = jc.value("type", "parent");
            c.type = t == "point"  ? ConstraintType::Point
                     : t == "orient" ? ConstraintType::Orient
                     : t == "aim"    ? ConstraintType::Aim
                                     : ConstraintType::Parent;
            c.target = jc.value("target", "");
            c.source = jc.value("source", "");
            c.weight = jc.value("weight", 1.0f);
            if (!c.target.empty() && !c.source.empty()) s.constraints.push_back(c);
        }
    }
    // Intent compilation state (v3.0 P13 slice 1). Old saves have no
    // key; the default empty state stands.
    if (j.contains("intent") && j["intent"].is_object())
        intent_state_from_json(j["intent"], s.intent);
    // Provenance state (v3.0 P13 slice 3, Family C). Same rule;
    // an entry that fails validation is dropped by the loader.
    if (j.contains("provenance") && j["provenance"].is_object())
        provenance_from_json(j["provenance"], s.provenance);
    // Agent-protocol state (v3.0 P13 slice 4, Family D). Same rule.
    if (j.contains("protocol") && j["protocol"].is_object())
        protocol_from_json(j["protocol"], s.protocol);
    // Generation state (v3.0 P13 slice 5, Family E). Same rule.
    if (j.contains("gen") && j["gen"].is_object())
        gen_state_from_json(j["gen"], s.gen);
    // mem20 substrate state (v3.0 P13 slice 10, Family J). Same rule.
    if (j.contains("mem") && j["mem"].is_object())
        mem_state_from_json(j["mem"], s.mem);
    // MSPaint-floor state (v3.0 P13 slice 11, Family K). Same rule.
    if (j.contains("ux") && j["ux"].is_object())
        ux_state_from_json(j["ux"], s.ux);
    // Generative-pipeline state (v3.0 P13 slice 12, Family L). Same rule.
    if (j.contains("genpipe") && j["genpipe"].is_object())
        genpipe_state_from_json(j["genpipe"], s.genpipe);
    // Factory state (v3.0 P17 slice 1). Same rule.
    if (j.contains("factory") && j["factory"].is_object())
        factory_state_from_json(j["factory"], s.factory);
    // Sequencer + motion tracking (v4.0 P14). Same rule.
    if (j.contains("seq") && j["seq"].is_object())
        seq_state_from_json(j["seq"], s.seq);
    // FreeCAD tail (v4.0 P15). Same rule.
    if (j.contains("p15") && j["p15"].is_object())
        p15_state_from_json(j["p15"], s.p15);
    // Collaborative modelling (beyond v3.0). Same rule.
    if (j.contains("collab") && j["collab"].is_object())
        collab_from_json(j["collab"], s.collab);
    // Asset marketplace (beyond v3.0). Same rule.
    if (j.contains("market") && j["market"].is_object())
        market_from_json(j["market"], s.market);
    // Reference library (v5 slice 2). Same rule.
    if (j.contains("reflib") && j["reflib"].is_object())
        reflib_from_json(j["reflib"], s.reflib);
    // Surface detail fields (v5 slice 7). Same rule.
    if (j.contains("detail_fields") && j["detail_fields"].is_array())
        detail_fields_from_json(j["detail_fields"], s.detail_fields);
    // Declared intents (v5 slice 8). Same rule.
    if (j.contains("declared_intents") && j["declared_intents"].is_array())
        declared_intents_from_json(j["declared_intents"],
                                   s.declared_intents);
    // Groom fields (v5 slice 14). Same rule.
    if (j.contains("groom_fields") && j["groom_fields"].is_array())
        groom_fields_from_json(j["groom_fields"], s.groom_fields);
    // Cloth bodies (v5 slice 15). Same rule.
    if (j.contains("cloth_bodies") && j["cloth_bodies"].is_array())
        cloth_bodies_from_json(j["cloth_bodies"], s.cloth_bodies);
    // Declared audio tracks (v6 slice 3). Same rule.
    if (j.contains("audio_tracks") && j["audio_tracks"].is_array())
        audio_tracks_from_json(j["audio_tracks"], s.audio_tracks);
    // Declared destruction bodies (v6 slice 4). Same rule.
    if (j.contains("destruction_bodies") &&
        j["destruction_bodies"].is_array())
        destruction_bodies_from_json(j["destruction_bodies"],
                                     s.destruction_bodies);
    // Declared vegetation (v6 slice 5). Same rule.
    if (j.contains("vegetation_plants") &&
        j["vegetation_plants"].is_array())
        vegetation_plants_from_json(j["vegetation_plants"],
                                    s.vegetation_plants);
    // Declared buildings (v6 slice 6). Same rule.
    if (j.contains("architecture_buildings") &&
        j["architecture_buildings"].is_array())
        architecture_buildings_from_json(j["architecture_buildings"],
                                         s.architecture_buildings);
    // Declared water bodies (v6 slice 7). Same rule.
    if (j.contains("water_bodies") && j["water_bodies"].is_array())
        water_bodies_from_json(j["water_bodies"], s.water_bodies);
    if (j.contains("sim_caches"))
        sim_caches_from_json(j["sim_caches"], s.sim_caches);
    // Crew collaboration (v6 slice 8). Same rule.
    if (j.contains("teamwork") && j["teamwork"].is_object())
        teamwork_from_json(j["teamwork"], s.teamwork);
    // Quality capstone (v6 slice 9). Same rule.
    if (j.contains("capstone") && j["capstone"].is_object())
        capstone_from_json(j["capstone"], s.capstone);
    // Delivery & accessibility (v6 slice 10). Same rule.
    if (j.contains("delivery") && j["delivery"].is_object())
        delivery_from_json(j["delivery"], s.delivery);
    // Material shader graphs (v4.0 P5). Same rule.
    if (j.contains("shaders") && j["shaders"].is_array())
        shaders_from_json(j["shaders"], s.shaders);
    if (j.contains("nodes")) {
        for (const auto& jn : j["nodes"]) {
            Node n;
            n.id = jn.value("id", 0u);
            n.name = jn.value("name", "Object");
            std::string t = jn.value("type", "empty");
            if (t == "mesh") n.type = NodeType::Mesh;
            else if (t == "camera") n.type = NodeType::Camera;
            else if (t == "light") n.type = NodeType::Light;
            else if (t == "bone") n.type = NodeType::Bone;
            else n.type = NodeType::Empty;
            n.translation = vec3_from(jn["translation"]);
            n.rotation_deg = vec3_from(jn["rotation_deg"]);
            n.scale = vec3_from(jn["scale"], {1, 1, 1});
            n.parent = jn.value("parent", -1);
            n.mesh = jn.value("mesh", -1);
            n.material = jn.value("material", -1);
            n.fov_deg = jn.value("fov_deg", 50.0f);
            const std::string lt = jn.value("light", "sun");
            n.light = lt == "point" ? LightType::Point
                      : lt == "spot" ? LightType::Spot
                                     : LightType::Sun;
            n.light_color = vec3_from(jn["light_color"], n.light_color);
            n.light_intensity = jn.value("light_intensity", 1.0f);
            n.light_range = jn.value("light_range", 0.0f);
            n.light_angle_deg = jn.value("light_angle_deg", 60.0f);
            n.pose_rot = vec3_from(jn.contains("pose_rot") ? jn["pose_rot"] : nlohmann::json{}, {});
            n.pose_loc = vec3_from(jn.contains("pose_loc") ? jn["pose_loc"] : nlohmann::json{}, {});
            n.bone_length = jn.value("bone_length", 0.2f);
            s.nodes.push_back(n);
        }
    }
    return true;
}

}  // namespace kiln
