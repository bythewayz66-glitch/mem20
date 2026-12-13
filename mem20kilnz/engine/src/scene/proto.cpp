// Family D — Agent protocol (P13 slice 4, v3.0).
//
// See proto.hpp for the stated limits. The module is organised in
// the same shape as the prov module: a ProtocolState on the Scene,
// one ProtoResult-returning function per feature, and no contact
// with the dispatcher — ops.cpp owns the single conversion point.

#include "proto.hpp"

#include "../core/rpc.hpp"
#include "../ops/ops.hpp"
#include "prov.hpp"
#include "scene.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <sstream>

namespace kiln {
namespace {

ProtoResult fail(const std::string& m) {
    ProtoResult r;
    r.ok = false;
    r.message = m;
    return r;
}

// Outcome of an atomic batch: whether it applied, how many ops ran
// before a failure, and the failing op when one failed.
struct BatchOutcome {
    bool ok = false;
    int applied = 0;
    nlohmann::json failed = nullptr;
    std::string message;
};

// Success with structured data.
ProtoResult ok_data(nlohmann::json data) {
    ProtoResult r;
    r.ok = true;
    r.data = std::move(data);
    return r;
}

std::string require_str(const nlohmann::json& j, const char* k, const std::string& d = {}) {
    if (j.contains(k) && j[k].is_string()) return j[k].get<std::string>();
    return d;
}

float require_f(const nlohmann::json& j, const char* k, float d = 0) {
    if (!j.contains(k)) return d;
    if (j[k].is_number()) return j[k].get<float>();
    return d;
}

int require_i(const nlohmann::json& j, const char* k, int d = 0) {
    if (!j.contains(k)) return d;
    if (j[k].is_number_integer()) return j[k].get<int>();
    if (j[k].is_number()) return static_cast<int>(j[k].get<float>());
    return d;
}

std::string op_kind(const nlohmann::json& op) {
    if (op.is_object() && op.contains("op") && op["op"].is_string())
        return op["op"].get<std::string>();
    return "";
}

std::string lower_copy(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

/// The op's target mesh/node name, if it names one: "target" first,
/// then "name". Ops with neither target the selection, which the
/// protocol treats as "the selected thing" — a dependency on
/// everything that could have changed the selection.
std::string op_target(const nlohmann::json& op) {
    if (op.contains("target") && op["target"].is_string()) return op["target"].get<std::string>();
    if (op.contains("mesh") && op["mesh"].is_string()) return op["mesh"].get<std::string>();
    if (op.contains("name") && op["name"].is_string()) return op["name"].get<std::string>();
    return "";
}

bool is_proto_op(const std::string& kind) {
    return kind.rfind("proto_", 0) == 0;
}

/// File-writing ops: the same set Family C's replay skips, plus
/// export_glb (the RPC export path writes the same file the
/// dispatcher would). A dry run, a postcondition check and a
/// constraint solve must never write a file as a side effect of
/// predicting something.
bool is_file_writing_op(const std::string& kind) {
    static const std::set<std::string> kFileOps = {
        "export_obj", "export_fbx", "export_glb", "export_lods",
        "verify_evidence", "verify_contact_sheet",
        "render_pathtrace", "render_denoise",
    };
    return kFileOps.count(kind) != 0;
}

/// Signed volume of one mesh, from its triangles: sum of
/// dot(a, cross(b, c)) / 6 over faces, triangulated as a fan.
/// Positive when the winding is outward.
double mesh_volume(const Mesh& m) {
    double v = 0;
    for (const Face& f : m.faces) {
        if (f.v.size() < 3) continue;
        const Vec3 a = m.positions[f.v[0]];
        for (size_t i = 1; i + 1 < f.v.size(); ++i) {
            const Vec3 b = m.positions[f.v[i]];
            const Vec3 c = m.positions[f.v[i + 1]];
            v += static_cast<double>(a.x) * (static_cast<double>(b.y) * c.z -
                                              static_cast<double>(b.z) * c.y) -
                 static_cast<double>(a.y) * (static_cast<double>(b.x) * c.z -
                                              static_cast<double>(b.z) * c.x) +
                 static_cast<double>(a.z) * (static_cast<double>(b.x) * c.y -
                                              static_cast<double>(b.y) * c.x);
        }
    }
    return v / 6.0;
}

/// Triangles in one mesh: a quad counts as two, an n-gon as n-2.
/// This is the unit budgets are written in ("max_tris") and the
/// unit Family C's semantic diff counts (a unit cube is 12), so the
/// protocol layer counts it everywhere a budget or a face total is
/// reported. The stored face count is reported alongside it as
/// "stored_faces" because the decimate op itself targets stored
/// faces — the two numbers differ exactly when a mesh mixes quads
/// and triangles, which QEM produces as it collapses.
size_t mesh_triangles(const Mesh& m) {
    size_t total = 0;
    for (const Face& f : m.faces)
        if (f.v.size() >= 3) total += f.v.size() - 2;
    return total;
}

/// Live scene metrics: mesh/triangle/vertex counts and total signed
/// volume. The same shape is reported by dry runs, budgets and
/// postcondition checks, so the numbers are comparable.
nlohmann::json scene_metrics(const Scene& s) {
    nlohmann::json d = nlohmann::json::object();
    size_t faces = 0, stored = 0, verts = 0;
    double vol = 0;
    for (const Mesh& m : s.meshes) {
        faces += mesh_triangles(m);
        stored += m.faces.size();
        verts += m.positions.size();
        vol += mesh_volume(m);
    }
    d["meshes"] = static_cast<int>(s.meshes.size());
    d["nodes"] = static_cast<int>(s.nodes.size());
    d["faces"] = static_cast<int>(faces);
    d["stored_faces"] = static_cast<int>(stored);
    d["vertices"] = static_cast<int>(verts);
    d["volume"] = vol;
    return d;
}

/// Scene signature: sorted mesh names with geometry hash, faces and
/// volume. Two scenes with equal signatures hold the same geometry.
/// The geometry hash is Family C's per-mesh hash, so a signature
/// computed here agrees with a manifest computed there.
nlohmann::json scene_signature(const Scene& s) {
    std::vector<std::pair<std::string, const Mesh*>> rows;
    for (const Mesh& m : s.meshes) rows.push_back({m.name, &m});
    std::sort(rows.begin(), rows.end(),
              [](const std::pair<std::string, const Mesh*>& a,
                 const std::pair<std::string, const Mesh*>& b) { return a.first < b.first; });
    nlohmann::json meshes = nlohmann::json::array();
    for (const auto& row : rows) {
        const Mesh& m = *row.second;
        meshes.push_back({{"name", m.name},
                          {"geometry_hash", prov_geometry_hash(m)},
                          {"faces", static_cast<int>(mesh_triangles(m))},
                          {"vertices", static_cast<int>(m.positions.size())},
                          {"volume", mesh_volume(m)}});
    }
    return {{"meshes", meshes}};
}

/// A scene JSON snapshot with the protocol key stripped: snapshots
/// stored in protocol state must not nest protocol state inside
/// protocol state.
nlohmann::json snapshot_of(const Scene& s) {
    nlohmann::json j = scene_to_json(s);
    j.erase("protocol");
    return j;
}

/// Restore a snapshot into a document. scene_from_json starts from
/// Scene{}, which would wipe the live protocol state, so the state
/// is saved across the call and restored after it.
bool restore_snapshot(Document& doc, const nlohmann::json& snap) {
    ProtocolState saved = doc.scene.protocol;
    // Copy the snapshot first: scene_from_json resets the scene, and
    // the scene owns the snapshot this reference aliases — reading it
    // after the reset is a use-after-free that crashed checkpoint
    // restart (nlohmann type_error.306, "cannot use value() with null").
    nlohmann::json snap_copy = snap;
    if (!scene_from_json(snap_copy, doc.scene)) return false;
    doc.scene.protocol = saved;
    return true;
}

/// A working copy of a document for prediction: the scene (with the
/// live protocol state, so locks and leases apply to the prediction
/// exactly as they apply to the real thing) and the journal (so
/// provenance ops inside a dry run see the same history).
Document clone_document(const Document& doc) {
    Document out;
    scene_from_json(scene_to_json(doc.scene), out.scene);
    out.scene.protocol = doc.scene.protocol;
    out.journal = doc.journal;
    return out;
}

/// Replay the ok journal entries into a fresh Document, skipping
/// file-writing ops by name. Mirrors Family C's replay (which lives
/// in prov.cpp's anonymous namespace and cannot be shared): undo and
/// redo flow through apply_op on the fresh Document, so a journal
/// that undoes stays faithful.
bool replay_journal(const std::vector<nlohmann::json>& journal, Document& out,
                    std::vector<std::string>& skipped, std::string& err) {
    out.reset();
    int index = 0;
    for (const auto& entry : journal) {
        if (!entry.is_object() || !entry.value("ok", false)) {
            ++index;
            continue;
        }
        const nlohmann::json& op = entry["op"];
        const std::string kind = op_kind(op);
        if (is_file_writing_op(kind)) {
            skipped.push_back(kind);
            ++index;
            continue;
        }
        OpResult r = apply_op(out, op);
        if (!r.ok) {
            err = "replay failed at journal entry " + std::to_string(index) + " (" + kind +
                  "): " + r.message;
            return false;
        }
        ++index;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Error taxonomy (D23/D24).
// ---------------------------------------------------------------------------

struct ErrorClass {
    const char* code;
    const char* klass;
    bool retryable;
    const char* fix_op;
    const char* keywords[6];
};

const ErrorClass kErrorClasses[] = {
    {"E_NOT_FOUND", "not_found", false, "create",
     {"not found", "no target", "no mesh", "unknown namespace", "no such", nullptr}},
    {"E_VALIDATION", "validation", false, "proto_preconditions",
     {"must be", "out of range", "invalid", "unknown method", "unknown primitive",
      "unknown op"}},
    {"E_PRECONDITION", "precondition", false, "proto_preconditions",
     {"precondition", nullptr, nullptr, nullptr, nullptr, nullptr}},
    {"E_LOCK", "lock", true, "proto_lock",
     {"lock held", "locked by", nullptr, nullptr, nullptr, nullptr}},
    {"E_LEASE", "lease", true, "proto_lease",
     {"lease held", "leased by", nullptr, nullptr, nullptr, nullptr}},
    {"E_READONLY", "readonly", false, "proto_readonly",
     {"read-only session", "readonly", nullptr, nullptr, nullptr, nullptr}},
    {"E_BUDGET", "budget", false, "proto_budget_plan",
     {"budget", "exceeds", "over budget", nullptr, nullptr, nullptr}},
    {"E_IO", "io", true, "proto_status",
     {"cannot read", "cannot write", "cannot open", "no such file", nullptr, nullptr}},
    {"E_TIMEOUT", "timeout", true, "proto_job",
     {"timeout", "timed out", nullptr, nullptr, nullptr, nullptr}},
    {"E_INTERNAL", "internal", false, "proto_status",
     {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr}},
};

const ErrorClass* classify_class(const std::string& message) {
    const std::string low = lower_copy(message);
    for (const ErrorClass& c : kErrorClasses) {
        if (c.klass == std::string("internal")) continue;
        for (const char* kw : c.keywords) {
            if (kw && low.find(kw) != std::string::npos) return &c;
        }
    }
    return &kErrorClasses[7];
}

/// The first single-quoted name in a message, if any: the mesh or
/// namespace the error is about, recovered for the fix op's params.
std::string quoted_name(const std::string& message) {
    const size_t a = message.find('\'');
    if (a == std::string::npos) return "";
    const size_t b = message.find('\'', a + 1);
    if (b == std::string::npos) return "";
    return message.substr(a + 1, b - a - 1);
}

nlohmann::json error_taxonomy_json() {
    nlohmann::json classes = nlohmann::json::array();
    for (const ErrorClass& c : kErrorClasses) {
        nlohmann::json keywords = nlohmann::json::array();
        for (const char* kw : c.keywords)
            if (kw) keywords.push_back(kw);
        classes.push_back({{"code", c.code},
                           {"class", c.klass},
                           {"retryable", c.retryable},
                           {"fix_op", c.fix_op},
                           {"keywords", keywords}});
    }
    return classes;
}

// ---------------------------------------------------------------------------
// Levenshtein distance, for the gap report (D03).
// ---------------------------------------------------------------------------

size_t levenshtein(const std::string& a, const std::string& b) {
    std::vector<size_t> prev(b.size() + 1), cur(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) prev[j] = j;
    for (size_t i = 1; i <= a.size(); ++i) {
        cur[0] = i;
        for (size_t j = 1; j <= b.size(); ++j) {
            const size_t cost = a[i - 1] == b[j - 1] ? 0 : 1;
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + cost});
        }
        prev.swap(cur);
    }
    return prev[b.size()];
}

/// Nearest advertised op to a wanted name: smallest edit distance,
/// with an exact substring match winning over a merely close one.
/// Returns the name and the distance; the caller decides whether
/// the distance is close enough to name as "nearest".
std::pair<std::string, size_t> nearest_op(const std::string& want) {
    std::string best;
    size_t best_d = static_cast<size_t>(-1);
    for (const std::string& name : rpc::op_names()) {
        size_t d = levenshtein(want, name);
        if (name.find(want) != std::string::npos || want.find(name) != std::string::npos)
            d = std::min(d, static_cast<size_t>(1));
        if (d < best_d) {
            best_d = d;
            best = name;
        }
    }
    return {best, best_d};
}

// ---------------------------------------------------------------------------
// Invariants (D09).
// ---------------------------------------------------------------------------

struct InvariantCheck {
    std::string name;
    bool passed = true;
    std::string detail;
    std::vector<std::string> locations;
};

std::vector<InvariantCheck> run_invariants(const Scene& s) {
    std::vector<InvariantCheck> out;
    InvariantCheck watertight{"watertight", true, "", {}};
    InvariantCheck degenerate{"no_degenerate", true, "", {}};
    InvariantCheck finite{"finite", true, "", {}};
    InvariantCheck non_empty{"non_empty", true, "", {}};
    InvariantCheck materials{"valid_materials", true, "", {}};
    for (const Mesh& m : s.meshes) {
        if (m.faces.empty()) {
            non_empty.passed = false;
            non_empty.locations.push_back(m.name);
        }
        for (const Vec3& p : m.positions) {
            if (!(p.x == p.x && p.y == p.y && p.z == p.z) ||
                std::abs(p.x) > 3.0e38f || std::abs(p.y) > 3.0e38f || std::abs(p.z) > 3.0e38f) {
                finite.passed = false;
                finite.locations.push_back(m.name);
                break;
            }
        }
        std::map<std::pair<uint32_t, uint32_t>, int> counts;
        for (const Face& f : m.faces) {
            if (f.v.size() < 3) {
                degenerate.passed = false;
                degenerate.locations.push_back(m.name);
                continue;
            }
            std::set<uint32_t> seen;
            bool dup = false;
            // Newell normal magnitude: the true 3D area of the face.
            // (A 2D shoelace in one plane would flag every vertical
            // face as degenerate.)
            double nx = 0, ny = 0, nz = 0;
            for (size_t i = 0; i < f.v.size(); ++i) {
                if (!seen.insert(f.v[i]).second) dup = true;
                const Vec3& a = m.positions[f.v[i]];
                const Vec3& b = m.positions[f.v[(i + 1) % f.v.size()]];
                nx += static_cast<double>(a.y - b.y) * (a.z + b.z);
                ny += static_cast<double>(a.z - b.z) * (a.x + b.x);
                nz += static_cast<double>(a.x - b.x) * (a.y + b.y);
            }
            const double area2 = std::sqrt(nx * nx + ny * ny + nz * nz);
            if (dup || area2 < 1e-12) {
                degenerate.passed = false;
                degenerate.locations.push_back(m.name);
            }
            for (size_t i = 0; i < f.v.size(); ++i) {
                const uint32_t u = f.v[i], w = f.v[(i + 1) % f.v.size()];
                if (u == w) continue;
                counts[{std::min(u, w), std::max(u, w)}] += 1;
            }
        }
        for (const auto& kv : counts) {
            if (kv.second != 2) {
                watertight.passed = false;
                watertight.locations.push_back(m.name);
                break;
            }
        }
    }
    for (const Node& n : s.nodes) {
        if (n.type == NodeType::Mesh && (n.material < 0 || n.material >= static_cast<int>(s.materials.size()))) {
            materials.passed = false;
            materials.locations.push_back(n.name);
        }
    }
    watertight.detail = watertight.passed ? "every mesh edge is shared by exactly two faces"
                                          : "open or non-manifold edges found";
    degenerate.detail = degenerate.passed ? "no repeated-vertex or zero-area faces"
                                          : "degenerate faces found";
    finite.detail = finite.passed ? "all positions finite" : "non-finite positions found";
    non_empty.detail = non_empty.passed ? "every mesh has faces" : "empty meshes found";
    materials.detail = materials.passed ? "every mesh node has a material in range"
                                        : "mesh nodes with out-of-range materials";
    out.push_back(watertight);
    out.push_back(degenerate);
    out.push_back(finite);
    out.push_back(non_empty);
    out.push_back(materials);
    return out;
}

nlohmann::json invariant_json(const InvariantCheck& c) {
    nlohmann::json locations = nlohmann::json::array();
    std::set<std::string> seen;
    for (const std::string& loc : c.locations)
        if (seen.insert(loc).second) locations.push_back(loc);
    return {{"name", c.name}, {"passed", c.passed}, {"detail", c.detail}, {"locations", locations}};
}

// ---------------------------------------------------------------------------
// Preconditions (D07).
// ---------------------------------------------------------------------------

struct PreCheck {
    std::string name;
    bool satisfied = true;
    std::string detail;
    std::string fix_op;
};

bool parse_prim_name(const std::string& s, PrimType& out) {
    // Mirrors the dispatcher's primitive parsing: the same names the
    // create op accepts, so a precondition cannot disagree with it.
    if (s == "cube") { out = PrimType::Cube; return true; }
    if (s == "plane") { out = PrimType::Plane; return true; }
    if (s == "sphere") { out = PrimType::Sphere; return true; }
    if (s == "cylinder") { out = PrimType::Cylinder; return true; }
    if (s == "cone") { out = PrimType::Cone; return true; }
    if (s == "torus") { out = PrimType::Torus; return true; }
    return false;
}

/// Resolve the mesh a preconditioned op would act on, the same way
/// the dispatcher does: "target", then "name", then the selection.
const Mesh* resolve_mesh_for(const Scene& s, const nlohmann::json& op) {
    const std::string target = op_target(op);
    if (!target.empty()) {
        for (const Node& n : s.nodes)
            if (n.type == NodeType::Mesh && n.name == target && n.mesh >= 0 &&
                n.mesh < static_cast<int>(s.meshes.size()))
                return &s.meshes[static_cast<size_t>(n.mesh)];
        return nullptr;
    }
    if (s.selection >= 0 && s.selection < static_cast<int>(s.nodes.size())) {
        const Node& n = s.nodes[static_cast<size_t>(s.selection)];
        if (n.type == NodeType::Mesh && n.mesh >= 0 && n.mesh < static_cast<int>(s.meshes.size()))
            return &s.meshes[static_cast<size_t>(n.mesh)];
    }
    return nullptr;
}

const Node* resolve_node_for(const Scene& s, const nlohmann::json& op) {
    const std::string target = op_target(op);
    if (!target.empty()) {
        for (const Node& n : s.nodes)
            if (n.name == target) return &n;
        return nullptr;
    }
    if (s.selection >= 0 && s.selection < static_cast<int>(s.nodes.size()))
        return &s.nodes[static_cast<size_t>(s.selection)];
    return nullptr;
}

bool mesh_is_closed(const Mesh& m) {
    std::map<std::pair<uint32_t, uint32_t>, int> counts;
    for (const Face& f : m.faces) {
        for (size_t i = 0; i < f.v.size(); ++i) {
            const uint32_t u = f.v[i], w = f.v[(i + 1) % f.v.size()];
            if (u == w) continue;
            counts[{std::min(u, w), std::max(u, w)}] += 1;
        }
    }
    for (const auto& kv : counts)
        if (kv.second != 2) return false;
    return !m.faces.empty();
}

/// Declared preconditions for one op, evaluated against the live
/// scene. `checked` is false when the op kind has no declared
/// preconditions at all — the caller treats that as "unconstrained",
/// not as a failure, because an unknown op fails at apply time
/// with "unknown op" either way.
struct PreconditionReport {
    bool checked = false;
    std::vector<PreCheck> checks;
};

PreconditionReport check_preconditions(const Scene& s, const nlohmann::json& op) {
    PreconditionReport rep;
    const std::string kind = op_kind(op);
    auto add = [&](const std::string& name, bool sat, const std::string& detail,
                   const std::string& fix) {
        rep.checks.push_back({name, sat, detail, fix});
    };
    if (kind == "create") {
        rep.checked = true;
        PrimType prim;
        const std::string p = require_str(op, "primitive", "cube");
        add("primitive_known", parse_prim_name(p, prim) || p == "camera" || p == "light" ||
                                   p == "sun" || p == "point" || p == "spot" || p == "empty" ||
                                   p == "bone",
            "primitive '" + p + "' must be a known primitive", "proto_gap");
        // The name the dispatcher will assign: the given name (or the
        // primitive name), capitalised, under the namespace prefix.
        // A batch that would create a duplicate name fails here, so
        // a merge of two branches that both created "Cube" fails with
        // the conflicting op named instead of silently doubling it.
        // A single create keeps its own validation: this table
        // mirrors it, it does not replace it.
        std::string want = require_str(op, "name", "");
        if (want.empty()) {
            // Mirror the dispatcher's defaults: lights default by
            // subtype (Sun/Point/Spot), not by the primitive word.
            if (p == "camera") want = "Camera";
            else if (p == "point") want = "Point";
            else if (p == "spot") want = "Spot";
            else if (p == "light" || p == "sun") want = "Sun";
            else if (p == "empty") want = "Empty";
            else if (p == "bone") want = "Bone";
            else {
                PrimType pt;
                want = parse_prim_name(p, pt) ? prim_name(pt) : p;
            }
        }
        if (!want.empty()) want[0] = static_cast<char>(std::toupper(want[0]));
        if (op.contains("namespace") && op["namespace"].is_string())
            want = op["namespace"].get<std::string>() + "/" + want;
        bool taken = false;
        for (const Node& n : s.nodes)
            if (n.name == want) taken = true;
        for (const Mesh& m : s.meshes)
            if (m.name == want) taken = true;
        add("name_free", !taken, "create: name '" + want + "' is already taken", "rename");
        return rep;
    }
    if (kind == "decimate") {
        rep.checked = true;
        const Mesh* m = resolve_mesh_for(s, op);
        add("mesh_exists", m != nullptr, "decimate needs a target mesh", "create");
        const float ratio = require_f(op, "ratio", 0.0f);
        add("ratio_in_range", ratio > 0.0f && ratio < 1.0f,
            "decimate: ratio must be in (0, 1), got " + std::to_string(ratio), "proto_preconditions");
        const std::string method = op.value("method", std::string("qem"));
        add("method_known", method == "qem" || method == "cluster",
            "decimate: unknown method '" + method + "'", "proto_gap");
        if (m) {
            add("mesh_has_faces", m->faces.size() >= 4, "decimate: mesh has fewer than 4 faces",
                "subdivide");
            add("mesh_closed", mesh_is_closed(*m),
                "decimate: mesh is not a closed surface (boundary or non-manifold edges)",
                "verify_repair_plan");
        }
        return rep;
    }
    if (kind == "delete" || kind == "duplicate" || kind == "rename" || kind == "translate" ||
        kind == "color" || kind == "select") {
        rep.checked = true;
        const Node* n = resolve_node_for(s, op);
        add("target_exists", n != nullptr, kind + ": no target", "create");
        return rep;
    }
    if (kind == "subdivide") {
        rep.checked = true;
        const Mesh* m = resolve_mesh_for(s, op);
        add("mesh_exists", m != nullptr, "subdivide: no mesh", "create");
        return rep;
    }
    if (kind == "modifier_add") {
        rep.checked = true;
        const Mesh* m = resolve_mesh_for(s, op);
        add("mesh_exists", m != nullptr, "modifier_add: no mesh", "create");
        const std::string type = require_str(op, "type", require_str(op, "modifier", ""));
        add("modifier_known", type == "mirror" || type == "array" || type == "bevel",
            "modifier_add: unknown modifier type '" + type + "'", "proto_gap");
        return rep;
    }
    if (kind == "export_obj" || kind == "export_fbx" || kind == "export_lods") {
        rep.checked = true;
        add("scene_non_empty", !s.meshes.empty(), kind + ": scene has no meshes", "create");
        return rep;
    }
    return rep;
}

bool preconditions_satisfied(const PreconditionReport& rep, PreCheck* failed) {
    if (!rep.checked) return true;
    for (const PreCheck& c : rep.checks) {
        if (!c.satisfied) {
            if (failed) *failed = c;
            return false;
        }
    }
    return true;
}

nlohmann::json preconditions_json(const PreconditionReport& rep) {
    nlohmann::json checks = nlohmann::json::array();
    for (const PreCheck& c : rep.checks)
        checks.push_back({{"name", c.name},
                          {"satisfied", c.satisfied},
                          {"detail", c.detail},
                          {"fix_op", c.fix_op}});
    return {{"checked", rep.checked}, {"checks", checks}};
}

// ---------------------------------------------------------------------------
// Postconditions (D08): run an op on a clone, verify the outcome.
// ---------------------------------------------------------------------------

struct PostCheck {
    std::string name;
    bool satisfied = true;
    std::string detail;
};

struct PostconditionReport {
    bool checked = false;
    std::vector<PostCheck> checks;
};

PostconditionReport check_postconditions(Document& doc, const nlohmann::json& op) {
    PostconditionReport rep;
    const std::string kind = op_kind(op);
    if (is_file_writing_op(kind)) return rep;  // never verified by clone execution
    Document clone = clone_document(doc);
    const nlohmann::json before = scene_metrics(doc.scene);
    OpResult r = apply_op(clone, op);
    if (!r.ok) {
        rep.checked = true;
        rep.checks.push_back({"op_applies", false, "op failed on the clone: " + r.message});
        return rep;
    }
    const nlohmann::json after = scene_metrics(clone.scene);
    auto add = [&](const std::string& name, bool sat, const std::string& detail) {
        rep.checks.push_back({name, sat, detail});
    };
    if (kind == "create") {
        rep.checked = true;
        // A namespaced create prefixes the node name, so the expected
        // name carries the prefix; without a name the mesh count must
        // grow instead.
        const std::string name = require_str(op, "name", "");
        const std::string ns = op.contains("namespace") && op["namespace"].is_string()
                                   ? op["namespace"].get<std::string>() + "/"
                                   : std::string("");
        const std::string want = ns + name;
        bool found = false;
        for (const Node& n : clone.scene.nodes)
            if (!name.empty() && n.name == want) found = true;
        // Every create adds a node (camera/light/empty/bone add no
        // mesh), so the unnamed check counts nodes, not meshes.
        add("mesh_created", name.empty() ? after["nodes"].get<int>() > before["nodes"].get<int>()
                                         : found,
            "create: the named node must exist after the op");
        // Volume must not decrease: a flat primitive (a plane) adds
        // no volume, so "must increase" would fail every plane.
        add("volume_not_decreased", after["volume"].get<double>() >= before["volume"].get<double>(),
            "create: scene volume must not decrease");
        return rep;
    }
    if (kind == "decimate") {
        rep.checked = true;
        const int bf = before["faces"].get<int>(), af = after["faces"].get<int>();
        add("faces_decreased", af < bf,
            "decimate: faces " + std::to_string(bf) + " -> " + std::to_string(af));
        const double bv = before["volume"].get<double>(), av = after["volume"].get<double>();
        const double drift = bv == 0 ? 0 : std::abs(av - bv) / std::abs(bv);
        add("volume_drift_within_25pct", drift <= 0.25,
            "decimate: volume drift " + std::to_string(drift * 100) + "% (bound 25%)");
        return rep;
    }
    if (kind == "delete") {
        rep.checked = true;
        add("node_removed", after["nodes"].get<int>() < before["nodes"].get<int>(),
            "delete: node count must decrease");
        return rep;
    }
    if (kind == "translate") {
        rep.checked = true;
        // A translate moves the node, not the mesh: mesh metrics and
        // signatures do not change, so the check compares the target
        // node's translation before and after.
        const std::string target = op_target(op);
        auto translation_of = [](const Scene& sc, const std::string& name) {
            for (const Node& n : sc.nodes)
                if (n.name == name) return n.translation;
            if (sc.selection >= 0 && sc.selection < static_cast<int>(sc.nodes.size()))
                return sc.nodes[static_cast<size_t>(sc.selection)].translation;
            return Vec3{};
        };
        const Vec3 tb = translation_of(doc.scene, target);
        const Vec3 ta = translation_of(clone.scene, target);
        const bool moved = tb.x != ta.x || tb.y != ta.y || tb.z != ta.z;
        add("node_moved", moved, "translate: the target node's translation must change");
        return rep;
    }
    if (kind == "duplicate") {
        rep.checked = true;
        add("node_added", after["nodes"].get<int>() > before["nodes"].get<int>(),
            "duplicate: node count must increase");
        return rep;
    }
    if (kind == "rename") {
        rep.checked = true;
        const std::string to = require_str(op, "to", require_str(op, "new_name", ""));
        bool found = false;
        for (const Node& n : clone.scene.nodes)
            if (n.name == to) found = true;
        add("renamed", found, "rename: the new name must exist after the op");
        return rep;
    }
    if (kind == "subdivide") {
        rep.checked = true;
        add("faces_increased", after["faces"].get<int>() > before["faces"].get<int>(),
            "subdivide: faces must increase");
        return rep;
    }
    return rep;
}

// ---------------------------------------------------------------------------
// Cost model (D14/D29).
// ---------------------------------------------------------------------------

/// The cost model, documented where it is used: create and decimate
/// costs are exact (the primitive is built in memory to count it;
/// decimate predicts current faces x ratio), render cost is pixels
/// x samples x a documented constant (0.002 ms per pixel-sample —
/// order of one second for a 320x180 render at 16 samples on this
/// host, which is what the path tracer measures there), export cost
/// is total triangles x 0.001 ms. Anything else is "known": false
/// rather than an invented number.
nlohmann::json estimate_op(const Scene& s, const nlohmann::json& op) {
    nlohmann::json d = nlohmann::json::object();
    const std::string kind = op_kind(op);
    d["op"] = kind;
    if (kind == "create") {
        PrimType prim;
        const std::string p = require_str(op, "primitive", "cube");
        if (!parse_prim_name(p, prim)) {
            d["known"] = false;
            d["detail"] = "unknown primitive '" + p + "'";
            return d;
        }
        Vec3 sz{1, 1, 1};
        if (op.contains("size") && op["size"].is_array() && op["size"].size() >= 3)
            sz = {op["size"][0].get<float>(), op["size"][1].get<float>(),
                  op["size"][2].get<float>()};
        const int segments = static_cast<int>(require_f(op, "segments", 24.0f));
        Mesh m = make_primitive(prim, sz, segments);
        d["known"] = true;
        d["triangles"] = static_cast<int>(mesh_triangles(m));
        d["vertices"] = static_cast<int>(m.positions.size());
        d["texture_bytes"] = 0;
        d["est_ms"] = static_cast<double>(mesh_triangles(m)) * 0.01;
        d["detail"] = "primitive '" + p + "' built in memory to count it";
        return d;
    }
    if (kind == "decimate") {
        const Mesh* m = resolve_mesh_for(s, op);
        if (!m) {
            d["known"] = false;
            d["detail"] = "decimate: no target mesh";
            return d;
        }
        const float ratio = require_f(op, "ratio", 0.5f);
        const int current = static_cast<int>(mesh_triangles(*m));
        const int predicted = static_cast<int>(std::llround(static_cast<double>(current) * ratio));
        d["known"] = true;
        d["triangles"] = predicted - current;
        d["vertices"] = 0;
        d["texture_bytes"] = 0;
        d["est_ms"] = static_cast<double>(current) * 0.01;
        d["detail"] = "decimate predicts current triangles x ratio (QEM reaches it on closed meshes; the budget solver measures rather than assuming)";
        d["predicted_faces"] = predicted;
        return d;
    }
    if (kind == "subdivide") {
        const Mesh* m = resolve_mesh_for(s, op);
        if (!m) {
            d["known"] = false;
            d["detail"] = "subdivide: no mesh";
            return d;
        }
        const int cuts = std::max(1, require_i(op, "cuts", require_i(op, "count", 1)));
        int faces = static_cast<int>(mesh_triangles(*m));
        for (int i = 0; i < cuts; ++i) faces *= 4;
        d["known"] = true;
        d["triangles"] = faces - static_cast<int>(mesh_triangles(*m));
        d["vertices"] = 0;
        d["texture_bytes"] = 0;
        d["est_ms"] = static_cast<double>(mesh_triangles(*m)) * 0.01;
        d["detail"] = "subdivide quadruples triangles per cut";
        d["predicted_faces"] = faces;
        return d;
    }
    if (kind == "render_pathtrace") {
        const int w = static_cast<int>(require_f(op, "width", 320.0f));
        const int h = static_cast<int>(require_f(op, "height", 180.0f));
        const int samples = static_cast<int>(require_f(op, "samples", 16.0f));
        const double px = static_cast<double>(w) * h * samples;
        d["known"] = true;
        d["triangles"] = 0;
        d["vertices"] = 0;
        d["texture_bytes"] = 0;
        d["est_ms"] = px * 0.002;
        d["detail"] = "render cost is pixels x samples x 0.002 ms (documented constant)";
        d["pixels"] = w * h;
        d["pixel_samples"] = static_cast<long long>(px);
        return d;
    }
    if (kind == "texture_create") {
        const int w = static_cast<int>(require_f(op, "width", 256.0f));
        const int h = static_cast<int>(require_f(op, "height", 256.0f));
        d["known"] = true;
        d["triangles"] = 0;
        d["vertices"] = 0;
        d["texture_bytes"] = w * h * 4;
        d["est_ms"] = static_cast<double>(w * h) * 0.0001;
        d["detail"] = "texture bytes are width x height x 4 (RGBA8)";
        return d;
    }
    if (kind == "export_obj" || kind == "export_fbx" || kind == "export_lods") {
        size_t faces = 0;
        for (const Mesh& m : s.meshes) faces += mesh_triangles(m);
        d["known"] = true;
        d["triangles"] = static_cast<int>(faces);
        d["vertices"] = 0;
        d["texture_bytes"] = 0;
        d["est_ms"] = static_cast<double>(faces) * 0.001;
        d["detail"] = "export cost is total scene triangles x 0.001 ms";
        return d;
    }
    d["known"] = false;
    d["detail"] = "no cost model for op '" + kind + "'";
    return d;
}

nlohmann::json estimate_ops(const Scene& s, const nlohmann::json& ops) {
    nlohmann::json per = nlohmann::json::array();
    long long tris = 0, tex = 0;
    double ms = 0;
    int unknown = 0;
    for (const auto& op : ops) {
        nlohmann::json e = estimate_op(s, op);
        per.push_back(e);
        if (!e.value("known", false)) {
            ++unknown;
            continue;
        }
        tris += e.value("triangles", 0);
        tex += e.value("texture_bytes", 0);
        ms += e.value("est_ms", 0.0);
    }
    return {{"per_op", per},
            {"totals", {{"triangles", tris}, {"texture_bytes", tex}, {"est_ms", ms}}},
            {"unknown", unknown}};
}

// ---------------------------------------------------------------------------
// JSON Schema tables (D01).
// ---------------------------------------------------------------------------

struct SchemaParam {
    const char* name;
    const char* type;
    bool required;
    const char* description;
};

using ParamList = std::vector<SchemaParam>;

const std::map<std::string, ParamList>& schema_params() {
    static const std::map<std::string, ParamList> kTable = {
        // Protocol ops: full parameter tables, one per feature.
        {"proto_schema", {{"name", "string", true, "op name to describe"}}},
        {"proto_capabilities", {{"requested", "array", true, "op names to check for availability"}}},
        {"proto_gap", {{"ops", "array", false, "op names to check"},
                       {"message", "string", false, "error message to mine a name from"}}},
        {"proto_transaction", {{"ops", "array", true, "ops to apply atomically"}}},
        {"proto_dry_run", {{"ops", "array", true, "ops to predict without applying"}}},
        {"proto_idempotency", {{"key", "string", false, "idempotency key (default: the canonical op JSON)"},
                               {"inner", "object", true, "the op to apply once"}}},
        {"proto_preconditions", {{"inner", "object", true, "the op to check preconditions for"}}},
        {"proto_postconditions", {{"inner", "object", true, "the op to verify postconditions for"}}},
        {"proto_invariants", {{"action", "string", false, "lint (default), list, or check"},
                              {"invariant", "string", false, "invariant name for check"}}},
        {"proto_readonly", {{"action", "string", true, "start, end, or list"},
                            {"session", "string", false, "session id (required for start/end)"}}},
        {"proto_fork", {{"action", "string", true, "fork, checkout, merge, list, or delete"},
                        {"branch", "string", false, "branch name (merge targets the current branch)"}}},
        {"proto_lock", {{"action", "string", true, "acquire, release, or list"},
                        {"scope", "string", false, "scene (default) or a mesh name"},
                        {"owner", "string", false, "lock owner (required for acquire/release)"}}},
        {"proto_lease", {{"action", "string", true, "acquire, release, renew, or list"},
                         {"scope", "string", false, "scene (default) or a mesh name"},
                         {"owner", "string", false, "lease owner"},
                         {"ttl", "integer", false, "lease lifetime in logical ticks"}}},
        {"proto_cost_estimate", {{"inner", "object", false, "one op to estimate"},
                                 {"ops", "array", false, "ops to estimate"}}},
        {"proto_budget_plan", {{"mesh", "string", true, "mesh to fit in the budget"},
                               {"max_tris", "integer", true, "triangle budget"},
                               {"max_texture_bytes", "integer", false, "texture budget"}}},
        {"proto_constraint_solve", {{"meshes", "array", true, "meshes to solve for ({name, max_tris?})"},
                                    {"total_tris", "integer", true, "total triangle budget"}}},
        {"proto_parallel_partition", {{"ops", "array", true, "ops to partition"}}},
        {"proto_partial_failure", {{"ops", "array", true, "ops to apply non-atomically"}}},
        {"proto_checkpoint", {{"action", "string", true, "create, apply, resume, restart, status, or list"},
                              {"id", "string", false, "checkpoint id (created as cp<N> when omitted)"},
                              {"ops", "array", false, "ops for create"},
                              {"count", "integer", false, "ops to apply per apply step"}}},
        {"proto_job", {{"action", "string", true, "create, step, status, cancel, or list"},
                       {"id", "string", false, "job id (created as job<N> when omitted)"},
                       {"ops", "array", false, "ops for create"},
                       {"count", "integer", false, "ops to apply per step"}}},
        {"proto_stream", {{"what", "string", false, "journal (default) or meshes"},
                          {"since", "integer", false, "start index (default 0)"},
                          {"count", "integer", false, "entries per chunk (default 10)"}}},
        {"proto_dep_resolve", {{"ops", "array", true, "ops with id and depends_on fields"}}},
        {"proto_error_taxonomy", {{"message", "string", false, "error message to classify"}}},
        {"proto_self_describing_error", {{"message", "string", true, "error message to explain"}}},
        {"proto_status", {{"checks", "array", false, "checks to run: replay, invariants (default both)"},
                          {"claim", "object", false, "a claim to verify against the live scene"}}},
        {"proto_namespace", {{"action", "string", true, "create, list, assign, or delete"},
                             {"namespace", "string", false, "namespace name"},
                             {"mesh", "string", false, "node to assign into the namespace"}}},
        {"proto_receipt", {{"journal_index", "integer", false, "journal index (default latest)"}}},
        {"proto_plan_apply", {{"action", "string", true, "plan, review, apply, status, delete, or list"},
                              {"id", "string", false, "plan id (created as plan<N> when omitted)"},
                              {"ops", "array", false, "ops for plan"},
                              {"approved", "boolean", false, "review verdict"},
                              {"note", "string", false, "review note"}}},
        {"proto_cost_benefit", {{"routes", "array", true, "routes to compare ({name, ops})"}}},
        {"proto_opset_version", {{"seen", "string", false, "op-set version the client holds"}}},
        // Core ops the module could verify from the dispatcher.
        {"create", {{"primitive", "string", false, "cube, plane, sphere, cylinder, cone, torus, camera, light, sun, point, spot, empty, bone"},
                    {"name", "string", false, "node name"},
                    {"size", "array", false, "size [x, y, z]"},
                    {"segments", "number", false, "segments for curved primitives"},
                    {"translation", "array", false, "position [x, y, z]"},
                    {"namespace", "string", false, "agent namespace to create in"}}},
        {"delete", {{"target", "string", false, "node to delete (default selection)"}}},
        {"duplicate", {{"target", "string", false, "node to duplicate"},
                       {"name", "string", false, "name for the copy"}}},
        {"rename", {{"target", "string", false, "node to rename"},
                    {"to", "string", true, "new name"}}},
        {"select", {{"target", "string", false, "node to select"}}},
        {"translate", {{"target", "string", false, "node to move"},
                       {"translation", "array", true, "offset [x, y, z]"}}},
        {"color", {{"target", "string", false, "mesh to recolour"},
                   {"albedo", "array", true, "colour [r, g, b] 0..1"}}},
        {"decimate", {{"ratio", "number", true, "target fraction of faces, in (0, 1)"},
                      {"method", "string", false, "qem (default) or cluster"}}},
        {"subdivide", {{"cuts", "integer", false, "subdivision cuts (default 1)"}}},
        {"export_obj", {{"path", "string", true, "output .obj path"}}},
        {"export_fbx", {{"path", "string", true, "output .fbx path"}}},
        {"export_lods", {{"path", "string", true, "output path prefix"}}},
        {"render_pathtrace", {{"path", "string", true, "output .png path"},
                              {"width", "integer", false, "pixels wide (default 320)"},
                              {"height", "integer", false, "pixels high (default 180)"},
                              {"samples", "integer", false, "samples per pixel (default 16)"},
                              {"bounces", "integer", false, "BSDF bounces (default 4)"}}},
        {"texture_create", {{"name", "string", true, "texture name"},
                            {"width", "integer", false, "pixels wide (default 256)"},
                            {"height", "integer", false, "pixels high (default 256)"}}},
        {"describe", {}},
        {"undo", {}},
        {"redo", {}},
        {"new", {}},
    };
    return kTable;
}

nlohmann::json schema_for_op(const std::string& name) {
    nlohmann::json props = nlohmann::json::object();
    props["op"] = {{"type", "string"}, {"const", name}};
    nlohmann::json required = nlohmann::json::array({"op"});
    std::string coverage = "generic";
    auto it = schema_params().find(name);
    if (it != schema_params().end()) {
        coverage = "full";
        for (const SchemaParam& p : it->second) {
            props[p.name] = {{"type", p.type}, {"description", p.description}};
            if (p.required) required.push_back(p.name);
        }
    }
    return {{"type", "object"},
            {"properties", props},
            {"required", required},
            {"additionalProperties", coverage == "generic"},
            {"parameter_coverage", coverage}};
}

}  // namespace

// ---------------------------------------------------------------------------
// State serialization.
// ---------------------------------------------------------------------------

nlohmann::json protocol_to_json(const ProtocolState& st) {
    return {{"tick", st.tick},
            {"current_branch", st.current_branch},
            {"branches", st.branches},
            {"locks", st.locks},
            {"leases", st.leases},
            {"readonly_sessions", st.readonly_sessions},
            {"namespaces", st.namespaces},
            {"idempotency", st.idempotency},
            {"plans", st.plans},
            {"jobs", st.jobs},
            {"checkpoints", st.checkpoints},
            {"next_plan", st.next_plan},
            {"next_job", st.next_job},
            {"next_cp", st.next_cp},
            {"v5", st.v5}};
}

void protocol_from_json(const nlohmann::json& j, ProtocolState& st) {
    if (!j.is_object()) return;
    st.tick = j.value("tick", 0ULL);
    st.current_branch = j.value("current_branch", std::string("main"));
    if (j.contains("branches") && j["branches"].is_object()) st.branches = j["branches"];
    if (j.contains("locks") && j["locks"].is_array()) st.locks = j["locks"];
    if (j.contains("leases") && j["leases"].is_array()) st.leases = j["leases"];
    if (j.contains("readonly_sessions") && j["readonly_sessions"].is_array())
        st.readonly_sessions = j["readonly_sessions"];
    if (j.contains("namespaces") && j["namespaces"].is_array()) st.namespaces = j["namespaces"];
    if (j.contains("idempotency") && j["idempotency"].is_object()) st.idempotency = j["idempotency"];
    if (j.contains("plans") && j["plans"].is_array()) st.plans = j["plans"];
    if (j.contains("jobs") && j["jobs"].is_array()) st.jobs = j["jobs"];
    if (j.contains("checkpoints") && j["checkpoints"].is_array()) st.checkpoints = j["checkpoints"];
    st.next_plan = j.value("next_plan", 1);
    st.next_job = j.value("next_job", 1);
    st.next_cp = j.value("next_cp", 1);
    if (j.contains("v5") && j["v5"].is_object()) st.v5 = j["v5"];
}

// ---------------------------------------------------------------------------
// Enforcement helpers (used by the dispatcher in ops.cpp).
// ---------------------------------------------------------------------------

bool protocol_blocks_write(const Scene& scene, const nlohmann::json& op, std::string& reason) {
    const ProtocolState& st = scene.protocol;
    const std::string kind = op_kind(op);
    // Read-only sessions refuse mutating ops. The proto_readonly op
    // itself is exempt: ending a read-only session must be possible
    // from inside that session.
    if (kind != "proto_readonly" && op.contains("session") && op["session"].is_string()) {
        const std::string session = op["session"].get<std::string>();
        for (const auto& s : st.readonly_sessions)
            if (s.is_string() && s.get<std::string>() == session) {
                reason = "session '" + session + "' is read-only (fix: proto_readonly end '" + session + "')";
                return true;
            }
    }
    // Actor: "actor" field, else "owner" (lock/lease ops), else anonymous.
    std::string actor;
    if (op.contains("actor") && op["actor"].is_string()) actor = op["actor"].get<std::string>();
    else if (op.contains("owner") && op["owner"].is_string()) actor = op["owner"].get<std::string>();
    const std::string target = op_target(op);
    auto covers = [&](const nlohmann::json& lock) {
        const std::string scope = lock.value("scope", std::string("scene"));
        if (scope == "scene") return true;
        return !target.empty() && target == scope;
    };
    for (const auto& lock : st.locks) {
        if (!lock.is_object()) continue;
        if (!covers(lock)) continue;
        const std::string owner = lock.value("owner", std::string(""));
        if (actor != owner) {
            reason = "write lock held by '" + owner + "' on scope '" +
                     lock.value("scope", std::string("scene")) +
                     "' (fix: proto_lock release)";
            return true;
        }
    }
    for (const auto& lease : st.leases) {
        if (!lease.is_object()) continue;
        const uint64_t expires = lease.value("expires_tick", 0ULL);
        if (expires <= st.tick) continue;  // expired leases do not block
        if (!covers(lease)) continue;
        const std::string owner = lease.value("owner", std::string(""));
        if (actor != owner) {
            reason = "lease held by '" + owner + "' on scope '" +
                     lease.value("scope", std::string("scene")) + "' until tick " +
                     std::to_string(expires) + " (fix: proto_lease release)";
            return true;
        }
    }
    return false;
}

void protocol_note_applied(Document& doc, const nlohmann::json& op, bool mutated) {
    if (!mutated) return;
    const std::string kind = op_kind(op);
    if (is_proto_op(kind) || kind == "new" || kind == "undo" || kind == "redo") return;
    ProtocolState& st = doc.scene.protocol;
    if (!st.branches.contains(st.current_branch)) {
        st.branches[st.current_branch] = {{"snapshot", nullptr},
                                          {"ops", nlohmann::json::array()},
                                          {"forked_at", 0}};
    }
    st.branches[st.current_branch]["ops"].push_back(op);
}

std::string protocol_opset_hash() {
    return prov_content_hash(nlohmann::json(rpc::op_names()));
}

/// Every single-quoted name in a message, in order: the mesh,
/// namespace, owner or scope the error is about, recovered for the
/// fix op's params.
std::vector<std::string> quoted_names(const std::string& message) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (true) {
        const size_t a = message.find('\'', pos);
        if (a == std::string::npos) break;
        const size_t b = message.find('\'', a + 1);
        if (b == std::string::npos) break;
        out.push_back(message.substr(a + 1, b - a - 1));
        pos = b + 1;
    }
    return out;
}

nlohmann::json protocol_classify_error(const std::string& message) {
    const ErrorClass* c = classify_class(message);
    // fix_op is a const char*: compare as strings, not pointers.
    const std::string fix_op = c->fix_op;
    const std::vector<std::string> names = quoted_names(message);
    nlohmann::json fix_params = nlohmann::json::object();
    if (!names.empty()) {
        if (fix_op == "create") {
            fix_params["name"] = names[0];
        } else if (fix_op == "proto_lock" || fix_op == "proto_lease") {
            fix_params["action"] = "release";
            fix_params["owner"] = names[0];
            if (names.size() > 1) fix_params["scope"] = names[1];
        } else if (fix_op == "proto_readonly") {
            fix_params["action"] = "end";
            fix_params["session"] = names[0];
        } else if (fix_op == "proto_budget_plan" || fix_op == "decimate") {
            fix_params["mesh"] = names[0];
        } else if (fix_op == "proto_preconditions" || fix_op == "proto_fork") {
            fix_params["mesh"] = names[0];
        } else {
            fix_params["target"] = names[0];
        }
    }
    return {{"error", message}, {"class", c->klass}, {"code", c->code},
            {"retryable", c->retryable}, {"fix_op", c->fix_op},
            {"fix_params", fix_params}};
}

// Apply a batch of ops atomically on the live document. Two phases:
// first the whole sequence runs on a clone of the document (with
// preconditions checked as the sequence evolves, so a later op may
// depend on an earlier one — [create Cube, translate Cube] validates),
// and only if the clone run succeeds does the sequence run live. A
// live failure still rolls the scene (including protocol state),
// journal, and undo stack back to the state at entry. The caller's
// own undo entry (pushed by the dispatcher before dispatch) is
// preserved, so the dispatcher's failure pop still removes it; on
// success the inner undo entries are collapsed into the caller's
// entry, so the batch undoes as one step. Caller contract: invoked
// from a mutating op already dispatched through apply_op, so the
// outer undo entry already exists. Ops run twice (once on the clone,
// once live); file-writing ops therefore write twice with identical
// content.

// Propagate actor/session from a batch op into inner ops that lack them.
static void inherit_batch_context(nlohmann::json& inner, const nlohmann::json& batch) {
    if (!inner.contains("actor") && batch.contains("actor")) inner["actor"] = batch["actor"];
    if (!inner.contains("session") && batch.contains("session")) inner["session"] = batch["session"];
}

/// RAII journal silence for live inner applies: while held, apply_op
/// does not append journal entries. See Document::journal_suppress.
struct JournalSuppress {
    Document& doc;
    explicit JournalSuppress(Document& d) : doc(d) { ++doc.journal_suppress; }
    ~JournalSuppress() { --doc.journal_suppress; }
};

static BatchOutcome apply_batch_atomic(Document& doc, const nlohmann::json& ops,
                                       const nlohmann::json& batch_op,
                                       bool check_all_preconditions) {
    BatchOutcome out;
    if (!ops.is_array())
        return {false, 0, {{"index", -1}, {"kind", ""}, {"message", "ops must be an array"}},
                "ops must be an array"};
    // Phase 1: validate the whole sequence on a clone.
    {
        Document clone = clone_document(doc);
        for (size_t i = 0; i < ops.size(); ++i) {
            if (!ops[i].is_object()) {
                out.failed = {{"index", i}, {"kind", ""},
                              {"message", "op " + std::to_string(i) + " is not an object"}};
                out.message = out.failed["message"].get<std::string>();
                return out;
            }
            nlohmann::json inner = ops[i];
            inherit_batch_context(inner, batch_op);
            if (check_all_preconditions) {
                PreconditionReport pre = check_preconditions(clone.scene, inner);
                PreCheck failed;
                if (!preconditions_satisfied(pre, &failed)) {
                    out.failed = {{"index", i}, {"kind", op_kind(inner)}, {"message", failed.detail}};
                    out.message = failed.detail;
                    return out;
                }
            }
            OpResult r = apply_op(clone, inner);
            if (!r.ok) {
                out.failed = {{"index", i}, {"kind", op_kind(inner)}, {"message", r.message}};
                out.message = r.message;
                return out;
            }
        }
    }
    // Phase 2: apply live, with rollback on failure. The inners are
    // journal-silent: the wrapper's own journal entry is the record
    // of the whole batch (see Document::journal_suppress).
    const nlohmann::json snapshot = scene_to_json(doc.scene);
    const size_t journal_saved = doc.journal.size();
    const size_t undo_saved = doc.undo.size();
    int applied = 0;
    JournalSuppress silence(doc);
    for (size_t i = 0; i < ops.size(); ++i) {
        nlohmann::json inner = ops[i];
        if (!inner.is_object()) {
            out.failed = {{"index", i}, {"kind", ""}, {"message", "op " + std::to_string(i) + " is not an object"}};
            out.message = out.failed["message"].get<std::string>();
            break;
        }
        // Inner ops inherit the batch actor/session when they carry none,
        // so a batch submitted by alice runs as alice, not anonymous.
        inherit_batch_context(inner, batch_op);
        OpResult r = apply_op(doc, inner);
        if (!r.ok) {
            out.failed = {{"index", i},
                          {"kind", op_kind(inner)},
                          {"message", r.message}};
            out.message = r.message;
            break;
        }
        ++applied;
    }
    if (out.failed.is_null()) {
        // Success: collapse inner undo entries into the caller's entry.
        if (doc.undo.size() > undo_saved) doc.undo.resize(undo_saved);
        out.ok = true;
        out.applied = applied;
        out.message = "applied " + std::to_string(applied) + " op(s)";
        return out;
    }
    // Failure: roll the whole batch back.
    scene_from_json(snapshot, doc.scene);
    if (doc.journal.size() > journal_saved) doc.journal.resize(journal_saved);
    if (doc.undo.size() > undo_saved) doc.undo.resize(undo_saved);
    out.ok = false;
    out.applied = applied;
    return out;
}

// ---------------------------------------------------------------------------
// D01..D15
// ---------------------------------------------------------------------------

// D01 schema: JSON Schema for one op, generated from the live
// advertised op list at call time, plus coverage over the whole
// surface. Ops with a hand-written parameter table report
// parameter_coverage "full"; the rest report "generic" and say so.
ProtoResult proto_schema_op(const nlohmann::json& op) {
    if (!op.contains("name") || !op["name"].is_string())
        return fail("proto_schema: missing 'name' (the op name to describe)");
    const std::string name = op["name"].get<std::string>();
    const std::vector<std::string>& names = rpc::op_names();
    if (std::find(names.begin(), names.end(), name) == names.end())
        return fail("proto_schema: unknown op '" + name + "'");
    int full = 0;
    for (const std::string& n : names)
        if (schema_for_op(n).value("parameter_coverage", std::string("generic")) == "full")
            ++full;
    return ok_data({{"op", name},
                    {"schema", schema_for_op(name)},
                    {"coverage", {{"ops_with_tables", full},
                                  {"ops_generic", static_cast<int>(names.size()) - full},
                                  {"total_ops", static_cast<int>(names.size())}}}});
}

// D02 cap_negotiate: which of a caller's requested ops this engine
// supports, which are missing, and the nearest known op for each gap.
ProtoResult proto_capabilities_op(const nlohmann::json& op) {
    if (!op.contains("requested") || !op["requested"].is_array())
        return fail("proto_capabilities: missing 'requested' (array of op names)");
    const std::vector<std::string>& names = rpc::op_names();
    nlohmann::json supported = nlohmann::json::array();
    for (const std::string& n : names) supported.push_back(n);
    nlohmann::json missing = nlohmann::json::array();
    nlohmann::json suggestions = nlohmann::json::array();
    for (const auto& r : op["requested"]) {
        if (!r.is_string()) continue;
        const std::string name = r.get<std::string>();
        if (std::find(names.begin(), names.end(), name) != names.end()) continue;
        missing.push_back(name);
        const auto [suggestion, distance] = nearest_op(name);
        if (distance <= 3)
            suggestions.push_back({{"name", name}, {"suggestion", suggestion},
                                   {"distance", distance}});
    }
    return ok_data({{"supported", supported},
                    {"requested_count", static_cast<int>(op["requested"].size())},
                    {"supported_count", static_cast<int>(names.size())},
                    {"missing", missing},
                    {"suggestions", suggestions},
                    {"opset_hash", protocol_opset_hash()},
                    {"opset_ops", static_cast<int>(names.size())}});
}

// D03 gap_report: for each unknown op name, the nearest known op.
// Accepts an explicit "ops" array of names, a raw "message" to mine
// a quoted name from, or both.
ProtoResult proto_gap_op(const nlohmann::json& op) {
    nlohmann::json gaps = nlohmann::json::array();
    const std::vector<std::string>& names = rpc::op_names();
    auto add_name = [&](const std::string& name) {
        if (name.empty()) return;
        if (std::find(names.begin(), names.end(), name) != names.end()) return;
        const auto [suggestion, distance] = nearest_op(name);
        gaps.push_back({{"name", name}, {"suggestion", suggestion},
                        {"distance", distance}});
    };
    if (op.contains("ops") && op["ops"].is_array())
        for (const auto& n : op["ops"])
            if (n.is_string()) add_name(n.get<std::string>());
    if (op.contains("message") && op["message"].is_string())
        add_name(quoted_name(op["message"].get<std::string>()));
    if (gaps.empty())
        return fail("proto_gap: no unknown op name given (pass 'ops' or 'message')");
    return ok_data({{"gaps", gaps}, {"count", static_cast<int>(gaps.size())}});
}

// D04 transaction: all ops apply, or none do. The whole sequence is
// validated on a clone first, then applied live with rollback.
ProtoResult proto_transaction_op(Document& doc, const nlohmann::json& op) {
    if (!op.contains("ops") || !op["ops"].is_array())
        return fail("proto_transaction: missing 'ops' array");
    BatchOutcome r = apply_batch_atomic(doc, op["ops"], op, op.value("check_preconditions", true));
    if (!r.ok) {
        ProtoResult out = fail(r.message);
        out.data["failed"] = r.failed;
        out.data["applied_before_failure"] = r.applied;
        out.data["atomic"] = true;
        return out;
    }
    return ok_data({{"applied", r.applied}, {"atomic", true}, {"message", r.message},
                    {"mutated", r.applied > 0}});
}

// D05 dry_run: run the ops on a clone and report what would happen.
// File-writing ops are never executed, even in dry-run. The live
// scene is untouched; the result proves that with signatures.
ProtoResult proto_dry_run_op(Document& doc, const nlohmann::json& op) {
    if (!op.contains("ops") || !op["ops"].is_array())
        return fail("proto_dry_run: missing 'ops' array");
    const std::string sig_before = scene_signature(doc.scene).dump();
    Document clone = clone_document(doc);
    nlohmann::json results = nlohmann::json::array();
    int applied = 0;
    int skipped = 0;
    for (size_t i = 0; i < op["ops"].size(); ++i) {
        const nlohmann::json& raw = op["ops"][i];
        if (!raw.is_object()) {
            results.push_back({{"index", static_cast<int>(i)}, {"ok", false},
                               {"message", "op is not an object"}});
            continue;
        }
        nlohmann::json inner = raw;
        inherit_batch_context(inner, op);
        const std::string kind = op_kind(inner);
        if (is_file_writing_op(kind)) {
            ++skipped;
            results.push_back({{"index", static_cast<int>(i)}, {"kind", kind}, {"ok", true},
                               {"skipped", true},
                               {"message", "file-writing op '" + kind +
                                            "' is never executed by dry-run"}});
            continue;
        }
        PreconditionReport pre = check_preconditions(clone.scene, inner);
        PreCheck failed;
        if (!preconditions_satisfied(pre, &failed)) {
            results.push_back({{"index", static_cast<int>(i)}, {"kind", kind}, {"ok", false},
                               {"skipped", true}, {"message", failed.detail}});
            continue;
        }
        OpResult r = apply_op(clone, inner);
        nlohmann::json entry = {{"index", static_cast<int>(i)}, {"kind", kind},
                                {"ok", r.ok}, {"message", r.message}};
        if (r.ok) {
            ++applied;
            entry["metrics_after"] = scene_metrics(clone.scene);
            entry["signature_after"] = scene_signature(clone.scene).dump();
        }
        results.push_back(entry);
    }
    const std::string sig_after = scene_signature(doc.scene).dump();
    return ok_data({{"results", results},
                    {"applied", applied},
                    {"skipped", skipped},
                    {"live_unchanged", sig_before == sig_after},
                    {"metrics_after", scene_metrics(clone.scene)},
                    {"signature_after", scene_signature(clone.scene).dump()}});
}

// D06 idempotency: a key that was already applied is not applied
// twice. The key is the caller's "key" when given, else the
// canonical JSON of the inner op (which includes its actor, so the
// same op from two actors is two submissions). Keys live in
// protocol state, so they survive journal truncation and
// save/load; the stored receipt is returned on a duplicate. A
// duplicate changes nothing, so it reports mutated: false and the
// dispatcher pops its undo entry instead of advancing the tick.
ProtoResult proto_idempotency_op(Document& doc, const nlohmann::json& op) {
    if (!op.contains("inner") || !op["inner"].is_object())
        return fail("proto_idempotency: missing 'inner' object");
    nlohmann::json inner = op["inner"];
    inherit_batch_context(inner, op);
    const bool has_key = op.contains("key") && op["key"].is_string();
    const std::string key = has_key ? op["key"].get<std::string>() : inner.dump();
    ProtocolState& st = doc.scene.protocol;
    if (st.idempotency.contains(key)) {
        const nlohmann::json& stored = st.idempotency[key];
        return ok_data({{"duplicate", true}, {"applied", false}, {"key", key},
                        {"mutated", false},
                        {"receipt", stored.value("receipt", nlohmann::json::object())},
                        {"message", "key already applied; skipped"}});
    }
    OpResult r;
    {
        JournalSuppress silence(doc);
        r = apply_op(doc, inner);
    }
    if (!r.ok) return fail(r.message);
    // The inner op is journal-silent, so the proof of this application
    // is the wrapper's own journal entry, recorded at this index when
    // apply_op returns; "op" stays the inner op, which is the work
    // that ran (and what op_hash covers).
    nlohmann::json receipt = {
        {"journal_index", static_cast<int>(doc.journal.size())},
        {"op", inner},
        {"op_hash", prov_content_hash(inner)},
        {"scene_hash", scene_signature(doc.scene).dump()}};
    st.idempotency[key] = {{"receipt", receipt}, {"op", inner}};
    return ok_data({{"duplicate", false}, {"applied", true}, {"key", key},
                    {"mutated", true}, {"receipt", receipt},
                    {"result", {{"ok", r.ok}, {"message", r.message}, {"data", r.data}}},
                    {"message", "applied once"}});
}

// D07 preconditions: check an op's declared preconditions against the
// current scene without applying it.
ProtoResult proto_preconditions_op(const Scene& scene, const nlohmann::json& op) {
    if (!op.contains("inner") || !op["inner"].is_object())
        return fail("proto_preconditions: missing 'inner' object");
    PreconditionReport rep = check_preconditions(scene, op["inner"]);
    PreCheck failed;
    const bool ok = preconditions_satisfied(rep, &failed);
    const nlohmann::json checks = preconditions_json(rep)["checks"];
    std::string message;
    if (!rep.checked) message = "no preconditions declared for '" + op_kind(op["inner"]) + "'";
    else if (ok) message = "all preconditions satisfied";
    else message = failed.detail + " (fix: " + failed.fix_op + ")";
    return ok_data({{"op", op_kind(op["inner"])}, {"ok", ok}, {"message", message},
                    {"checked", rep.checked}, {"checks", checks}});
}

// D08 postconditions: apply the op on a clone and verify the declared
// postconditions on the result. The live scene is untouched.
ProtoResult proto_postconditions_op(Document& doc, const nlohmann::json& op) {
    if (!op.contains("inner") || !op["inner"].is_object())
        return fail("proto_postconditions: missing 'inner' object");
    PostconditionReport rep = check_postconditions(doc, op["inner"]);
    bool ok = rep.checked;
    std::string message;
    if (!rep.checked) message = "no postconditions declared for '" + op_kind(op["inner"]) + "'";
    nlohmann::json checks = nlohmann::json::array();
    for (const auto& c : rep.checks) {
        checks.push_back({{"name", c.name}, {"satisfied", c.satisfied}, {"detail", c.detail}});
        if (!c.satisfied) {
            ok = false;
            if (message.empty()) message = c.detail;
        }
    }
    if (ok && rep.checked) message = "all postconditions satisfied";
    return ok_data({{"op", op_kind(op["inner"])}, {"ok", ok}, {"message", message},
                    {"checked", rep.checked}, {"checks", checks}});
}

// D09 invariants: lint the live scene against the invariant set and
// report every check, pass or fail, with the locations that failed.
// "list" names the invariants; "check" with an "invariant" name
// runs one; the default lints them all.
ProtoResult proto_invariants_op(const Scene& scene, const nlohmann::json& op) {
    const std::vector<InvariantCheck> all = run_invariants(scene);
    const std::string action = op.value("action", std::string("lint"));
    if (action == "list") {
        nlohmann::json names = nlohmann::json::array();
        for (const auto& c : all) names.push_back(c.name);
        return ok_data({{"action", "list"}, {"invariants", names},
                        {"count", static_cast<int>(names.size())}});
    }
    std::vector<InvariantCheck> chosen = all;
    if (action == "check") {
        if (!op.contains("invariant") || !op["invariant"].is_string())
            return fail("proto_invariants: check needs an 'invariant' name");
        const std::string want = op["invariant"].get<std::string>();
        chosen.clear();
        for (const auto& c : all)
            if (c.name == want) chosen.push_back(c);
        if (chosen.empty())
            return fail("proto_invariants: unknown invariant '" + want + "'");
    } else if (action != "lint") {
        return fail("proto_invariants: unknown action '" + action + "' (lint, list, check)");
    }
    nlohmann::json checks = nlohmann::json::array();
    bool ok = true;
    for (const auto& c : chosen) {
        checks.push_back(invariant_json(c));
        if (!c.passed) ok = false;
    }
    return ok_data({{"ok", ok},
                    {"message", ok ? "all invariants hold" : "invariant violations found"},
                    {"checked", true}, {"checks", checks}});
}

// D10 readonly: mark a session read-only, end it, or list sessions.
// A read-only session's mutating ops are refused by the dispatcher
// (proto_readonly itself is exempt, so a session can end itself).
ProtoResult proto_readonly_op(Scene& scene, const nlohmann::json& op) {
    ProtocolState& st = scene.protocol;
    const std::string action = op.value("action", std::string("list"));
    if (action == "list") {
        nlohmann::json sessions = nlohmann::json::array();
        for (const auto& s : st.readonly_sessions) sessions.push_back(s);
        return ok_data({{"action", "list"}, {"sessions", sessions},
                        {"count", static_cast<int>(sessions.size())}});
    }
    if (!op.contains("session") || !op["session"].is_string())
        return fail("proto_readonly: missing 'session' (string id)");
    const std::string session = op["session"].get<std::string>();
    if (action == "start") {
        for (const auto& s : st.readonly_sessions)
            if (s.is_string() && s.get<std::string>() == session)
                return fail("proto_readonly: session '" + session + "' is already read-only");
        st.readonly_sessions.push_back(session);
        return ok_data({{"action", "start"}, {"session", session},
                        {"message", "session '" + session + "' is now read-only"}});
    }
    if (action == "end") {
        for (auto it = st.readonly_sessions.begin(); it != st.readonly_sessions.end(); ++it) {
            if (it->is_string() && it->get<std::string>() == session) {
                st.readonly_sessions.erase(it);
                return ok_data({{"action", "end"}, {"session", session},
                                {"message", "session '" + session + "' is writable again"}});
            }
        }
        return fail("proto_readonly: session '" + session + "' is not read-only");
    }
    return fail("proto_readonly: unknown action '" + action + "' (start, end, list)");
}

// D11 fork: branches as snapshots plus the ops applied while checked
// out. checkout saves the live scene under the branch being left.
// merge replays the source branch's ops onto the current branch
// atomically; a same-name mesh on both branches fails the merge with
// the conflicting op named, instead of silently resolving wrong.
ProtoResult proto_fork_op(Document& doc, const nlohmann::json& op) {
    ProtocolState& st = doc.scene.protocol;
    const std::string action = op.value("action", std::string("list"));
    if (action == "list") {
        nlohmann::json branches = nlohmann::json::array();
        for (auto it = st.branches.begin(); it != st.branches.end(); ++it) {
            const nlohmann::json& b = it.value();
            branches.push_back({{"name", it.key()},
                                {"ops", static_cast<int>(b.value("ops", nlohmann::json::array()).size())},
                                {"forked_at", b.value("forked_at", 0)},
                                {"current", it.key() == st.current_branch}});
        }
        return ok_data({{"action", "list"}, {"branches", branches},
                        {"current", st.current_branch},
                        {"count", static_cast<int>(branches.size())}});
    }
    if (!op.contains("branch") || !op["branch"].is_string())
        return fail("proto_fork: missing 'branch' (string name)");
    const std::string branch = op["branch"].get<std::string>();
    if (branch.empty() || (branch == "main" && action == "fork"))
        return fail("proto_fork: cannot fork a branch named 'main'");
    if (action == "fork") {
        if (st.branches.contains(branch))
            return fail("proto_fork: branch '" + branch + "' already exists");
        st.branches[branch] = {{"snapshot", snapshot_of(doc.scene)},
                               {"ops", nlohmann::json::array()},
                               {"forked_at", st.tick}};
        return ok_data({{"action", "fork"}, {"branch", branch},
                        {"forked_at", st.tick},
                        {"message", "branch '" + branch + "' forked at tick " + std::to_string(st.tick)}});
    }
    if (action == "checkout") {
        if (branch == st.current_branch)
            return ok_data({{"action", "checkout"}, {"branch", branch},
                            {"mutated", false},
                            {"message", "already on branch '" + branch + "'"}});
        if (!st.branches.contains(branch))
            return fail("proto_fork: no branch '" + branch + "' (fix: proto_fork fork '" + branch + "')");
        const nlohmann::json target = st.branches[branch];
        if (target.value("snapshot", nlohmann::json()).is_null())
            return fail("proto_fork: branch '" + branch + "' has no snapshot to check out");
        // Save the live scene under the branch being left.
        st.branches[st.current_branch]["snapshot"] = snapshot_of(doc.scene);
        restore_snapshot(doc, target["snapshot"]);
        st.current_branch = branch;
        return ok_data({{"action", "checkout"}, {"branch", branch},
                        {"message", "checked out branch '" + branch + "'"}});
    }
    if (action == "merge") {
        if (branch == st.current_branch)
            return fail("proto_fork: cannot merge a branch into itself");
        if (!st.branches.contains(branch))
            return fail("proto_fork: no branch '" + branch + "'");
        const nlohmann::json& src = st.branches[branch];
        const nlohmann::json& ops = src.value("ops", nlohmann::json::array());
        if (ops.empty())
            return ok_data({{"action", "merge"}, {"branch", branch}, {"applied", 0},
                            {"mutated", false},
                            {"message", "branch '" + branch + "' has no ops to merge"}});
        // Replay on a clone first happens inside apply_batch_atomic;
        // the live replay is atomic, so a conflicting op fails the
        // whole merge instead of leaving a half-merged scene.
        // Preconditions ARE enforced here: that is what makes a
        // same-name collision fail (the create's name_free check)
        // instead of silently deduping to Shared_2.
        BatchOutcome r = apply_batch_atomic(doc, ops, op, true);
        if (!r.ok) {
            ProtoResult out = fail("merge failed: " + r.message);
            out.data["failed"] = r.failed;
            out.data["applied_before_failure"] = r.applied;
            out.data["branch"] = branch;
            return out;
        }
        return ok_data({{"action", "merge"}, {"branch", branch}, {"applied", r.applied},
                        {"message", "merged " + std::to_string(r.applied) + " op(s) from '" + branch + "'"}});
    }
    if (action == "delete") {
        if (branch == st.current_branch)
            return fail("proto_fork: cannot delete the current branch '" + branch + "'");
        if (!st.branches.contains(branch))
            return fail("proto_fork: no branch '" + branch + "'");
        st.branches.erase(branch);
        return ok_data({{"action", "delete"}, {"branch", branch},
                        {"message", "branch '" + branch + "' deleted"}});
    }
    return fail("proto_fork: unknown action '" + action + "' (fork, checkout, merge, delete, list)");
}

// D12 lock: exclusive write locks on the whole scene or one named
// target. The dispatcher refuses mutating ops from anyone but the
// owner; lock management ops are subject to the same check, so only
// the owner can release.
ProtoResult proto_lock_op(Scene& scene, const nlohmann::json& op) {
    ProtocolState& st = scene.protocol;
    const std::string action = op.value("action", std::string("list"));
    if (action == "list") {
        nlohmann::json locks = nlohmann::json::array();
        for (const auto& l : st.locks) locks.push_back(l);
        return ok_data({{"action", "list"}, {"locks", locks},
                        {"count", static_cast<int>(locks.size())}});
    }
    if (!op.contains("owner") || !op["owner"].is_string())
        return fail("proto_lock: missing 'owner' (actor name)");
    const std::string owner = op["owner"].get<std::string>();
    const std::string scope = op.value("scope", std::string("scene"));
    if (action == "acquire") {
        for (const auto& l : st.locks) {
            if (!l.is_object()) continue;
            if (l.value("scope", std::string("scene")) == scope) {
                if (l.value("owner", std::string("")) == owner)
                    return fail("proto_lock: '" + owner + "' already holds the lock on '" + scope + "'");
                return fail("proto_lock: scope '" + scope + "' is already locked by '" +
                            l.value("owner", std::string("")) + "'");
            }
        }
        st.locks.push_back({{"owner", owner}, {"scope", scope}, {"tick", st.tick}});
        return ok_data({{"action", "acquire"}, {"owner", owner}, {"scope", scope},
                        {"message", "lock acquired by '" + owner + "' on '" + scope + "'"}});
    }
    if (action == "release") {
        for (auto it = st.locks.begin(); it != st.locks.end(); ++it) {
            if (!it->is_object()) continue;
            if (it->value("scope", std::string("scene")) == scope &&
                it->value("owner", std::string("")) == owner) {
                st.locks.erase(it);
                return ok_data({{"action", "release"}, {"owner", owner}, {"scope", scope},
                                {"message", "lock released by '" + owner + "' on '" + scope + "'"}});
            }
        }
        return fail("proto_lock: no lock on '" + scope + "' held by '" + owner + "'");
    }
    return fail("proto_lock: unknown action '" + action + "' (acquire, release, list)");
}

// D13 lease: time-boxed write leases, TTL in ticks (ops), not seconds.
// Expired leases do not block; renew extends from the current tick.
ProtoResult proto_lease_op(Scene& scene, const nlohmann::json& op) {
    ProtocolState& st = scene.protocol;
    const std::string action = op.value("action", std::string("list"));
    if (action == "list") {
        nlohmann::json leases = nlohmann::json::array();
        for (const auto& l : st.leases) {
            nlohmann::json entry = l;
            entry["expired"] = l.value("expires_tick", 0ULL) <= st.tick;
            leases.push_back(entry);
        }
        return ok_data({{"action", "list"}, {"leases", leases},
                        {"count", static_cast<int>(leases.size())}, {"tick", st.tick}});
    }
    if (!op.contains("owner") || !op["owner"].is_string())
        return fail("proto_lease: missing 'owner' (actor name)");
    const std::string owner = op["owner"].get<std::string>();
    const std::string scope = op.value("scope", std::string("scene"));
    if (action == "acquire") {
        const uint64_t ttl = op.value("ttl", 10ULL);
        if (ttl == 0) return fail("proto_lease: ttl must be at least 1 tick");
        for (const auto& l : st.leases) {
            if (!l.is_object()) continue;
            if (l.value("scope", std::string("scene")) != scope) continue;
            if (l.value("expires_tick", 0ULL) <= st.tick) continue;  // expired: free
            if (l.value("owner", std::string("")) == owner)
                return fail("proto_lease: '" + owner + "' already holds a live lease on '" + scope + "'");
            return fail("proto_lease: scope '" + scope + "' is leased by '" +
                        l.value("owner", std::string("")) + "' until tick " +
                        std::to_string(l.value("expires_tick", 0ULL)));
        }
        const uint64_t expires = st.tick + ttl;
        st.leases.push_back({{"owner", owner}, {"scope", scope},
                             {"acquired_tick", st.tick}, {"expires_tick", expires},
                             {"ttl", ttl}});
        return ok_data({{"action", "acquire"}, {"owner", owner}, {"scope", scope},
                        {"expires_tick", expires}, {"tick", st.tick},
                        {"message", "lease acquired by '" + owner + "' on '" + scope +
                                     "' until tick " + std::to_string(expires)}});
    }
    if (action == "release") {
        for (auto it = st.leases.begin(); it != st.leases.end(); ++it) {
            if (!it->is_object()) continue;
            if (it->value("scope", std::string("scene")) == scope &&
                it->value("owner", std::string("")) == owner) {
                st.leases.erase(it);
                return ok_data({{"action", "release"}, {"owner", owner}, {"scope", scope},
                                {"message", "lease released by '" + owner + "' on '" + scope + "'"}});
            }
        }
        return fail("proto_lease: no lease on '" + scope + "' held by '" + owner + "'");
    }
    if (action == "renew") {
        const uint64_t ttl = op.value("ttl", 10ULL);
        if (ttl == 0) return fail("proto_lease: ttl must be at least 1 tick");
        for (auto& l : st.leases) {
            if (!l.is_object()) continue;
            if (l.value("scope", std::string("scene")) == scope &&
                l.value("owner", std::string("")) == owner) {
                const uint64_t expires = st.tick + ttl;
                l["expires_tick"] = expires;
                l["ttl"] = ttl;
                return ok_data({{"action", "renew"}, {"owner", owner}, {"scope", scope},
                                {"expires_tick", expires}, {"tick", st.tick},
                                {"message", "lease renewed by '" + owner + "' on '" + scope +
                                             "' until tick " + std::to_string(expires)}});
            }
        }
        return fail("proto_lease: no lease on '" + scope + "' held by '" + owner + "'");
    }
    return fail("proto_lease: unknown action '" + action + "' (acquire, release, renew, list)");
}

// D14 cost_estimate: the static cost model over one op or a plan
// array. Unknown ops report "known": false instead of a made-up
// number; the plan form returns per-op estimates plus totals.
ProtoResult proto_cost_estimate_op(const Scene& scene, const nlohmann::json& op) {
    if (op.contains("ops") && op["ops"].is_array())
        return ok_data(estimate_ops(scene, op["ops"]));
    if (!op.contains("inner") || !op["inner"].is_object())
        return fail("proto_cost_estimate: pass 'inner' (one op object) or 'ops' (array)");
    return ok_data(estimate_op(scene, op["inner"]));
}

// Find a mesh by name; null when absent.
static const Mesh* find_mesh(const Scene& s, const std::string& name) {
    for (const Mesh& m : s.meshes)
        if (m.name == name) return &m;
    // A created mesh is named by its primitive ("Sphere") while its
    // node carries the name the caller gave ("Ball"). The caller knows
    // the node name, so fall back to the mesh behind a node of that
    // name — the same resolution the rest of the engine uses.
    for (const Node& n : s.nodes)
        if (n.type == NodeType::Mesh && n.name == name && n.mesh >= 0 &&
            n.mesh < static_cast<int>(s.meshes.size()))
            return &s.meshes[static_cast<size_t>(n.mesh)];
    return nullptr;
}

// The node name for a mesh: decimate is selection-based, so a plan
// that decimates a named mesh must select its node first. Empty when
// the mesh has no node (it was never added to the scene graph).
static std::string node_name_for_mesh(const Scene& s, const std::string& mesh_name) {
    const Mesh* m = find_mesh(s, mesh_name);
    if (!m) return "";
    const int idx = static_cast<int>(m - s.meshes.data());
    for (const Node& n : s.nodes) {
        if (n.type == NodeType::Mesh && n.mesh == idx) return n.name;
    }
    return "";
}

struct SolveResult {
    bool achievable = false;
    float ratio = 0.5f;
    uint64_t predicted_faces = 0;
    std::string reason;
};

// Bisect the decimate ratio that lands a mesh on a target face
// count. Each probe applies decimate on a clone and measures the
// real result, so the answer is a measurement, not the ratio
// formula. Prefers the gentlest ratio that lands at or under the
// target; reports the closest miss when no probe gets under it.
static SolveResult solve_decimate_ratio(Document& doc, const std::string& mesh_name,
                                        uint64_t target) {
    SolveResult out;
    const Mesh* m = find_mesh(doc.scene, mesh_name);
    if (!m) {
        out.reason = "no mesh '" + mesh_name + "'";
        return out;
    }
    const uint64_t current = static_cast<uint64_t>(mesh_triangles(*m));
    if (target >= current) {
        out.achievable = true;
        out.ratio = 1.0f;
        out.predicted_faces = current;
        out.reason = "already within budget";
        return out;
    }
    // decimate refuses meshes under 4 faces, so no ratio can reach
    // a target below that floor.
    if (target < 4) {
        out.reason = "target below the decimate floor of 4 faces";
        return out;
    }
    float lo = 0.01f, hi = 0.99f;
    bool have_under = false;
    float under_ratio = 0.5f;
    uint64_t under_faces = 0;
    float best_ratio = 0.5f;
    uint64_t best_faces = current;
    uint64_t best_gap = current;
    // decimate acts on the selection, so each probe selects the
    // mesh's node first; the "mesh" field documents the target for
    // the cost estimator, which does read it.
    const std::string node_name = node_name_for_mesh(doc.scene, mesh_name);
    if (node_name.empty()) {
        out.reason = "mesh '" + mesh_name + "' has no node to select";
        return out;
    }
    for (int iter = 0; iter < 8; ++iter) {
        const float ratio = (lo + hi) / 2.0f;
        Document clone = clone_document(doc);
        OpResult rs = apply_op(clone, {{"op", "select"}, {"target", node_name}});
        if (!rs.ok) {
            out.reason = "cannot select mesh '" + mesh_name + "': " + rs.message;
            return out;
        }
        OpResult r = apply_op(clone, {{"op", "decimate"}, {"mesh", mesh_name}, {"ratio", ratio}});
        if (!r.ok) {
            hi = ratio;  // too aggressive for this mesh; try gentler
            continue;
        }
        const Mesh* after = find_mesh(clone.scene, mesh_name);
        if (!after) {
            out.reason = "decimate removed the mesh on a probe";
            return out;
        }
        const uint64_t faces = static_cast<uint64_t>(mesh_triangles(*after));
        const uint64_t gap = faces > target ? faces - target : target - faces;
        if (gap < best_gap) {
            best_gap = gap;
            best_ratio = ratio;
            best_faces = faces;
        }
        if (faces == target) {
            have_under = true;
            under_ratio = ratio;
            under_faces = faces;
            break;
        }
        if (faces > target) {
            hi = ratio;
        } else {
            lo = ratio;
            // Under target: the gentlest such ratio is the best plan.
            if (!have_under || ratio > under_ratio) {
                have_under = true;
                under_ratio = ratio;
                under_faces = faces;
            }
        }
    }
    if (have_under) {
        out.achievable = true;
        out.ratio = under_ratio;
        out.predicted_faces = under_faces;
        out.reason = "ratio measured on a clone";
        return out;
    }
    out.achievable = false;
    out.ratio = best_ratio;
    out.predicted_faces = best_faces;
    out.reason = "closest decimation reaches " + std::to_string(best_faces) +
                 " faces, still over target " + std::to_string(target);
    return out;
}

// D15 budget_plan: build a plan that brings a mesh inside a triangle
// budget (and the scene inside a texture-bytes budget), then verify
// the plan on a clone before reporting it. A plan is only returned
// when the clone run proves it fits.
ProtoResult proto_budget_plan_op(Document& doc, const nlohmann::json& op) {
    if (!op.contains("mesh") || !op["mesh"].is_string())
        return fail("proto_budget_plan: missing 'mesh' (mesh name)");
    const std::string mesh_name = op["mesh"].get<std::string>();
    const Mesh* mesh = find_mesh(doc.scene, mesh_name);
    if (!mesh) return fail("proto_budget_plan: no mesh '" + mesh_name + "'");
    const uint64_t max_tris = op.value("max_tris", 0ULL);
    if (max_tris == 0) return fail("proto_budget_plan: missing 'max_tris' (positive triangle budget)");
    const uint64_t current = static_cast<uint64_t>(mesh_triangles(*mesh));
    nlohmann::json plan = nlohmann::json::array();
    bool fits = true;
    std::string reason;
    uint64_t predicted = current;
    if (current > max_tris) {
        SolveResult solved = solve_decimate_ratio(doc, mesh_name, max_tris);
        if (!solved.achievable) {
            fits = false;
            reason = "mesh '" + mesh_name + "' cannot reach " + std::to_string(max_tris) +
                     " triangles: " + solved.reason;
        } else {
            // decimate acts on the selection, so the plan selects the
            // mesh's node first; the "mesh" field stays on the
            // decimate for the cost estimator.
            const std::string node_name = node_name_for_mesh(doc.scene, mesh_name);
            if (node_name.empty()) {
                fits = false;
                reason = "mesh '" + mesh_name + "' has no node to select";
            } else {
                plan.push_back({{"op", "select"}, {"target", node_name}});
                plan.push_back({{"op", "decimate"}, {"mesh", mesh_name}, {"ratio", solved.ratio}});
                predicted = solved.predicted_faces;
            }
        }
    }
    // Texture budget: sum the encoded bytes of every texture in the scene.
    uint64_t texture_bytes = 0;
    for (const auto& t : doc.scene.textures) texture_bytes += t.bytes.size();
    const uint64_t max_texture_bytes = op.value("max_texture_bytes", 0ULL);
    bool texture_fits = true;
    if (max_texture_bytes > 0 && texture_bytes > max_texture_bytes) {
        texture_fits = false;
        fits = false;
        reason = "texture budget exceeded: " + std::to_string(texture_bytes) + " bytes over " +
                 std::to_string(max_texture_bytes) + " (no texture downscale op exists yet)";
    }
    if (fits && !plan.empty()) {
        // Verify the plan on a clone before reporting it, with
        // preconditions enforced: a plan that stopped being applicable
        // between solve and verify must fail here, not be reported.
        Document clone = clone_document(doc);
        BatchOutcome r = apply_batch_atomic(clone, plan, op, true);
        if (!r.ok) {
            fits = false;
            reason = "plan failed on a clone: " + r.message;
        } else {
            const Mesh* after = find_mesh(clone.scene, mesh_name);
            if (!after) {
                fits = false;
                reason = "plan removed the mesh on a clone";
            } else {
                predicted = static_cast<uint64_t>(mesh_triangles(*after));
                if (predicted > max_tris) {
                    fits = false;
                    reason = "plan verified on a clone but still over budget: " +
                             std::to_string(predicted) + " faces over " +
                             std::to_string(max_tris);
                }
            }
        }
    }
    return ok_data({{"mesh", mesh_name},
                    {"current_tris", current},
                    {"max_tris", max_tris},
                    {"predicted_tris", predicted},
                    {"fits", fits},
                    {"plan", plan},
                    {"texture_bytes", texture_bytes},
                    {"texture_budget", max_texture_bytes},
                    {"texture_fits", texture_fits},
                    {"reason", reason}});
}

// ---------------------------------------------------------------------------
// D16..D30
// ---------------------------------------------------------------------------

// D16 constraint_solve: solve for decimate ratios across several
// meshes that satisfy a total triangle budget (plus per-mesh caps
// when given). Targets are allocated proportionally to current size,
// each mesh is solved by measurement on a clone, and the whole plan
// is verified on a clone before it is reported.
ProtoResult proto_constraint_solve_op(Document& doc, const nlohmann::json& op) {
    if (!op.contains("meshes") || !op["meshes"].is_array())
        return fail("proto_constraint_solve: missing 'meshes' (array of {name, max_tris?})");
    const uint64_t total_budget = op.value("total_tris", 0ULL);
    if (total_budget == 0)
        return fail("proto_constraint_solve: missing 'total_tris' (positive triangle budget)");
    struct Target {
        std::string name;
        uint64_t current = 0;
        uint64_t target = 0;
        bool has_cap = false;
        uint64_t cap = 0;
    };
    std::vector<Target> targets;
    uint64_t current_total = 0;
    for (const auto& entry : op["meshes"]) {
        if (!entry.is_object() || !entry.contains("name") || !entry["name"].is_string())
            return fail("proto_constraint_solve: each mesh entry needs a 'name'");
        const std::string name = entry["name"].get<std::string>();
        const Mesh* m = find_mesh(doc.scene, name);
        if (!m) return fail("proto_constraint_solve: no mesh '" + name + "'");
        Target t;
        t.name = name;
        t.current = static_cast<uint64_t>(mesh_triangles(*m));
        const uint64_t cap = entry.value("max_tris", 0ULL);
        if (cap > 0) {
            t.has_cap = true;
            t.cap = cap;
        }
        targets.push_back(t);
        current_total += t.current;
    }
    nlohmann::json plan = nlohmann::json::array();
    nlohmann::json per_mesh = nlohmann::json::array();
    bool solved = true;
    std::string reason;
    if (current_total <= total_budget) {
        for (const auto& t : targets)
            per_mesh.push_back({{"mesh", t.name}, {"current", t.current},
                                {"target", t.current}, {"ratio", 1.0},
                                {"predicted", t.current}, {"achievable", true}});
        return ok_data({{"solved", true}, {"plan", plan}, {"achieved_tris", current_total},
                        {"total_tris", total_budget},
                        {"per_mesh", per_mesh},
                        {"reason", "already within budget; no ops needed"}});
    }
    // Allocate the budget proportionally to current size, honouring
    // per-mesh caps (a capped mesh takes at most its cap; the rest
    // of the budget is shared by the uncapped meshes).
    uint64_t remaining = total_budget;
    uint64_t uncapped_total = 0;
    for (auto& t : targets) {
        if (t.has_cap && t.cap < t.current) {
            t.target = t.cap;
            remaining -= std::min(remaining, t.cap);
        } else if (t.has_cap) {
            t.target = t.current;
            remaining -= std::min(remaining, t.current);
        } else {
            uncapped_total += t.current;
        }
    }
    for (auto& t : targets) {
        if (t.has_cap) continue;
        if (uncapped_total == 0) t.target = t.current;
        else t.target = static_cast<uint64_t>(std::llround(
            static_cast<double>(remaining) * static_cast<double>(t.current) /
            static_cast<double>(uncapped_total)));
        if (t.target == 0) t.target = std::min<uint64_t>(t.current, 4);
    }
    uint64_t achieved = 0;
    for (const auto& t : targets) {
        if (t.target >= t.current) {
            per_mesh.push_back({{"mesh", t.name}, {"current", t.current},
                                {"target", t.target}, {"ratio", 1.0},
                                {"predicted", t.current}, {"achievable", true}});
            achieved += t.current;
            continue;
        }
        SolveResult s = solve_decimate_ratio(doc, t.name, t.target);
        nlohmann::json entry = {{"mesh", t.name}, {"current", t.current},
                                {"target", t.target}, {"ratio", s.ratio},
                                {"predicted", s.predicted_faces},
                                {"achievable", s.achievable},
                                {"reason", s.reason}};
        per_mesh.push_back(entry);
        achieved += s.predicted_faces;
        if (s.achievable) {
            // decimate acts on the selection: select the mesh's node
            // first, exactly as the budget plan does.
            const std::string node_name = node_name_for_mesh(doc.scene, t.name);
            if (node_name.empty()) {
                solved = false;
                reason = "mesh '" + t.name + "' has no node to select";
            } else {
                plan.push_back({{"op", "select"}, {"target", node_name}});
                plan.push_back({{"op", "decimate"}, {"mesh", t.name}, {"ratio", s.ratio}});
            }
        } else {
            solved = false;
            reason = "mesh '" + t.name + "': " + s.reason;
        }
    }
    if (solved) {
        // Verify the whole plan on a clone before reporting it, with
        // preconditions enforced (same reason as the budget plan).
        Document clone = clone_document(doc);
        BatchOutcome r = apply_batch_atomic(clone, plan, op, true);
        if (!r.ok) {
            solved = false;
            reason = "plan failed on a clone: " + r.message;
        } else {
            uint64_t measured = 0;
            for (const auto& t : targets) {
                const Mesh* after = find_mesh(clone.scene, t.name);
                if (!after) {
                    solved = false;
                    reason = "plan removed mesh '" + t.name + "' on a clone";
                    break;
                }
                measured += static_cast<uint64_t>(mesh_triangles(*after));
            }
            if (solved) {
                achieved = measured;
                if (achieved > total_budget) {
                    solved = false;
                    reason = "plan verified on a clone but still over budget: " +
                             std::to_string(achieved) + " over " +
                             std::to_string(total_budget);
                }
            }
        }
    }
    return ok_data({{"solved", solved}, {"plan", plan}, {"achieved_tris", achieved},
                    {"total_tris", total_budget},
                    {"per_mesh", per_mesh}, {"reason", reason}});
}

// Read/write sets for one op, for the parallel partitioner. A target
// is "target", "mesh" or "name", in that order; boolean-style ops
// also read their second operand. File-writing ops read the whole
// scene ("__scene__") and write their path; proto ops touch protocol
// state and recurse into their inner ops.
static void op_rw(const nlohmann::json& op, std::set<std::string>& reads,
                  std::set<std::string>& writes) {
    const std::string kind = op_kind(op);
    if (kind.rfind("proto_", 0) == 0) {
        reads.insert("__protocol__");
        writes.insert("__protocol__");
        if (op.contains("ops") && op["ops"].is_array())
            for (const auto& inner : op["ops"]) op_rw(inner, reads, writes);
        return;
    }
    if (is_file_writing_op(kind)) {
        reads.insert("__scene__");
        writes.insert("__file__:" + op.value("path", std::string("")));
        return;
    }
    std::string target;
    if (op.contains("target") && op["target"].is_string()) target = op["target"].get<std::string>();
    else if (op.contains("mesh") && op["mesh"].is_string()) target = op["mesh"].get<std::string>();
    else if (op.contains("name") && op["name"].is_string()) target = op["name"].get<std::string>();
    std::string other;
    for (const char* k : {"other", "operand", "operand_b", "mesh_b"}) {
        if (op.contains(k) && op[k].is_string()) {
            other = op[k].get<std::string>();
            break;
        }
    }
    if (!target.empty()) {
        reads.insert(target);
        writes.insert(target);
    }
    if (!other.empty()) reads.insert(other);
    // "create" writes a new name and reads nothing; undo/redo and
    // "new" touch the whole document.
    if (kind == "create") reads.erase(target);
    if (kind == "new" || kind == "undo" || kind == "redo") {
        reads.insert("__scene__");
        writes.insert("__scene__");
    }
}

// D17 parallel_partition: split ops into provably independent sets
// by greedy list-colouring on the read/write conflict graph. Two ops
// conflict when one writes something the other reads or writes, or
// when one reads the whole scene while the other writes anything.
// Ops inside one partition are independent; partitions run in order.
ProtoResult proto_parallel_partition_op(const nlohmann::json& op) {
    if (!op.contains("ops") || !op["ops"].is_array())
        return fail("proto_parallel_partition: missing 'ops' array");
    const nlohmann::json& ops = op["ops"];
    struct OpRW {
        std::set<std::string> reads;
        std::set<std::string> writes;
    };
    std::vector<OpRW> rw(ops.size());
    for (size_t i = 0; i < ops.size(); ++i) {
        if (!ops[i].is_object()) continue;
        op_rw(ops[i], rw[i].reads, rw[i].writes);
    }
    auto conflicts = [&](size_t a, size_t b) {
        const OpRW& A = rw[a];
        const OpRW& B = rw[b];
        for (const auto& w : A.writes)
            if (B.reads.count(w) || B.writes.count(w)) return true;
        for (const auto& w : B.writes)
            if (A.reads.count(w) || A.writes.count(w)) return true;
        if (A.reads.count("__scene__") && !B.writes.empty()) return true;
        if (B.reads.count("__scene__") && !A.writes.empty()) return true;
        return false;
    };
    std::vector<std::vector<int>> partitions;
    std::vector<int> assignment(ops.size(), -1);
    for (size_t i = 0; i < ops.size(); ++i) {
        int placed = -1;
        for (size_t p = 0; p < partitions.size(); ++p) {
            bool ok = true;
            for (int j : partitions[p]) {
                if (conflicts(i, static_cast<size_t>(j))) {
                    ok = false;
                    break;
                }
            }
            if (ok) {
                placed = static_cast<int>(p);
                break;
            }
        }
        if (placed < 0) {
            placed = static_cast<int>(partitions.size());
            partitions.push_back({});
        }
        partitions[static_cast<size_t>(placed)].push_back(static_cast<int>(i));
        assignment[i] = placed;
    }
    nlohmann::json out_partitions = nlohmann::json::array();
    for (const auto& p : partitions) {
        nlohmann::json part = nlohmann::json::array();
        for (int idx : p) part.push_back(idx);
        out_partitions.push_back(part);
    }
    nlohmann::json per_op = nlohmann::json::array();
    for (size_t i = 0; i < ops.size(); ++i) {
        nlohmann::json reads = nlohmann::json::array();
        for (const auto& r : rw[i].reads) reads.push_back(r);
        nlohmann::json writes = nlohmann::json::array();
        for (const auto& w : rw[i].writes) writes.push_back(w);
        per_op.push_back({{"index", static_cast<int>(i)},
                          {"kind", ops[i].is_object() ? op_kind(ops[i]) : std::string("")},
                          {"partition", assignment[i]},
                          {"reads", reads}, {"writes", writes}});
    }
    return ok_data({{"partitions", out_partitions},
                    {"count", static_cast<int>(partitions.size())},
                    {"parallelizable", partitions.size() > 1},
                    {"per_op", per_op}});
}

// D18 partial_failure: apply a batch non-atomically and report what
// applied before the first failure and what failed. Failed ops do
// not roll back the ops that already applied; each failure is
// classified with its fix op.
ProtoResult proto_partial_failure_op(Document& doc, const nlohmann::json& op) {
    if (!op.contains("ops") || !op["ops"].is_array())
        return fail("proto_partial_failure: missing 'ops' array");
    nlohmann::json applied = nlohmann::json::array();
    nlohmann::json failed = nlohmann::json::array();
    int applied_count = 0;
    JournalSuppress silence(doc);
    for (size_t i = 0; i < op["ops"].size(); ++i) {
        if (!op["ops"][i].is_object()) {
            failed.push_back({{"index", static_cast<int>(i)}, {"kind", ""},
                              {"message", "op is not an object"},
                              {"classification", protocol_classify_error("op is not an object")}});
            continue;
        }
        nlohmann::json inner = op["ops"][i];
        inherit_batch_context(inner, op);
        OpResult r = apply_op(doc, inner);
        if (r.ok) {
            ++applied_count;
            applied.push_back(static_cast<int>(i));
        } else {
            failed.push_back({{"index", static_cast<int>(i)}, {"kind", op_kind(inner)},
                              {"message", r.message},
                              {"classification", protocol_classify_error(r.message)}});
        }
    }
    return ok_data({{"applied", applied}, {"applied_count", applied_count},
                    {"failed", failed}, {"failed_count", static_cast<int>(failed.size())},
                    {"total", static_cast<int>(op["ops"].size())},
                    {"partial", !failed.empty()},
                    {"mutated", applied_count > 0}});
}

// Find a stored record (checkpoint/job/plan) by id; null when absent.
static nlohmann::json* find_record(nlohmann::json& records, const std::string& id) {
    if (!records.is_array()) return nullptr;
    for (auto& rec : records) {
        if (rec.is_object() && rec.value("id", std::string("")) == id) return &rec;
    }
    return nullptr;
}

// Apply ops sequentially from a start index, recording progress.
// Used by checkpoint apply/resume and job step: progress stays
// applied on failure, so the batch is resumable.
static void apply_sequential(Document& doc, const nlohmann::json& ops, size_t start,
                             size_t max_steps, int& applied_out,
                             nlohmann::json& failed_out) {
    applied_out = 0;
    failed_out = nullptr;
    size_t steps = 0;
    JournalSuppress silence(doc);
    for (size_t i = start; i < ops.size() && steps < max_steps; ++i, ++steps) {
        if (!ops[i].is_object()) {
            failed_out = {{"index", static_cast<int>(i)}, {"kind", ""},
                          {"message", "op is not an object"}};
            return;
        }
        OpResult r = apply_op(doc, ops[i]);
        if (!r.ok) {
            failed_out = {{"index", static_cast<int>(i)}, {"kind", op_kind(ops[i])},
                          {"message", r.message},
                          {"classification", protocol_classify_error(r.message)}};
            return;
        }
        ++applied_out;
    }
}

// D19 checkpoint: resumable batches. create stores the ops plus a
// snapshot of the scene; apply runs from the start; a failure pauses
// the batch with progress kept; resume continues from where it
// stopped; restart restores the snapshot and resets progress.
ProtoResult proto_checkpoint_op(Document& doc, const nlohmann::json& op) {
    ProtocolState& st = doc.scene.protocol;
    const std::string action = op.value("action", std::string("list"));
    if (action == "list") {
        nlohmann::json list = nlohmann::json::array();
        for (const auto& cp : st.checkpoints) {
            if (!cp.is_object()) continue;
            list.push_back({{"id", cp.value("id", std::string(""))},
                            {"ops", static_cast<int>(cp.value("ops", nlohmann::json::array()).size())},
                            {"applied", cp.value("applied", 0)},
                            {"status", cp.value("status", std::string(""))}});
        }
        return ok_data({{"action", "list"}, {"checkpoints", list},
                        {"count", static_cast<int>(list.size())}});
    }
    if (action == "create") {
        if (!op.contains("ops") || !op["ops"].is_array())
            return fail("proto_checkpoint: create needs an 'ops' array");
        const std::string id = op.contains("id") && op["id"].is_string() &&
                                       !op["id"].get<std::string>().empty()
                                   ? op["id"].get<std::string>()
                                   : "cp" + std::to_string(st.next_cp++);
        if (find_record(st.checkpoints, id))
            return fail("proto_checkpoint: checkpoint '" + id + "' already exists");
        st.checkpoints.push_back({{"id", id}, {"ops", op["ops"]}, {"applied", 0},
                                  {"snapshot", snapshot_of(doc.scene)},
                                  {"status", "created"}, {"failed", nullptr}});
        return ok_data({{"action", "create"}, {"id", id},
                        {"ops", static_cast<int>(op["ops"].size())},
                        {"message", "checkpoint '" + id + "' created"}});
    }
    if (!op.contains("id") || !op["id"].is_string())
        return fail("proto_checkpoint: missing 'id'");
    const std::string id = op["id"].get<std::string>();
    nlohmann::json* cp = find_record(st.checkpoints, id);
    if (!cp) return fail("proto_checkpoint: no checkpoint '" + id + "'");
    if (action == "status") {
        return ok_data({{"action", "status"}, {"id", id},
                        {"ops", static_cast<int>(cp->value("ops", nlohmann::json::array()).size())},
                        {"applied", cp->value("applied", 0)},
                        {"status", cp->value("status", std::string(""))},
                        {"failed", cp->value("failed", nlohmann::json())}});
    }
    if (action == "delete") {
        st.checkpoints.erase(std::remove_if(st.checkpoints.begin(), st.checkpoints.end(),
                                            [&](const nlohmann::json& r) {
                                                return r.is_object() &&
                                                       r.value("id", std::string("")) == id;
                                            }),
                             st.checkpoints.end());
        return ok_data({{"action", "delete"}, {"id", id},
                        {"message", "checkpoint '" + id + "' deleted"}});
    }
    if (action == "restart") {
        if (cp->value("snapshot", nlohmann::json()).is_null())
            return fail("proto_checkpoint: checkpoint '" + id + "' has no snapshot");
        if (!restore_snapshot(doc, (*cp)["snapshot"]))
            return fail("proto_checkpoint: snapshot restore failed for '" + id + "'");
        // restore_snapshot replaces protocol state, so re-find the record.
        cp = find_record(st.checkpoints, id);
        if (!cp) return fail("proto_checkpoint: checkpoint '" + id + "' vanished on restart");
        (*cp)["applied"] = 0;
        (*cp)["status"] = "created";
        (*cp)["failed"] = nullptr;
        return ok_data({{"action", "restart"}, {"id", id}, {"applied", 0},
                        {"message", "checkpoint '" + id + "' restarted from its snapshot"}});
    }
    if (action == "apply" || action == "resume") {
        const std::string status = cp->value("status", std::string(""));
        const int applied_so_far = cp->value("applied", 0);
        if (action == "apply" && applied_so_far > 0)
            return fail("proto_checkpoint: checkpoint '" + id + "' is already partially applied (" +
                        std::to_string(applied_so_far) + " ops); use resume");
        if (status == "done")
            return fail("proto_checkpoint: checkpoint '" + id + "' is already done");
        const nlohmann::json& ops = (*cp)["ops"];
        const int total = static_cast<int>(ops.size());
        // "count" limits one apply step; without it the whole
        // remainder runs. A step that stops early (count reached, no
        // failure) pauses the checkpoint, it does not finish it.
        size_t max_steps = ops.size();
        if (op.contains("count") && op["count"].is_number_unsigned())
            max_steps = std::max<size_t>(1, op["count"].get<size_t>());
        int newly = 0;
        nlohmann::json failed = nullptr;
        apply_sequential(doc, ops, static_cast<size_t>(applied_so_far),
                         max_steps, newly, failed);
        // The batch may contain proto ops that reallocate protocol
        // state, so re-find the record before writing progress.
        cp = find_record(st.checkpoints, id);
        if (!cp) return fail("proto_checkpoint: checkpoint '" + id + "' vanished while applying");
        (*cp)["applied"] = applied_so_far + newly;
        const int applied_now = cp->value("applied", 0);
        if (!failed.is_null()) {
            (*cp)["status"] = "paused";
            (*cp)["failed"] = failed;
            ProtoResult out = fail("checkpoint '" + id + "' paused: " +
                                   failed.value("message", std::string("")));
            out.data["id"] = id;
            out.data["applied"] = applied_now;
            out.data["failed"] = failed;
            out.data["status"] = "paused";
            return out;
        }
        if (applied_now < total) {
            (*cp)["status"] = "paused";
            (*cp)["failed"] = nullptr;
            return ok_data({{"action", action}, {"id", id},
                            {"applied", applied_now}, {"total", total},
                            {"status", "paused"},
                            {"message", "checkpoint '" + id + "': " +
                                        std::to_string(applied_now) + " of " +
                                        std::to_string(total) +
                                        " ops applied; resume to continue"}});
        }
        (*cp)["status"] = "done";
        (*cp)["failed"] = nullptr;
        return ok_data({{"action", action}, {"id", id},
                        {"applied", applied_now},
                        {"status", "done"},
                        {"message", "checkpoint '" + id + "' applied"}});
    }
    return fail("proto_checkpoint: unknown action '" + action +
                "' (create, apply, resume, restart, status, delete, list)");
}

// D20 job: long-running jobs with progress and cancellation. create
// stores the ops; step applies up to "count" ops (default 1) and
// reports progress; cancel stops a job that is not done.
ProtoResult proto_job_op(Document& doc, const nlohmann::json& op) {
    ProtocolState& st = doc.scene.protocol;
    const std::string action = op.value("action", std::string("list"));
    if (action == "list") {
        nlohmann::json list = nlohmann::json::array();
        for (const auto& job : st.jobs) {
            if (!job.is_object()) continue;
            list.push_back({{"id", job.value("id", std::string(""))},
                            {"ops", static_cast<int>(job.value("ops", nlohmann::json::array()).size())},
                            {"applied", job.value("applied", 0)},
                            {"status", job.value("status", std::string(""))}});
        }
        return ok_data({{"action", "list"}, {"jobs", list},
                        {"count", static_cast<int>(list.size())}});
    }
    if (action == "create") {
        if (!op.contains("ops") || !op["ops"].is_array())
            return fail("proto_job: create needs an 'ops' array");
        const std::string id = op.contains("id") && op["id"].is_string() &&
                                       !op["id"].get<std::string>().empty()
                                   ? op["id"].get<std::string>()
                                   : "job" + std::to_string(st.next_job++);
        if (find_record(st.jobs, id)) return fail("proto_job: job '" + id + "' already exists");
        st.jobs.push_back({{"id", id}, {"ops", op["ops"]}, {"applied", 0},
                           {"status", "created"}, {"failed", nullptr}});
        return ok_data({{"action", "create"}, {"id", id},
                        {"ops", static_cast<int>(op["ops"].size())},
                        {"message", "job '" + id + "' created"}});
    }
    if (!op.contains("id") || !op["id"].is_string())
        return fail("proto_job: missing 'id'");
    const std::string id = op["id"].get<std::string>();
    nlohmann::json* job = find_record(st.jobs, id);
    if (!job) return fail("proto_job: no job '" + id + "'");
    if (action == "status") {
        return ok_data({{"action", "status"}, {"id", id},
                        {"ops", static_cast<int>(job->value("ops", nlohmann::json::array()).size())},
                        {"applied", job->value("applied", 0)},
                        {"status", job->value("status", std::string(""))},
                        {"failed", job->value("failed", nlohmann::json())}});
    }
    if (action == "cancel") {
        const std::string status = job->value("status", std::string(""));
        if (status == "done")
            return fail("proto_job: job '" + id + "' is already done");
        if (status == "cancelled")
            return fail("proto_job: job '" + id + "' is already cancelled");
        (*job)["status"] = "cancelled";
        return ok_data({{"action", "cancel"}, {"id", id},
                        {"applied", job->value("applied", 0)},
                        {"message", "job '" + id + "' cancelled"}});
    }
    if (action == "step") {
        const std::string status = job->value("status", std::string(""));
        if (status == "done")
            return fail("proto_job: job '" + id + "' is already done");
        if (status == "cancelled")
            return fail("proto_job: job '" + id + "' is cancelled");
        if (status == "failed")
            return fail("proto_job: job '" + id + "' failed; create a new job (fix: " +
                        job->value("failed", nlohmann::json::object())
                            .value("message", std::string("")) +
                        ")");
        const size_t count = static_cast<size_t>(std::max(1, op.value("count", 1)));
        const int applied_so_far = job->value("applied", 0);
        const nlohmann::json& ops = (*job)["ops"];
        const int total = static_cast<int>(ops.size());
        int newly = 0;
        nlohmann::json failed = nullptr;
        apply_sequential(doc, ops, static_cast<size_t>(applied_so_far), count, newly, failed);
        // The batch may contain proto ops that reallocate protocol
        // state, so re-find the record before writing progress.
        job = find_record(st.jobs, id);
        if (!job) return fail("proto_job: job '" + id + "' vanished while stepping");
        (*job)["applied"] = applied_so_far + newly;
        if (!failed.is_null()) {
            (*job)["status"] = "failed";
            (*job)["failed"] = failed;
            ProtoResult out = fail("job '" + id + "' failed: " +
                                   failed.value("message", std::string("")));
            out.data["id"] = id;
            out.data["applied"] = job->value("applied", 0);
            out.data["failed"] = failed;
            out.data["status"] = "failed";
            return out;
        }
        const int applied_now = job->value("applied", 0);
        if (applied_now >= total) (*job)["status"] = "done";
        else (*job)["status"] = "running";
        return ok_data({{"action", "step"}, {"id", id},
                        {"applied", applied_now}, {"total", total},
                        {"status", job->value("status", std::string(""))},
                        {"message", "job '" + id + "': " + std::to_string(applied_now) +
                                     " of " + std::to_string(total) + " ops applied"}});
    }
    return fail("proto_job: unknown action '" + action +
                "' (create, step, cancel, status, list)");
}

// D21 stream: incremental results in chunks, not one big blob. The
// caller pulls with "since" = the previous "next_since" until
// "done". "what" is "journal" (journal entries) or "meshes" (one
// entry per mesh with its metrics).
ProtoResult proto_stream_op(const Scene& scene,
                            const std::vector<nlohmann::json>& journal,
                            const nlohmann::json& op) {
    const std::string what = op.value("what", std::string("journal"));
    const size_t since = static_cast<size_t>(std::max(0, op.value("since", 0)));
    const size_t count = static_cast<size_t>(std::max(1, op.value("count", 10)));
    if (what == "journal") {
        const size_t total = journal.size();
        nlohmann::json entries = nlohmann::json::array();
        for (size_t i = since; i < std::min(total, since + count); ++i)
            entries.push_back(journal[i]);
        const size_t next = std::min(total, since + count);
        return ok_data({{"what", "journal"}, {"entries", entries},
                        {"since", static_cast<int>(since)},
                        {"next_since", next < total ? static_cast<int>(next) : -1},
                        {"total", static_cast<int>(total)},
                        {"done", next >= total}});
    }
    if (what == "meshes") {
        const size_t total = scene.meshes.size();
        nlohmann::json entries = nlohmann::json::array();
        for (size_t i = since; i < std::min(total, since + count); ++i) {
            const Mesh& m = scene.meshes[i];
            entries.push_back({{"name", m.name},
                               {"faces", static_cast<int>(mesh_triangles(m))},
                               {"vertices", static_cast<int>(m.positions.size())},
                               {"volume", mesh_volume(m)}});
        }
        const size_t next = std::min(total, since + count);
        return ok_data({{"what", "meshes"}, {"entries", entries},
                        {"since", static_cast<int>(since)},
                        {"next_since", next < total ? static_cast<int>(next) : -1},
                        {"total", static_cast<int>(total)},
                        {"done", next >= total}});
    }
    return fail("proto_stream: unknown 'what' '" + what + "' (journal, meshes)");
}

// D22 dep_resolve: resolve op dependencies and execute in order.
// Each op may carry "depends_on": indices into the ops array, or
// "id" strings when ops carry "id". A cycle or an unknown
// dependency fails before anything runs; execution is atomic.
ProtoResult proto_dep_resolve_op(Document& doc, const nlohmann::json& op) {
    if (!op.contains("ops") || !op["ops"].is_array())
        return fail("proto_dep_resolve: missing 'ops' array");
    const nlohmann::json& ops = op["ops"];
    const size_t n = ops.size();
    std::vector<std::vector<size_t>> deps(n);
    std::map<std::string, size_t> by_id;
    for (size_t i = 0; i < n; ++i) {
        if (!ops[i].is_object())
            return fail("proto_dep_resolve: op " + std::to_string(i) + " is not an object");
        if (ops[i].contains("id") && ops[i]["id"].is_string())
            by_id[ops[i]["id"].get<std::string>()] = i;
    }
    for (size_t i = 0; i < n; ++i) {
        if (!ops[i].contains("depends_on")) continue;
        if (!ops[i]["depends_on"].is_array())
            return fail("proto_dep_resolve: 'depends_on' of op " + std::to_string(i) +
                        " must be an array");
        for (const auto& d : ops[i]["depends_on"]) {
            size_t target = n;
            if (d.is_number_unsigned()) target = d.get<size_t>();
            else if (d.is_string() && by_id.count(d.get<std::string>()))
                target = by_id[d.get<std::string>()];
            else
                return fail("proto_dep_resolve: op " + std::to_string(i) +
                            " depends on unknown " + d.dump());
            if (target >= n)
                return fail("proto_dep_resolve: op " + std::to_string(i) +
                            " depends on out-of-range index " + std::to_string(target));
            if (target == i)
                return fail("proto_dep_resolve: op " + std::to_string(i) + " depends on itself");
            deps[i].push_back(target);
        }
    }
    // Kahn's algorithm, lowest ready index first, so the order is
    // deterministic for a given input.
    std::vector<size_t> order;
    std::vector<bool> done(n, false);
    while (order.size() < n) {
        bool progressed = false;
        for (size_t i = 0; i < n; ++i) {
            if (done[i]) continue;
            bool ready = true;
            for (size_t d : deps[i])
                if (!done[d]) {
                    ready = false;
                    break;
                }
            if (ready) {
                done[i] = true;
                order.push_back(i);
                progressed = true;
            }
        }
        if (!progressed) {
            std::string members;
            for (size_t i = 0; i < n; ++i)
                if (!done[i]) {
                    if (!members.empty()) members += ", ";
                    members += std::to_string(i);
                }
            return fail("proto_dep_resolve: dependency cycle among ops " + members);
        }
    }
    nlohmann::json ordered = nlohmann::json::array();
    for (size_t idx : order) ordered.push_back(ops[idx]);
    BatchOutcome r = apply_batch_atomic(doc, ordered, op, true);
    if (!r.ok) {
        ProtoResult out = fail("dep_resolve failed: " + r.message);
        out.data["order"] = order;
        out.data["failed"] = r.failed;
        out.data["applied_before_failure"] = r.applied;
        return out;
    }
    return ok_data({{"order", order}, {"applied", r.applied},
                    {"mutated", r.applied > 0},
                    {"message", "applied " + std::to_string(r.applied) +
                                " op(s) in dependency order"}});
}

// D23 error_taxonomy: the error classification table, and the
// classification of one message when "message" is given.
ProtoResult proto_error_taxonomy_op(const nlohmann::json& op) {
    nlohmann::json out = {{"classes", error_taxonomy_json()},
                          {"count", static_cast<int>(sizeof(kErrorClasses) / sizeof(kErrorClasses[0]))}};
    if (op.contains("message") && op["message"].is_string())
        out["classification"] = protocol_classify_error(op["message"].get<std::string>());
    return ok_data(out);
}

// D24 self_describing_error: every error carries its own fix op,
// with the parameters recovered from the message where possible,
// plus a plain-language suggestion.
ProtoResult proto_self_describing_error_op(const nlohmann::json& op) {
    if (!op.contains("message") || !op["message"].is_string())
        return fail("proto_self_describing_error: missing 'message'");
    const std::string message = op["message"].get<std::string>();
    nlohmann::json classified = protocol_classify_error(message);
    const std::string klass = classified.value("class", std::string("internal"));
    const std::string fix_op = classified.value("fix_op", std::string("proto_status"));
    std::string suggestion;
    if (klass == "not_found") suggestion = "Create the missing mesh or namespace first, then retry.";
    else if (klass == "validation") suggestion = "Fix the op's parameters against its schema, then retry.";
    else if (klass == "precondition") suggestion = "Check the op's preconditions first, then retry.";
    else if (klass == "lock") suggestion = "Wait for the lock holder to release it, or ask them to.";
    else if (klass == "lease") suggestion = "Wait for the lease to expire, or ask the holder to release it.";
    else if (klass == "readonly") suggestion = "End the read-only session first, then retry.";
    else if (klass == "budget") suggestion = "Build a budget plan to fit the limit, then retry.";
    else if (klass == "io") suggestion = "Check the path exists and is writable, then retry.";
    else if (klass == "timeout") suggestion = "Retry as a job so progress survives a timeout.";
    else suggestion = "Check the engine status first, then retry.";
    classified["suggestion"] = suggestion;
    classified["fix"] = {{"op", fix_op}, {"params", classified["fix_params"]}};
    return ok_data(classified);
}

// D25 status: never report ok without a verified surface. The
// default checks replay the journal into a fresh Document and
// compare scene signatures, and run the invariant linter. A claim
// passed in is verified against the live scene and reported with
// its evidence, never asserted.
ProtoResult proto_status_op(Document& doc, const nlohmann::json& op) {
    // "checks" selects a subset (replay, invariants); without it
    // both run. An unknown check name fails rather than running
    // nothing silently.
    std::set<std::string> wanted;
    if (op.contains("checks")) {
        if (!op["checks"].is_array())
            return fail("proto_status: 'checks' must be an array");
        for (const auto& c : op["checks"]) {
            if (!c.is_string() || (c.get<std::string>() != "replay" &&
                                    c.get<std::string>() != "invariants"))
                return fail("proto_status: unknown check '" + c.dump() + "' (replay, invariants)");
            wanted.insert(c.get<std::string>());
        }
    }
    auto want_check = [&](const std::string& name) {
        return wanted.empty() || wanted.count(name) > 0;
    };
    nlohmann::json checks = nlohmann::json::array();
    bool all_ok = true;
    auto record = [&](const std::string& name, bool passed, const std::string& detail) {
        checks.push_back({{"name", name}, {"passed", passed}, {"detail", detail}});
        if (!passed) all_ok = false;
    };
    // Replay check: the journal rebuilds the live scene.
    if (want_check("replay")) {
        Document fresh;
        std::vector<std::string> skipped;
        std::string err;
        if (!replay_journal(doc.journal, fresh, skipped, err)) {
            record("replay", false, "replay failed: " + err);
        } else {
            const std::string live_sig = scene_signature(doc.scene).dump();
            const std::string fresh_sig = scene_signature(fresh.scene).dump();
            record("replay", live_sig == fresh_sig,
                   live_sig == fresh_sig
                       ? "journal replay reproduces the live scene (" +
                             std::to_string(doc.journal.size()) + " entries, " +
                             std::to_string(skipped.size()) + " file ops skipped)"
                       : "journal replay produced a different scene");
        }
    }
    // Invariant check.
    if (want_check("invariants")) {
        const std::vector<InvariantCheck> inv = run_invariants(doc.scene);
        bool inv_ok = true;
        std::string bad;
        for (const auto& c : inv) {
            if (!c.passed) {
                inv_ok = false;
                if (!bad.empty()) bad += ", ";
                bad += c.name;
            }
        }
        record("invariants", inv_ok,
               inv_ok ? "all invariants hold" : "invariant violations: " + bad);
    }
    // Claim check: verify a caller's claim against the live scene.
    // A claim field of the wrong type is a failed check, not a crash.
    if (op.contains("claim") && op["claim"].is_object()) {
        const nlohmann::json& claim = op["claim"];
        if (claim.contains("meshes")) {
            const int actual = static_cast<int>(doc.scene.meshes.size());
            if (!claim["meshes"].is_number()) {
                record("claim.meshes", false, "claim 'meshes' is not a number");
            } else {
                record("claim.meshes", claim["meshes"].get<int>() == actual,
                       "claimed " + claim["meshes"].dump() + " meshes, live scene has " +
                           std::to_string(actual));
            }
        }
        if (claim.contains("faces")) {
            int actual = 0;
            for (const Mesh& m : doc.scene.meshes) actual += static_cast<int>(mesh_triangles(m));
            if (!claim["faces"].is_number()) {
                record("claim.faces", false, "claim 'faces' is not a number");
            } else {
                record("claim.faces", claim["faces"].get<int>() == actual,
                       "claimed " + claim["faces"].dump() + " faces, live scene has " +
                           std::to_string(actual));
            }
        }
        if (claim.contains("mesh_names") && claim["mesh_names"].is_array()) {
            std::string missing;
            for (const auto& name : claim["mesh_names"]) {
                if (!name.is_string()) continue;
                if (!find_mesh(doc.scene, name.get<std::string>())) {
                    if (!missing.empty()) missing += ", ";
                    missing += name.get<std::string>();
                }
            }
            record("claim.mesh_names", missing.empty(),
                   missing.empty() ? "all claimed mesh names exist"
                                   : "missing meshes: " + missing);
        }
        if (claim.contains("tick")) {
            const uint64_t actual = doc.scene.protocol.tick;
            if (!claim["tick"].is_number_unsigned()) {
                record("claim.tick", false, "claim 'tick' is not a non-negative integer");
            } else {
                record("claim.tick", claim["tick"].get<uint64_t>() == actual,
                       "claimed tick " + claim["tick"].dump() + ", live tick is " +
                           std::to_string(actual));
            }
        }
    }
    return ok_data({{"ok", all_ok},
                    {"checks", checks},
                    {"tick", doc.scene.protocol.tick},
                    {"journal_entries", static_cast<int>(doc.journal.size())},
                    {"branches", static_cast<int>(doc.scene.protocol.branches.size())},
                    {"locks", static_cast<int>(doc.scene.protocol.locks.size())},
                    {"leases", static_cast<int>(doc.scene.protocol.leases.size())},
                    {"namespaces", static_cast<int>(doc.scene.protocol.namespaces.size())},
                    {"metrics", scene_metrics(doc.scene)}});
}

// D26 namespace: agent-scoped subtrees within one scene. create
// registers a name; assign renames a mesh (and its nodes) under the
// namespace prefix; delete removes the name once nothing lives
// under it. The create-branch prefix itself is the dispatcher's
// job (ops.cpp): a create with a "namespace" field prefixes the
// node names, and an unknown namespace fails with a fix op.
ProtoResult proto_namespace_op(Scene& scene, const nlohmann::json& op) {
    ProtocolState& st = scene.protocol;
    const std::string action = op.value("action", std::string("list"));
    auto is_registered = [&](const std::string& ns) {
        for (const auto& n : st.namespaces)
            if (n.is_string() && n.get<std::string>() == ns) return true;
        return false;
    };
    if (action == "list") {
        nlohmann::json namespaces = nlohmann::json::array();
        for (const auto& ns : st.namespaces) {
            if (!ns.is_string()) continue;
            const std::string name = ns.get<std::string>();
            nlohmann::json members = nlohmann::json::array();
            for (const Mesh& m : scene.meshes)
                if (m.name.rfind(name + "/", 0) == 0) members.push_back(m.name);
            namespaces.push_back({{"name", name}, {"members", members}});
        }
        return ok_data({{"action", "list"}, {"namespaces", namespaces},
                        {"count", static_cast<int>(namespaces.size())}});
    }
    if (!op.contains("namespace") || !op["namespace"].is_string())
        return fail("proto_namespace: missing 'namespace' (string name)");
    const std::string ns = op["namespace"].get<std::string>();
    if (ns.empty() || ns.find('/') != std::string::npos)
        return fail("proto_namespace: namespace must be a non-empty name without '/'");
    if (action == "create") {
        if (is_registered(ns))
            return fail("proto_namespace: namespace '" + ns + "' already exists");
        st.namespaces.push_back(ns);
        return ok_data({{"action", "create"}, {"namespace", ns},
                        {"message", "namespace '" + ns + "' registered"}});
    }
    if (action == "assign") {
        if (!is_registered(ns))
            return fail("proto_namespace: unknown namespace '" + ns +
                        "' (fix: proto_namespace create '" + ns + "')");
        if (!op.contains("mesh") || !op["mesh"].is_string())
            return fail("proto_namespace: assign needs 'mesh'");
        const std::string mesh_name = op["mesh"].get<std::string>();
        Mesh* mesh = nullptr;
        for (Mesh& m : scene.meshes)
            if (m.name == mesh_name) mesh = &m;
        if (!mesh)
            return fail("proto_namespace: no mesh '" + mesh_name + "'");
        const std::string prefixed = ns + "/" + mesh_name;
        if (find_mesh(scene, prefixed))
            return fail("proto_namespace: '" + prefixed + "' already exists");
        mesh->name = prefixed;
        for (Node& node : scene.nodes)
            if (node.mesh >= 0 &&
                node.mesh < static_cast<int>(scene.meshes.size()) &&
                scene.meshes[static_cast<size_t>(node.mesh)].name == prefixed &&
                node.name == mesh_name)
                node.name = prefixed;
        return ok_data({{"action", "assign"}, {"namespace", ns},
                        {"mesh", mesh_name}, {"name", prefixed},
                        {"message", "mesh '" + mesh_name + "' is now '" + prefixed + "'"}});
    }
    if (action == "delete") {
        if (!is_registered(ns))
            return fail("proto_namespace: unknown namespace '" + ns + "'");
        nlohmann::json members = nlohmann::json::array();
        for (const Mesh& m : scene.meshes)
            if (m.name.rfind(ns + "/", 0) == 0) members.push_back(m.name);
        if (!members.empty()) {
            return fail("proto_namespace: namespace '" + ns + "' still has members (" +
                        members.dump() + "); unassign them first");
        }
        st.namespaces.erase(std::remove_if(st.namespaces.begin(), st.namespaces.end(),
                                           [&](const nlohmann::json& n) {
                                               return n.is_string() && n.get<std::string>() == ns;
                                           }),
                            st.namespaces.end());
        return ok_data({{"action", "delete"}, {"namespace", ns},
                        {"message", "namespace '" + ns + "' deleted"}});
    }
    return fail("proto_namespace: unknown action '" + action + "' (create, assign, delete, list)");
}

// D27 receipt: content-addressed receipts for every mutation. The
// hash chain is FNV-1a over (previous hash, op), the same scheme as
// Family C; the genesis hash is the content hash of an empty
// object. The scene hash at that journal index is measured by
// replaying the journal prefix, never asserted. Receipts are
// UNSIGNED in the engine; signing is the Python layer's job.
ProtoResult proto_receipt_op(const Scene& scene,
                             const std::vector<nlohmann::json>& journal,
                             const nlohmann::json& op) {
    (void)scene;
    if (journal.empty()) return fail("proto_receipt: the journal is empty");
    size_t index = journal.size() - 1;
    if (op.contains("journal_index")) {
        if (!op["journal_index"].is_number_unsigned())
            return fail("proto_receipt: 'journal_index' must be a non-negative integer");
        index = op["journal_index"].get<size_t>();
        if (index >= journal.size())
            return fail("proto_receipt: journal_index " + std::to_string(index) +
                        " is out of range (journal has " + std::to_string(journal.size()) +
                        " entries)");
    }
    const std::string genesis = prov_content_hash(nlohmann::json::object());
    std::string prev = genesis;
    std::string hash;
    std::string prev_hash = genesis;
    for (size_t i = 0; i <= index; ++i) {
        if (i == index) prev_hash = prev;
        const nlohmann::json& entry = journal[i];
        hash = prov_content_hash({{"prev", prev}, {"op", entry.value("op", nlohmann::json())}});
        prev = hash;
    }
    // Scene hash at this index: replay the prefix and measure.
    Document fresh;
    std::vector<std::string> skipped;
    std::string err;
    std::vector<nlohmann::json> prefix(journal.begin(),
                                       journal.begin() + static_cast<std::ptrdiff_t>(index + 1));
    nlohmann::json scene_hash = nullptr;
    bool replay_ok = replay_journal(prefix, fresh, skipped, err);
    if (replay_ok) scene_hash = scene_signature(fresh.scene);
    return ok_data({{"journal_index", static_cast<int>(index)},
                    {"op", journal[index].value("op", nlohmann::json())},
                    {"ok", journal[index].value("ok", false)},
                    {"prev_hash", prev_hash},
                    {"hash", hash},
                    {"genesis", genesis},
                    {"scene_hash", scene_hash},
                    {"replay_ok", replay_ok},
                    {"replay_error", err},
                    {"unsigned", true},
                    {"note", "receipts are unsigned in the engine; signing is the Python layer's job"}});
}

// D28 plan_apply: a reviewable plan, then apply, as two distinct
// steps. plan validates on a clone and estimates the cost; review
// approves or rejects; apply runs only an approved plan, atomically.
ProtoResult proto_plan_apply_op(Document& doc, const nlohmann::json& op) {
    ProtocolState& st = doc.scene.protocol;
    const std::string action = op.value("action", std::string("list"));
    if (action == "list") {
        nlohmann::json list = nlohmann::json::array();
        for (const auto& plan : st.plans) {
            if (!plan.is_object()) continue;
            list.push_back({{"id", plan.value("id", std::string(""))},
                            {"ops", static_cast<int>(plan.value("ops", nlohmann::json::array()).size())},
                            {"status", plan.value("status", std::string(""))},
                            {"cost", plan.value("cost", nlohmann::json::object())}});
        }
        return ok_data({{"action", "list"}, {"plans", list},
                        {"count", static_cast<int>(list.size())}});
    }
    if (action == "plan") {
        if (!op.contains("ops") || !op["ops"].is_array())
            return fail("proto_plan_apply: plan needs an 'ops' array");
        // Validate on a clone and estimate the cost before storing.
        Document clone = clone_document(doc);
        BatchOutcome r = apply_batch_atomic(clone, op["ops"], op, true);
        if (!r.ok) {
            ProtoResult out = fail("plan rejected by validation: " + r.message);
            out.data["failed"] = r.failed;
            return out;
        }
        const std::string id = op.contains("id") && op["id"].is_string() &&
                                       !op["id"].get<std::string>().empty()
                                   ? op["id"].get<std::string>()
                                   : "plan" + std::to_string(st.next_plan++);
        if (find_record(st.plans, id)) return fail("proto_plan_apply: plan '" + id + "' already exists");
        nlohmann::json cost = estimate_ops(doc.scene, op["ops"]);
        st.plans.push_back({{"id", id}, {"ops", op["ops"]}, {"status", "proposed"},
                            {"cost", cost}, {"review", nullptr}});
        return ok_data({{"action", "plan"}, {"id", id}, {"status", "proposed"},
                        {"ops", static_cast<int>(op["ops"].size())},
                        {"cost", cost},
                        {"message", "plan '" + id + "' proposed; review it before applying"}});
    }
    if (!op.contains("id") || !op["id"].is_string())
        return fail("proto_plan_apply: missing 'id'");
    const std::string id = op["id"].get<std::string>();
    nlohmann::json* plan = find_record(st.plans, id);
    if (!plan) return fail("proto_plan_apply: no plan '" + id + "'");
    if (action == "status") {
        return ok_data({{"action", "status"}, {"id", id},
                        {"ops", static_cast<int>(plan->value("ops", nlohmann::json::array()).size())},
                        {"status", plan->value("status", std::string(""))},
                        {"cost", plan->value("cost", nlohmann::json::object())},
                        {"review", plan->value("review", nlohmann::json())}});
    }
    if (action == "review") {
        if (!op.contains("approved") || !op["approved"].is_boolean())
            return fail("proto_plan_apply: review needs 'approved' (true/false)");
        const std::string status = plan->value("status", std::string(""));
        if (status != "proposed")
            return fail("proto_plan_apply: plan '" + id + "' is already " + status);
        const bool approved = op["approved"].get<bool>();
        (*plan)["status"] = approved ? "approved" : "rejected";
        (*plan)["review"] = {{"approved", approved},
                             {"note", op.value("note", std::string(""))}};
        return ok_data({{"action", "review"}, {"id", id},
                        {"status", plan->value("status", std::string(""))},
                        {"message", "plan '" + id + "' " +
                                        (approved ? std::string("approved")
                                                  : std::string("rejected"))}});
    }
    if (action == "apply") {
        const std::string status = plan->value("status", std::string(""));
        if (status != "approved")
            return fail("proto_plan_apply: plan '" + id + "' is " + status +
                        ", not approved; review it first");
        BatchOutcome r = apply_batch_atomic(doc, (*plan)["ops"], op, true);
        // The batch may contain proto ops that reallocate protocol
        // state, so re-find the record before writing its status.
        plan = find_record(st.plans, id);
        if (!plan) return fail("proto_plan_apply: plan '" + id + "' vanished while applying");
        if (!r.ok) {
            (*plan)["status"] = "failed";
            ProtoResult out = fail("plan '" + id + "' failed: " + r.message);
            out.data["id"] = id;
            out.data["failed"] = r.failed;
            out.data["applied_before_failure"] = r.applied;
            out.data["status"] = "failed";
            return out;
        }
        (*plan)["status"] = "applied";
        return ok_data({{"action", "apply"}, {"id", id}, {"applied", r.applied},
                        {"status", "applied"},
                        {"message", "plan '" + id + "' applied"}});
    }
    if (action == "delete") {
        if (plan->value("status", std::string("")) == "applied")
            return fail("proto_plan_apply: plan '" + id + "' was already applied; it stays as a record");
        st.plans.erase(std::remove_if(st.plans.begin(), st.plans.end(),
                                      [&](const nlohmann::json& r) {
                                          return r.is_object() &&
                                                 r.value("id", std::string("")) == id;
                                      }),
                       st.plans.end());
        return ok_data({{"action", "delete"}, {"id", id},
                        {"message", "plan '" + id + "' deleted"}});
    }
    return fail("proto_plan_apply: unknown action '" + action +
                "' (plan, review, apply, status, delete, list)");
}

// D29 cost_benefit: score op sequences and pick the cheaper route.
// A route with unknown ops reports a lower bound, not a total.
ProtoResult proto_cost_benefit_op(const Scene& scene, const nlohmann::json& op) {
    if (!op.contains("routes") || !op["routes"].is_array())
        return fail("proto_cost_benefit: missing 'routes' (array of {name, ops})");
    if (op["routes"].empty())
        return fail("proto_cost_benefit: 'routes' must not be empty");
    nlohmann::json scored = nlohmann::json::array();
    std::string best_name;
    double best_ms = 0;
    int best_unknown = 0;
    bool have_best = false;
    for (const auto& route : op["routes"]) {
        if (!route.is_object() || !route.contains("name") || !route["name"].is_string() ||
            !route.contains("ops") || !route["ops"].is_array())
            return fail("proto_cost_benefit: each route needs 'name' and an 'ops' array");
        nlohmann::json est = estimate_ops(scene, route["ops"]);
        const double ms = est["totals"].value("est_ms", 0.0);
        const int unknown = est.value("unknown", 0);
        const std::string name = route["name"].get<std::string>();
        scored.push_back({{"name", name},
                          {"est_ms", ms},
                          {"triangles", est["totals"].value("triangles", 0)},
                          {"texture_bytes", est["totals"].value("texture_bytes", 0)},
                          {"unknown", unknown},
                          {"lower_bound", unknown > 0},
                          {"ops", static_cast<int>(route["ops"].size())}});
        // Known routes rank above lower-bound routes: an estimate of
        // 0.0 for an op with no cost model is a placeholder, not a
        // price, and recommending an uncostable route as "cheapest"
        // because its placeholder is lowest is confident nonsense.
        // Among equally-known routes, cheapest wins.
        if (!have_best || unknown < best_unknown ||
            (unknown == best_unknown && ms < best_ms)) {
            best_name = name;
            best_ms = ms;
            best_unknown = unknown;
            have_best = true;
        }
    }
    return ok_data({{"routes", scored}, {"best", best_name}, {"best_ms", best_ms},
                    {"message", "cheapest route is '" + best_name + "' at " +
                                std::to_string(best_ms) + " ms (estimated)"}});
}

// D30 opset_version: the op-set version is "1:<op count>:<hash>".
// A client that passes its last-seen version learns whether the op
// set changed under it; a hash alone cannot name what changed, so
// the result says that plainly instead of inventing a diff.
ProtoResult proto_opset_version_op(const nlohmann::json& op) {
    const std::vector<std::string>& names = rpc::op_names();
    const std::string hash = protocol_opset_hash();
    const std::string version = "1:" + std::to_string(names.size()) + ":" + hash;
    nlohmann::json out = {{"version", version},
                          {"ops", static_cast<int>(names.size())},
                          {"hash", hash}};
    if (op.contains("seen") && op["seen"].is_string()) {
        const std::string seen = op["seen"].get<std::string>();
        out["seen"] = seen;
        out["changed"] = seen != version;
        if (seen != version)
            out["note"] = "the op set changed since the seen version; re-fetch the op list "
                          "(a hash cannot name what changed)";
    }
    return ok_data(out);
}

}  // namespace kiln
