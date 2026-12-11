#include "gltf.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <set>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace kiln {
namespace {

struct ObjIndex {
    int v = 0;
    int vt = 0;
    int vn = 0;
    bool operator==(const ObjIndex& o) const { return v == o.v && vt == o.vt && vn == o.vn; }
};

bool parse_face_token(const std::string& tok, ObjIndex& out) {
    int parts[3] = {0, 0, 0};
    int field = 0;
    size_t i = 0;
    while (i <= tok.size() && field < 3) {
        size_t start = i;
        while (i < tok.size() && tok[i] != '/') ++i;
        if (i > start) {
            std::string num = tok.substr(start, i - start);
            char* endp = nullptr;
            long val = std::strtol(num.c_str(), &endp, 10);
            if (endp == num.c_str()) return false;
            parts[field] = static_cast<int>(val);
        }
        ++field;
        if (i < tok.size() && tok[i] == '/') ++i;
        else break;
    }
    out.v = parts[0];
    out.vt = parts[1];
    out.vn = parts[2];
    return out.v != 0;
}

int resolve(int raw, size_t count) {
    if (raw > 0) return raw - 1;
    if (raw < 0) return static_cast<int>(count) + raw;
    return -1;
}

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::string sanitize_file_name(const std::string& s) {
    std::string out;
    for (char c : s) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
        out.push_back(ok ? c : '_');
    }
    if (out.empty()) out = "texture";
    return out;
}

int quant6(float x) { return static_cast<int>(std::lround(x * 1000000.0f)); }

}  // namespace

bool import_obj(Scene& scene, const std::string& path, std::string& err) {
    ObjImportNotes notes;
    return import_obj(scene, path, err, notes);
}

bool import_obj(Scene& scene, const std::string& path, std::string& err,
                ObjImportNotes& notes) {
    notes = ObjImportNotes{};
    std::ifstream f(path);
    if (!f) {
        err = "cannot read " + path;
        return false;
    }

    std::vector<Vec3> positions;
    std::vector<Vec3> normals;
    std::vector<Vec2> uvs;
    struct RawFace {
        std::vector<ObjIndex> idx;
        std::string object;
    };
    std::vector<RawFace> faces;
    std::string current_object;
    std::string line;
    size_t line_no = 0;
    bool saw_normal = false;
    bool saw_uv = false;

    while (std::getline(f, line)) {
        ++line_no;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::istringstream is(line);
        std::string tag;
        is >> tag;
        if (tag == "v") {
            float x = 0, y = 0, z = 0, w = 1;
            if (!(is >> x >> y >> z)) {
                err = path + ":" + std::to_string(line_no) + ": malformed vertex";
                return false;
            }
            is >> w;
            if (w != 0.0f && std::isfinite(w) && std::abs(w - 1.0f) > 1e-6f) {
                x /= w;
                y /= w;
                z /= w;
            }
            positions.push_back({x, y, z});
        } else if (tag == "vn") {
            float x = 0, y = 0, z = 0;
            if (is >> x >> y >> z) {
                normals.push_back(normalize(Vec3{x, y, z}));
                saw_normal = true;
            }
        } else if (tag == "vt") {
            float u = 0, v = 0;
            if (is >> u >> v) {
                uvs.push_back(Vec2{u, v});
                saw_uv = true;
            }
        } else if (tag == "f") {
            std::vector<ObjIndex> poly;
            std::string tok;
            while (is >> tok) {
                ObjIndex oi;
                if (!parse_face_token(tok, oi)) {
                    err = path + ":" + std::to_string(line_no) + ": malformed face index '" + tok + "'";
                    return false;
                }
                poly.push_back(oi);
            }
            if (poly.size() >= 3) faces.push_back(RawFace{std::move(poly), current_object});
        } else if (tag == "o" || tag == "g") {
            std::string rest;
            std::getline(is, rest);
            current_object = trim(rest);
        }
    }

    if (positions.empty() || faces.empty()) {
        err = path + " has no faces";
        return false;
    }

    struct Group {
        std::string name;
        std::vector<std::vector<uint32_t>> faces;
        /// Three corner attributes per triangulated face, in the same fan
        /// order as the faces above, so mesh_sync_render reads the UVs and
        /// normals the file actually carried instead of recomputing them.
        std::vector<CornerAttr> corners;
    };
    std::vector<Group> groups;
    size_t cur = 0;
    for (size_t i = 0; i < faces.size(); ++i) {
        const std::string& want = faces[i].object.empty() ? std::string("mesh") : faces[i].object;
        if (groups.empty() || groups.back().name != want) {
            groups.push_back(Group{want, {}});
            cur = groups.size() - 1;
        }
        std::vector<uint32_t> tri;
        const std::vector<ObjIndex>& poly = faces[i].idx;
        for (size_t k = 1; k + 1 < poly.size(); ++k) {
            int a = resolve(poly[0].v, positions.size());
            int b = resolve(poly[k].v, positions.size());
            int c = resolve(poly[k + 1].v, positions.size());
            if (a < 0 || b < 0 || c < 0 || a >= static_cast<int>(positions.size()) ||
                b >= static_cast<int>(positions.size()) || c >= static_cast<int>(positions.size())) {
                err = path + ": face references vertex " +
                      std::to_string(std::max(poly[0].v, std::max(poly[k].v, poly[k + 1].v))) +
                      " but only " + std::to_string(positions.size()) + " vertices exist";
                return false;
            }
            tri.push_back(static_cast<uint32_t>(a));
            tri.push_back(static_cast<uint32_t>(b));
            tri.push_back(static_cast<uint32_t>(c));
        }
        if (tri.empty()) continue;
        for (size_t t = 0; t + 2 < tri.size(); t += 3) {
            const uint32_t tv[3] = {tri[t], tri[t + 1], tri[t + 2]};
            groups[cur].faces.push_back({tv[0], tv[1], tv[2]});
            // Face normal for corners the file left without one, so a corner
            // attribute never carries the (0,1,0) default in place of a real
            // normal.
            Vec3 fn{0, 1, 0};
            {
                const Vec3& pa = positions[tv[0]];
                const Vec3& pb = positions[tv[1]];
                const Vec3& pc = positions[tv[2]];
                const Vec3 e1{pb.x - pa.x, pb.y - pa.y, pb.z - pa.z};
                const Vec3 e2{pc.x - pa.x, pc.y - pa.y, pc.z - pa.z};
                fn = normalize(Vec3{e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z,
                                    e1.x * e2.y - e1.y * e2.x});
            }
            const ObjIndex src[3] = {faces[i].idx[0], faces[i].idx[t / 3 + 1],
                                     faces[i].idx[t / 3 + 2]};
            for (const ObjIndex& oi : src) {
                CornerAttr ca;
                ca.n = fn;
                const int vt = resolve(oi.vt, uvs.size());
                if (vt >= 0 && vt < static_cast<int>(uvs.size())) {
                    ca.uv = uvs[static_cast<size_t>(vt)];
                    ca.has_uv = true;
                }
                const int vn = resolve(oi.vn, normals.size());
                if (vn >= 0 && vn < static_cast<int>(normals.size())) ca.n = normals[static_cast<size_t>(vn)];
                groups[cur].corners.push_back(ca);
            }
        }
    }
    if (groups.empty() || groups[0].faces.empty()) {
        err = path + " has no usable faces";
        return false;
    }

    Material mat;
    mat.name = current_object.empty() ? "Material" : current_object;
    int mat_index = static_cast<int>(scene.materials.size());
    scene.materials.push_back(mat);

    int added = 0;
    for (const Group& g : groups) {
        if (g.faces.empty()) continue;
        Mesh mesh;
        mesh.name = g.name;
        mesh.faces.reserve(g.faces.size());
        for (const auto& t : g.faces) mesh.faces.push_back(Face{t});
        if (g.corners.size() == g.faces.size() * 3) mesh.corner_attr = g.corners;
        mesh.smooth = saw_normal;
        std::set<uint32_t> used;
        for (const auto& t : g.faces)
            for (uint32_t v : t) used.insert(v);
        for (uint32_t v : used) mesh.positions.push_back(positions[v]);
        std::vector<uint32_t> remap(positions.size(), 0);
        {
            uint32_t next = 0;
            for (uint32_t v : used) remap[v] = next++;
        }
        for (auto& fc : mesh.faces)
            for (uint32_t& v : fc.v) v = remap[v];
        mesh_sync_render(mesh);
        Node node;
        node.name = scene.unique_name(g.name);
        node.type = NodeType::Mesh;
        node.mesh = static_cast<int>(scene.meshes.size());
        node.material = mat_index;
        scene.meshes.push_back(std::move(mesh));
        scene.add_node(node);
        added++;
    }
    if (added == 0) {
        err = path + " produced no meshes";
        return false;
    }
    notes.had_uvs = saw_uv;
    notes.had_normals = saw_normal;
    notes.meshes = static_cast<size_t>(added);
    notes.faces = 0;
    notes.vertices = 0;
    for (const Group& g : groups) {
        if (g.faces.empty()) continue;
        notes.faces += g.faces.size();
        std::set<uint32_t> used;
        for (const auto& t : g.faces)
            for (uint32_t v : t) used.insert(v);
        notes.vertices += used.size();
    }
    return true;
}

bool export_obj(const Scene& scene_in, const std::string& path, std::string& err) {
    // Evaluated modifier stacks (v4.5), as in the GLB exporter.
    Scene eval_scene;
    ExportModifierReport mod_report;
    if (!scene_evaluated_for_export(scene_in, eval_scene, mod_report, err))
        return false;
    const Scene& scene = eval_scene;
    // The .mtl lives next to the .obj and the texture images live next to
    // both, referenced by basename, so the three files move as a set.
    std::string dir;
    std::string base_name = path;
    {
        const size_t slash = path.find_last_of('/');
        if (slash != std::string::npos) {
            dir = path.substr(0, slash + 1);
            base_name = path.substr(slash + 1);
        }
        const size_t dot = base_name.find_last_of('.');
        if (dot != std::string::npos) base_name = base_name.substr(0, dot);
    }
    const std::string mtl_name = base_name + ".mtl";

    // Materials used, in first-use order, and the image file each referenced
    // texture is written to. Texture bytes are written as-is, so an imported
    // PNG stays the same PNG in the OBJ set.
    std::vector<int> used_materials;
    std::map<int, std::string> texture_files;
    auto use_material = [&](int mi) {
        if (mi < 0 || mi >= static_cast<int>(scene.materials.size())) return;
        if (std::find(used_materials.begin(), used_materials.end(), mi) ==
            used_materials.end())
            used_materials.push_back(mi);
    };
    auto texture_file = [&](int ti) -> std::string {
        if (ti < 0 || ti >= static_cast<int>(scene.textures.size())) return {};
        auto it = texture_files.find(ti);
        if (it != texture_files.end()) return it->second;
        const Texture& tex = scene.textures[static_cast<size_t>(ti)];
        const std::string ext = tex.mime_type == "image/jpeg" ? ".jpg" : ".png";
        std::string name = sanitize_file_name(tex.name) + ext;
        std::set<std::string> taken;
        for (const auto& kv : texture_files) taken.insert(kv.second);
        if (taken.count(name) != 0) {
            for (int k = 2;; ++k) {
                std::string cand = sanitize_file_name(tex.name) + "_" + std::to_string(k) + ext;
                if (taken.count(cand) == 0) {
                    name = cand;
                    break;
                }
            }
        }
        texture_files[ti] = name;
        return name;
    };
    for (const Node& n : scene.nodes) {
        if (n.type != NodeType::Mesh || n.mesh < 0 ||
            n.mesh >= static_cast<int>(scene.meshes.size()))
            continue;
        use_material(n.material);
    }
    for (int mi : used_materials) {
        const Material& mat = scene.materials[static_cast<size_t>(mi)];
        texture_file(mat.tex_base_color);
        texture_file(mat.tex_metallic_roughness);
        texture_file(mat.tex_normal);
        texture_file(mat.tex_occlusion);
        texture_file(mat.tex_emissive);
    }
    for (const auto& kv : texture_files) {
        const Texture& tex = scene.textures[static_cast<size_t>(kv.first)];
        std::ofstream tf(dir + kv.second, std::ios::binary);
        if (!tf) {
            err = "cannot write texture file " + dir + kv.second;
            return false;
        }
        tf.write(reinterpret_cast<const char*>(tex.bytes.data()),
                 static_cast<std::streamsize>(tex.bytes.size()));
        if (!tf) {
            err = "write failed for texture file " + dir + kv.second;
            return false;
        }
    }

    std::ofstream f(path);
    if (!f) {
        err = "cannot write " + path;
        return false;
    }
    f << "# exported by kiln\n";
    if (!used_materials.empty()) f << "mtllib " << mtl_name << "\n";
    int v_base = 0, vt_base = 0, vn_base = 0;
    size_t written = 0;
    for (const Node& n : scene.nodes) {
        if (n.type != NodeType::Mesh || n.mesh < 0 || n.mesh >= static_cast<int>(scene.meshes.size()))
            continue;
        const Mesh& m = scene.meshes[static_cast<size_t>(n.mesh)];
        if (m.positions.empty() || m.faces.empty()) continue;
        // Per-corner UVs and normals, in the same triangulated fan order
        // mesh_sync_render uses. Corner attributes are three per triangle;
        // when a mesh has none, the face normal stands in for the normal and
        // the mesh simply has no UVs. v indices stay position indices, so a
        // round trip through import_obj keeps the position count.
        size_t tri_total = 0;
        for (const Face& fc : m.faces)
            if (fc.v.size() >= 3) tri_total += fc.v.size() - 2;
        const bool corners_ok = m.corner_attr.size() == tri_total * 3;
        struct Corner {
            int v = 0, vt = 0, vn = 0;
        };
        std::vector<Vec2> uvs;
        std::vector<Vec3> normals;
        std::map<std::pair<int, int>, int> uv_index;
        std::map<std::tuple<int, int, int>, int> normal_index;
        std::vector<std::vector<Corner>> tris;
        bool mesh_has_uv = false;
        size_t corner = 0;
        for (size_t fi = 0; fi < m.faces.size(); ++fi) {
            const Face& fc = m.faces[fi];
            if (fc.v.size() < 3) continue;
            const Vec3 fn = face_normal(m, static_cast<int>(fi));
            for (size_t k = 1; k + 1 < fc.v.size(); ++k) {
                const uint32_t tri_v[3] = {fc.v[0], fc.v[k], fc.v[k + 1]};
                std::vector<Corner> tri;
                for (uint32_t vi : tri_v) {
                    Vec2 uv{0, 0};
                    Vec3 normal = fn;
                    bool has_uv = false;
                    if (corners_ok && corner < m.corner_attr.size()) {
                        const CornerAttr& ca = m.corner_attr[corner];
                        uv = ca.uv;
                        normal = ca.n;
                        has_uv = ca.has_uv;
                    }
                    ++corner;
                    if (has_uv) mesh_has_uv = true;
                    // Every corner gets a vt index even when this corner has
                    // no UV of its own (it maps to (0,0)): the vt lines are
                    // only written when the mesh has real UVs, and a 0 index
                    // in a v/vt/vn face would be invalid OBJ.
                    int vt = 0;
                    {
                        const auto key = std::make_pair(quant6(uv.x), quant6(uv.y));
                        auto it = uv_index.find(key);
                        if (it == uv_index.end()) {
                            vt = static_cast<int>(uvs.size()) + 1;
                            uv_index[key] = vt;
                            uvs.push_back(uv);
                        } else {
                            vt = it->second;
                        }
                    }
                    const auto nkey = std::make_tuple(quant6(normal.x), quant6(normal.y),
                                                      quant6(normal.z));
                    auto nit = normal_index.find(nkey);
                    int vn = 0;
                    if (nit == normal_index.end()) {
                        vn = static_cast<int>(normals.size()) + 1;
                        normal_index[nkey] = vn;
                        normals.push_back(normal);
                    } else {
                        vn = nit->second;
                    }
                    tri.push_back(Corner{static_cast<int>(vi) + 1, vt, vn});
                }
                tris.push_back(std::move(tri));
            }
        }
        f << "o " << n.name << "\n";
        if (n.material >= 0 && n.material < static_cast<int>(scene.materials.size()))
            f << "usemtl " << scene.materials[static_cast<size_t>(n.material)].name << "\n";
        for (const Vec3& p : m.positions)
            f << "v " << p.x << " " << p.y << " " << p.z << "\n";
        if (mesh_has_uv) {
            for (const Vec2& uv : uvs) f << "vt " << uv.x << " " << uv.y << "\n";
        }
        for (const Vec3& nrm : normals)
            f << "vn " << nrm.x << " " << nrm.y << " " << nrm.z << "\n";
        for (const auto& tri : tris) {
            f << "f";
            for (const Corner& c : tri) {
                if (mesh_has_uv) {
                    f << " " << (v_base + c.v) << "/" << (vt_base + c.vt) << "/"
                      << (vn_base + c.vn);
                } else {
                    f << " " << (v_base + c.v) << "//" << (vn_base + c.vn);
                }
            }
            f << "\n";
        }
        v_base += static_cast<int>(m.positions.size());
        vt_base += static_cast<int>(uvs.size());
        vn_base += static_cast<int>(normals.size());
        written++;
    }
    if (written == 0) {
        err = "scene has no meshes to write";
        return false;
    }
    f.flush();
    if (!f) {
        err = "write failed for " + path;
        return false;
    }
    if (!used_materials.empty()) {
        std::ofstream mf(dir + mtl_name);
        if (!mf) {
            err = "cannot write " + dir + mtl_name;
            return false;
        }
        mf << "# exported by kiln\n";
        for (int mi : used_materials) {
            const Material& mat = scene.materials[static_cast<size_t>(mi)];
            mf << "newmtl " << mat.name << "\n";
            mf << "Ka 0 0 0\n";
            // MTL Kd is sRGB by convention (Blender reads it as sRGB).
            // A linear-stored albedo (imported from glTF/FBX) is converted
            // back on the way out; an sRGB-stored one is written as-is.
            // Writing a linear value raw would make the OBJ look darker
            // than the same material in the GLB — the same double
            // conversion the per-material colour-space tracking exists
            // to stop.
            const Vec3 kd = mat.albedo_space == ColorSpace::Linear
                                ? linear_to_srgb(mat.albedo)
                                : mat.albedo;
            mf << "Kd " << kd.x << " " << kd.y << " " << kd.z << "\n";
            mf << "Ks " << mat.metallic << " " << mat.metallic << " " << mat.metallic << "\n";
            const float ns = std::max(0.0f, std::min(1000.0f, (1.0f - mat.roughness) * 1000.0f));
            mf << "Ns " << ns << "\n";
            mf << "d 1\n";
            mf << "illum 2\n";
            if (!texture_file(mat.tex_base_color).empty())
                mf << "map_Kd " << texture_file(mat.tex_base_color) << "\n";
            if (!texture_file(mat.tex_normal).empty()) {
                mf << "map_Bump " << texture_file(mat.tex_normal) << "\n";
                mf << "bump " << texture_file(mat.tex_normal) << "\n";
            }
            if (!texture_file(mat.tex_emissive).empty())
                mf << "map_Ke " << texture_file(mat.tex_emissive) << "\n";
            if (!texture_file(mat.tex_occlusion).empty())
                mf << "map_Ka " << texture_file(mat.tex_occlusion) << "\n";
            // MTL has no metallic-roughness map: record the file rather than
            // pretending map_Ks means the same thing.
            if (!texture_file(mat.tex_metallic_roughness).empty())
                mf << "# metallic_roughness texture (no MTL equivalent): "
                   << texture_file(mat.tex_metallic_roughness) << "\n";
        }
        mf.flush();
        if (!mf) {
            err = "write failed for " + dir + mtl_name;
            return false;
        }
    }
    return true;
}

}  // namespace kiln
