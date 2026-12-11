// Procedural node graph.
//
// The graph exists to generate geometry, and every node that produces geometry
// calls the real mesh operation it stands for: `primitive` calls make_primitive,
// `union` calls boolean_mesh, `remesh` calls remesh_mesh, `displace` calls
// displace_mesh. Nothing here fabricates a stand-in, so a graph produces the same
// mesh the equivalent op sequence would, which is what makes the graph worth
// having rather than a second way to describe nothing.
//
// Evaluation is demand-driven from the output node with explicit cycle
// detection. A failure names the node that failed and why, because the caller is
// usually an agent that has to correct itself from the message.
//
// Node types and their sockets:
//
//   primitive(primitive:string, size:vec3, segments:int) -> mesh
//   mesh_translate(mesh, offset:vec3)                   -> mesh
//   mesh_rotate(mesh, degrees:vec3)                     -> mesh
//   mesh_scale(mesh, factor:vec3)                       -> mesh
//   join(a:mesh, b:mesh)                                -> mesh
//   union(a:mesh, b:mesh, resolution:int)                -> mesh
//   difference(a:mesh, b:mesh, resolution:int)           -> mesh
//   intersect(a:mesh, b:mesh, resolution:int)             -> mesh
//   remesh(mesh, resolution:int)                         -> mesh
//   displace(mesh, amplitude:float, frequency:float, seed:int, octaves:int) -> mesh
//   bbox_size(mesh)                                      -> vec3
//   math(a:float, b:float, op:string)                   -> float
//   op(op:string, mesh, <that op's parameters>)         -> mesh
//   scene_mesh(name:string, stack:int)                   -> mesh
//   group(<the target graph's parameters>)               -> mesh
//   output(mesh)                                         -> mesh
//
// The transform nodes bake into the mesh vertices — a graph value has no
// scene node to move — while the `translate` / `rotate` / `scale` ops move
// a scene node's transform and leave vertices alone. Same name, different
// operation was a recorded asymmetry; since v4.5 the nodes are
// `mesh_translate` / `mesh_rotate` / `mesh_scale`, and the old node names
// survive only as aliases canonicalised by graph_canonical_node_type on
// creation and load, never advertised by graph_types.
//
// `op` is the op algebra (v2.0 P9 slice 2): one node type whose `op` socket
// names a Kilnz op, and whose remaining sockets are that op's parameters
// (see graph_op_inputs). `scene_mesh` reads a mesh out of the scene, with
// its modifier stack evaluated when stack is 1. `group` instantiates
// another graph; its sockets are that graph's exposed parameters, so it is
// not in the static registry below and its inputs are seeded from the
// target graph wherever a node is created or loaded.

#include "../scene/scene.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

namespace kiln {

int NodeGraph::find_node(const std::string& n) const {
    for (size_t i = 0; i < nodes.size(); ++i) {
        if (nodes[i].name == n) return static_cast<int>(i);
    }
    return -1;
}

GraphNode* NodeGraph::node_at(int i) {
    if (i < 0 || i >= static_cast<int>(nodes.size())) return nullptr;
    return &nodes[static_cast<size_t>(i)];
}

const GraphNode* NodeGraph::node_at(int i) const {
    if (i < 0 || i >= static_cast<int>(nodes.size())) return nullptr;
    return &nodes[static_cast<size_t>(i)];
}

NodeGraph* Scene::graph_named(const std::string& n) {
    for (NodeGraph& g : graphs) {
        if (g.name == n) return &g;
    }
    return nullptr;
}

const NodeGraph* Scene::graph_named(const std::string& n) const {
    for (const NodeGraph& g : graphs) {
        if (g.name == n) return &g;
    }
    return nullptr;
}

int Scene::find_graph(const std::string& n) const {
    for (size_t i = 0; i < graphs.size(); ++i) {
        if (graphs[i].name == n) return static_cast<int>(i);
    }
    return -1;
}

namespace {

struct SocketSpec {
    const char* name;
    SockValue::Type type;
    SockValue def;
};

/// One node definition: what it takes and how it computes.
struct NodeDef {
    const char* type;
    std::vector<SocketSpec> inputs;
};

/// The node type registry.
///
/// Function-local static, not a value return: `find_def` hands out pointers into
/// this table, so it has to outlive every caller. Returning a vector by value gave
/// out pointers into a temporary that was destroyed the moment find_def returned,
/// and every reader of the socket spec was reading freed memory. That segfaulted
/// inside the vector growth itself, which is a long way from the actual mistake.
const std::vector<NodeDef>& registry() {
    static const std::vector<NodeDef> r = {
        {"primitive",
         {{"primitive", SockValue::Type::String, SockValue::of_string("cube")},
          {"size", SockValue::Type::Vec3, SockValue::of_vec3({1, 1, 1})},
          {"segments", SockValue::Type::Int, SockValue::of_int(24)}}},
        {"mesh_translate",
         {{"mesh", SockValue::Type::Mesh, SockValue{}},
          {"offset", SockValue::Type::Vec3, SockValue::of_vec3({0, 0, 0})}}},
        {"mesh_rotate",
         {{"mesh", SockValue::Type::Mesh, SockValue{}},
          {"degrees", SockValue::Type::Vec3, SockValue::of_vec3({0, 0, 0})}}},
        {"mesh_scale",
         {{"mesh", SockValue::Type::Mesh, SockValue{}},
          {"factor", SockValue::Type::Vec3, SockValue::of_vec3({1, 1, 1})}}},
        {"join",
         {{"a", SockValue::Type::Mesh, SockValue{}},
          {"b", SockValue::Type::Mesh, SockValue{}}}},
        {"union",
         {{"a", SockValue::Type::Mesh, SockValue{}},
          {"b", SockValue::Type::Mesh, SockValue{}},
          {"resolution", SockValue::Type::Int, SockValue::of_int(64)}}},
        {"difference",
         {{"a", SockValue::Type::Mesh, SockValue{}},
          {"b", SockValue::Type::Mesh, SockValue{}},
          {"resolution", SockValue::Type::Int, SockValue::of_int(64)}}},
        {"intersect",
         {{"a", SockValue::Type::Mesh, SockValue{}},
          {"b", SockValue::Type::Mesh, SockValue{}},
          {"resolution", SockValue::Type::Int, SockValue::of_int(64)}}},
        {"remesh",
         {{"mesh", SockValue::Type::Mesh, SockValue{}},
          {"resolution", SockValue::Type::Int, SockValue::of_int(48)}}},
        {"displace",
         {{"mesh", SockValue::Type::Mesh, SockValue{}},
          {"amplitude", SockValue::Type::Float, SockValue::of_float(0.1f)},
          {"frequency", SockValue::Type::Float, SockValue::of_float(2.0f)},
          {"seed", SockValue::Type::Int, SockValue::of_int(0)},
          {"octaves", SockValue::Type::Int, SockValue::of_int(3)}}},
        {"bbox_size", {{"mesh", SockValue::Type::Mesh, SockValue{}}}},
        {"math",
         {{"a", SockValue::Type::Float, SockValue::of_float(0.0f)},
          {"b", SockValue::Type::Float, SockValue::of_float(1.0f)},
          {"op", SockValue::Type::String, SockValue::of_string("add")}}},
        // The op algebra: only the two sockets every wrapped op shares are
        // static. The op-specific sockets are seeded once the `op` socket
        // is set (graph_op_reseed), because the socket set depends on which
        // op the node wraps.
        {"op",
         {{"op", SockValue::Type::String, SockValue::of_string("")},
          {"mesh", SockValue::Type::Mesh, SockValue{}}}},
        {"scene_mesh",
         {{"name", SockValue::Type::String, SockValue::of_string("")},
          {"stack", SockValue::Type::Int, SockValue::of_int(1)}}},
        {"output", {{"mesh", SockValue::Type::Mesh, SockValue{}}}},
    };
    return r;
}

/// One wrappable op: the op name, its parameter sockets (after `op` and
/// `mesh`), and the defaults the node seeds them with.
///
/// The parameter names and defaults mirror the same-named op's contract:
/// `mirror` takes axis "x"/"y"/"z" like the `mirror` op; `array` takes
/// count and offset like the `array` op (its axis+spacing fallback has no
/// meaning for a node, which has no selection to fall back from, so the
/// offset is the whole contract); `bevel` takes amount like the `bevel`
/// op, on all edges — an explicit edge list is a selection, and a node
/// has no selection, so it is refused rather than guessed; `decimate`
/// takes ratio and method like the `decimate` op; `subdivide` takes cuts
/// like the `subdivide` op, over all faces; `solidify` takes thickness
/// like the `solidify` op; `extrude`/`inset` take a region name and an
/// amount like their ops, over the faces that region names.
struct OpSpec {
    const char* op;
    std::vector<SocketSpec> params;
};

const std::vector<OpSpec>& op_table() {
    static const std::vector<OpSpec> t = {
        {"mirror",
         {{"axis", SockValue::Type::String, SockValue::of_string("x")}}},
        {"array",
         {{"count", SockValue::Type::Int, SockValue::of_int(3)},
          {"offset", SockValue::Type::Vec3, SockValue::of_vec3({1.2f, 0, 0})}}},
        {"bevel",
         {{"amount", SockValue::Type::Float, SockValue::of_float(0.12f)},
          {"all_edges", SockValue::Type::Int, SockValue::of_int(1)}}},
        {"decimate",
         {{"ratio", SockValue::Type::Float, SockValue::of_float(0.5f)},
          {"method", SockValue::Type::String, SockValue::of_string("qem")}}},
        {"subdivide",
         {{"cuts", SockValue::Type::Int, SockValue::of_int(1)}}},
        {"solidify",
         {{"thickness", SockValue::Type::Float, SockValue::of_float(0.08f)}}},
        {"extrude",
         {{"region", SockValue::Type::String, SockValue::of_string("top")},
          {"amount", SockValue::Type::Float, SockValue::of_float(0.35f)}}},
        {"inset",
         {{"region", SockValue::Type::String, SockValue::of_string("top")},
          {"amount", SockValue::Type::Float, SockValue::of_float(0.15f)}}},
    };
    return t;
}

const OpSpec* find_op_spec(const std::string& op) {
    for (const OpSpec& s : op_table()) {
        if (op == s.op) return &s;
    }
    return nullptr;
}

}  // namespace

std::string graph_canonical_node_type(const std::string& type) {
    // Legacy aliases from before the v4.5 rename. Accepted on creation and
    // load, canonicalised immediately, never advertised.
    if (type == "translate") return "mesh_translate";
    if (type == "rotate") return "mesh_rotate";
    if (type == "scale") return "mesh_scale";
    return type;
}

namespace {

const NodeDef* find_def(const std::string& type) {
    const std::string canon = graph_canonical_node_type(type);
    for (const NodeDef& d : registry()) {
        if (canon == d.type) return &d;
    }
    return nullptr;
}

const char* type_name(SockValue::Type t);

/// Coerce a value to the type a socket declares.
///
/// Numbers cross freely, because an agent that sets an integer where a float is
/// expected means the same thing and should not have to know the difference. A
/// string or a mesh where a number belongs is a real mistake and is reported,
/// rather than being silently read as zero.
bool coerce(const SockValue& in, SockValue::Type want, SockValue& out, std::string& err) {
    if (in.type == want) {
        out = in;
        return true;
    }
    const bool in_num = in.type == SockValue::Type::Float || in.type == SockValue::Type::Int;
    const bool want_num = want == SockValue::Type::Float || want == SockValue::Type::Int;
    if (in_num && want_num) {
        out = in;
        if (want == SockValue::Type::Float) {
            out.type = SockValue::Type::Float;
            out.f = in.type == SockValue::Type::Int ? static_cast<float>(in.i) : in.f;
        } else {
            out.type = SockValue::Type::Int;
            out.i = in.type == SockValue::Type::Float ? static_cast<int>(std::lround(in.f)) : in.i;
        }
        return true;
    }
    err = std::string("cannot use a ") + type_name(in.type) + " where a " +
          type_name(want) + " is expected";
    return false;
}

const char* type_name(SockValue::Type t) {
    switch (t) {
        case SockValue::Type::Float: return "float";
        case SockValue::Type::Int: return "int";
        case SockValue::Type::Vec3: return "vec3";
        case SockValue::Type::String: return "string";
        case SockValue::Type::Mesh: return "mesh";
    }
    return "value";
}

/// Evaluate one node from already-evaluated inputs.
bool run_node(const std::string& type, const std::vector<SockValue>& in, SockValue& out,
              std::string& err) {
    auto mesh_at = [&](size_t i) -> const Mesh* {
        if (i >= in.size() || in[i].type != SockValue::Type::Mesh) return nullptr;
        if (in[i].mesh.positions.empty() || in[i].mesh.faces.empty()) return nullptr;
        return &in[i].mesh;
    };

    if (type == "primitive") {
        PrimType pt;
        if (!parse_prim(in[0].s, pt)) {
            err = "primitive: unknown primitive '" + in[0].s + "'";
            return false;
        }
        Vec3 size = in[1].v;
        if (in[2].i < 3) {
            err = "primitive: segments must be at least 3, got " + std::to_string(in[2].i);
            return false;
        }
        if (pt == PrimType::Plane && size.z == 1 && size.x != 1) size.z = size.x;
        Mesh m = make_primitive(pt, size, in[2].i);
        if (m.faces.empty()) {
            err = "primitive: make_primitive produced no faces";
            return false;
        }
        // The same two steps the `create` op does, and both matter. Curved
        // primitives are smooth-shaded and flat ones are not, which is not only
        // cosmetic: mesh_sync_render welds on (position, normal, uv), so a
        // flat-shaded curved surface cannot share a vertex. And without the sync
        // the render mesh is never built, so displace_mesh, which needs vertex
        // normals, refused the output of this node.
        const bool curved = pt == PrimType::Sphere || pt == PrimType::Cylinder ||
                            pt == PrimType::Cone || pt == PrimType::Torus;
        m.smooth = curved;
        mesh_sync_render(m);
        out = SockValue::of_mesh(std::move(m));
        return true;
    }

    if (type == "mesh_translate" || type == "mesh_rotate" || type == "mesh_scale") {
        const Mesh* src = mesh_at(0);
        if (!src) {
            err = type + ": the mesh input is empty or not a mesh";
            return false;
        }
        Vec3 t{0, 0, 0}, r{0, 0, 0}, s{1, 1, 1};
        if (type == "mesh_translate") t = in[1].v;
        else if (type == "mesh_rotate") r = in[1].v;
        else s = in[1].v;
        if (type == "mesh_scale") {
            if (std::fabs(s.x) < 1e-6f || std::fabs(s.y) < 1e-6f || std::fabs(s.z) < 1e-6f) {
                err = "mesh_scale: factor must be non-zero on every axis";
                return false;
            }
        }
        Mesh out_m;
        mesh_append_transformed(out_m, *src, trs(t, r, s));
        out = SockValue::of_mesh(std::move(out_m));
        return true;
    }

    if (type == "join") {
        const Mesh* a = mesh_at(0);
        const Mesh* b = mesh_at(1);
        if (!a) {
            err = "join: input a is empty or not a mesh";
            return false;
        }
        Mesh out_m = *a;
        if (b) {
            mesh_append_transformed(out_m, *b, Mat4::identity());
        } else {
            err = "join: input b is empty or not a mesh";
            return false;
        }
        out = SockValue::of_mesh(std::move(out_m));
        return true;
    }

    if (type == "union" || type == "difference" || type == "intersect") {
        const Mesh* a = mesh_at(0);
        const Mesh* b = mesh_at(1);
        if (!a || !b) {
            err = type + ": both inputs must be non-empty meshes";
            return false;
        }
        const int mode = type == "union" ? 0 : (type == "difference" ? 1 : 2);
        const int res = in[2].i;
        Mesh out_m;
        if (!boolean_mesh(*a, *b, out_m, mode, res)) {
            err = type + ": the boolean produced no surface at resolution " +
                  std::to_string(res) +
                  ". Disjoint operands give an empty intersection, and a resolution "
                  "that fine may not resolve the overlap.";
            return false;
        }
        out = SockValue::of_mesh(std::move(out_m));
        return true;
    }

    if (type == "remesh") {
        const Mesh* src = mesh_at(0);
        if (!src) {
            err = "remesh: the mesh input is empty or not a mesh";
            return false;
        }
        Mesh out_m;
        if (!remesh_mesh(*src, out_m, in[1].i)) {
            err = "remesh: could not extract a surface at resolution " +
                  std::to_string(in[1].i) +
                  ". The input must be a closed surface; an open one has no interior.";
            return false;
        }
        out = SockValue::of_mesh(std::move(out_m));
        return true;
    }

    if (type == "displace") {
        const Mesh* src = mesh_at(0);
        if (!src) {
            err = "displace: the mesh input is empty or not a mesh";
            return false;
        }
        if (!(in[2].f > 0.0f)) {
            err = "displace: frequency must be greater than 0";
            return false;
        }
        if (in[4].i < 1 || in[4].i > 8) {
            err = "displace: octaves must be 1..8, got " + std::to_string(in[4].i);
            return false;
        }
        Mesh out_m = *src;
        if (!displace_mesh(out_m, in[1].f, in[2].f, in[3].i, in[4].i, true)) {
            err = "displace: could not displace the mesh";
            return false;
        }
        out = SockValue::of_mesh(std::move(out_m));
        return true;
    }

    if (type == "bbox_size") {
        const Mesh* src = mesh_at(0);
        if (!src) {
            err = "bbox_size: the mesh input is empty or not a mesh";
            return false;
        }
        Vec3 lo = src->positions[0], hi = src->positions[0];
        for (const Vec3& p : src->positions) {
            lo = Vec3{std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
            hi = Vec3{std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        }
        out = SockValue::of_vec3(hi - lo);
        return true;
    }

    if (type == "math") {
        const float a = in[0].f, b = in[1].f;
        const std::string& op = in[2].s;
        float r = 0.0f;
        if (op == "add") r = a + b;
        else if (op == "sub") r = a - b;
        else if (op == "mul") r = a * b;
        else if (op == "div") r = b != 0.0f ? a / b : 0.0f;
        else if (op == "min") r = std::min(a, b);
        else if (op == "max") r = std::max(a, b);
        else if (op == "pow") r = std::pow(a, b);
        else {
            err = "math: unknown op '" + op +
                  "'; use add, sub, mul, div, min, max or pow";
            return false;
        }
        out = SockValue::of_float(r);
        return true;
    }

    if (type == "group") {
        out = in.empty() ? SockValue{} : in[0];
        return true;
    }

    // The op algebra: the node wraps one Kilnz op, named by in[0], and the
    // remaining inputs are that op's parameters in graph_op_inputs order.
    // Every branch calls the same kernel the same-named op calls, so the
    // node and the op sequence it stands for produce the same mesh; the
    // only difference is that a node has no scene selection, so anything
    // that needs one (an explicit edge list, a face selection) is refused
    // with the reason instead of being guessed.
    if (type == "op") {
        const std::string& opname = in[0].s;
        const Mesh* src = mesh_at(1);
        if (!src) {
            err = "op '" + opname + "': the mesh input is empty or not a mesh";
            return false;
        }
        Mesh out_m = *src;
        if (opname == "mirror" || opname == "array" || opname == "bevel") {
            // These three are modifiers as well as ops, so the node applies
            // the modifier machinery itself: the same kernels, the same
            // guards (a bevel amount wider than the shortest edge is
            // refused, never silently clamped).
            Modifier mod;
            mod.name = opname;
            if (opname == "mirror") {
                mod.type = ModifierType::Mirror;
                const std::string& ax = in[2].s;
                if (ax == "x" || ax == "+x" || ax == "-x") mod.axis = 0;
                else if (ax == "y" || ax == "+y" || ax == "-y") mod.axis = 1;
                else if (ax == "z" || ax == "+z" || ax == "-z") mod.axis = 2;
                else {
                    err = "op 'mirror': axis must be x, y or z, got '" + ax + "'";
                    return false;
                }
            } else if (opname == "array") {
                mod.type = ModifierType::Array;
                mod.count = in[2].i;
                mod.offset = in[3].v;
                if (mod.count < 2 || mod.count > 16) {
                    err = "op 'array': count must be 2..16, got " +
                          std::to_string(mod.count);
                    return false;
                }
                if (length(mod.offset) < 1e-6f) {
                    err = "op 'array': offset must be non-zero";
                    return false;
                }
            } else {
                mod.type = ModifierType::Bevel;
                mod.amount = in[2].f;
                if (in[3].i == 0) {
                    err = "op 'bevel': an explicit edge list needs a scene "
                          "selection, which a node has no access to — bevel "
                          "all edges (all_edges 1), or use a modifier stack";
                    return false;
                }
                mod.all_edges = true;
            }
            std::string merr;
            if (!apply_modifier(out_m, mod, merr)) {
                err = "op '" + opname + "': " + merr;
                return false;
            }
            mesh_sync_render(out_m);
            out = SockValue::of_mesh(std::move(out_m));
            return true;
        }
        if (opname == "decimate") {
            const float ratio = in[2].f;
            const std::string& method = in[3].s;
            if (!(ratio > 0.0f) || ratio >= 1.0f) {
                err = "op 'decimate': ratio must be in (0, 1), got " +
                      std::to_string(ratio);
                return false;
            }
            if (method != "qem" && method != "cluster") {
                err = "op 'decimate': unknown method '" + method + "'; use qem or cluster";
                return false;
            }
            // The `decimate` op's closed-surface precheck, reused here
            // through mesh_stats: reducing a holed or non-manifold surface
            // returns confident nonsense, so the node refuses it first.
            const MeshStats st = mesh_stats(out_m);
            if (st.boundary_edges > 0 || st.nonmanifold_edges > 0) {
                err = "op 'decimate': the input mesh is not a closed surface (" +
                      std::to_string(st.boundary_edges) + " boundary edge(s), " +
                      std::to_string(st.nonmanifold_edges) +
                      " non-manifold edge(s)). Fix the mesh first";
                return false;
            }
            const bool ok = method == "qem" ? decimate_qem(out_m, ratio, 20000)
                                            : decimate_mesh(out_m, ratio);
            if (!ok) {
                err = "op 'decimate': no valid collapse found at ratio " +
                      std::to_string(ratio) + " (method " + method + ")";
                return false;
            }
            mesh_sync_render(out_m);
            out = SockValue::of_mesh(std::move(out_m));
            return true;
        }
        if (opname == "subdivide") {
            const int cuts = in[2].i;
            if (cuts < 1 || cuts > 3) {
                err = "op 'subdivide': cuts must be 1..3, got " + std::to_string(cuts);
                return false;
            }
            std::vector<int> neu;
            // Empty face list means all faces, the same as the op with no
            // selection.
            if (!subdivide_faces(out_m, {}, cuts, neu)) {
                err = "op 'subdivide': subdivision failed";
                return false;
            }
            mesh_sync_render(out_m);
            out = SockValue::of_mesh(std::move(out_m));
            return true;
        }
        if (opname == "solidify") {
            const float t = in[2].f;
            if (!(t > 0.0f)) {
                err = "op 'solidify': thickness must be greater than 0, got " +
                      std::to_string(t);
                return false;
            }
            if (!solidify_mesh(out_m, t)) {
                err = "op 'solidify': solidify failed";
                return false;
            }
            mesh_sync_render(out_m);
            out = SockValue::of_mesh(std::move(out_m));
            return true;
        }
        if (opname == "extrude" || opname == "inset") {
            const std::string& region = in[2].s;
            const float amt = in[3].f;
            std::vector<int> faces = faces_matching(out_m, region);
            if (faces.empty()) {
                err = "op '" + opname + "': region '" + region +
                      "' matches no faces of the input mesh";
                return false;
            }
            std::vector<int> neu;
            const bool ok = opname == "extrude"
                                ? extrude_faces(out_m, faces, amt, neu)
                                : inset_faces(out_m, faces, amt, neu);
            if (!ok) {
                err = "op '" + opname + "': " + opname + " failed on region '" + region + "'";
                return false;
            }
            mesh_sync_render(out_m);
            out = SockValue::of_mesh(std::move(out_m));
            return true;
        }
        err = "op: unknown op '" + opname + "'";
        return false;
    }

    if (type == "output") {
        if (in.empty() || in[0].type != SockValue::Type::Mesh) {
            err = "output: the mesh input is empty or not a mesh. Link a node that "
                  "produces geometry into it, such as primitive, join, union, "
                  "difference, intersect, remesh or displace";
            return false;
        }
        out = in[0];
        return true;
    }

    err = "unknown node type '" + type + "'";
    return false;
}

/// The socket set of an `op` node, resolved from the op its `op` socket
/// names: the two base sockets, then that op's parameters. The op name must
/// be a literal — a link cannot name an op, and a node with no op set has
/// no parameters to resolve.
bool op_spec_for_node(const GraphNode& n, std::vector<SocketSpec>& spec,
                      std::string& err) {
    const SockIn* op_sock = nullptr;
    for (const SockIn& sk : n.inputs) {
        if (sk.name == "op") {
            op_sock = &sk;
            break;
        }
    }
    if (!op_sock) {
        err = "an 'op' node has no 'op' socket";
        return false;
    }
    if (op_sock->linked()) {
        err = "an 'op' node's 'op' socket must be a literal op name, not a link";
        return false;
    }
    if (!op_sock->literal_set || op_sock->literal.type != SockValue::Type::String ||
        op_sock->literal.s.empty()) {
        err = "an 'op' node needs its 'op' socket set to the Kilnz op it wraps "
              "before its other sockets exist";
        return false;
    }
    const OpSpec* found = find_op_spec(op_sock->literal.s);
    if (!found) {
        std::string known;
        for (const std::string& o : graph_op_names()) {
            if (!known.empty()) known += ", ";
            known += o;
        }
        err = "unknown op '" + op_sock->literal.s +
              "' for an 'op' node. Wrappable ops: " + known;
        return false;
    }
    spec.push_back({"op", SockValue::Type::String, SockValue::of_string("")});
    spec.push_back({"mesh", SockValue::Type::Mesh, SockValue{}});
    for (const SocketSpec& sp : found->params) spec.push_back(sp);
    return true;
}

/// Demand-driven evaluation with cycle detection.
struct Evaluator {
    const NodeGraph& g;
    const std::vector<NodeGraph>* all;
    const Scene* scene;  ///< null when the graph is evaluated without a scene
    std::vector<SockValue> cache;
    std::vector<uint8_t> state;  // 0 unvisited, 1 in progress, 2 done
    std::vector<int> stack;
    std::string error;
    std::string failed;
    int count = 0;

    Evaluator(const NodeGraph& gr, const std::vector<NodeGraph>* a,
              const Scene* s = nullptr)
        : g(gr),
          all(a),
          scene(s),
          cache(gr.nodes.size()),
          state(gr.nodes.size(), 0) {}

    /// Evaluate an instanced graph, applying this node's parameter overrides to a
    /// copy so the original graph is untouched.
    bool eval_group(int idx) {
        const GraphNode& n = g.nodes[static_cast<size_t>(idx)];
        if (!all) {
            error = "group '" + n.name + "': no graph set to resolve against";
            failed = n.name;
            return false;
        }
        const NodeGraph* target = nullptr;
        for (const NodeGraph& cand : *all) {
            if (cand.name == n.target_graph) {
                target = &cand;
                break;
            }
        }
        if (!target) {
            error = "group '" + n.name + "': no graph named '" + n.target_graph + "'";
            failed = n.name;
            return false;
        }
        // A copy, so an instance never mutates the graph it instantiates.
        NodeGraph inst = *target;
        int applied = 0;
        for (std::size_t k = 0; k < n.inputs.size() && k < inst.params.size(); ++k) {
            const SockIn& sock = n.inputs[k];
            if (sock.linked()) continue;  // a wired parameter is driven by the link
            const GraphParam& prm = inst.params[k];
            const int ti = inst.find_node(prm.node);
            GraphNode* tn = inst.node_at(ti);
            if (!tn) continue;
            for (SockIn& ts : tn->inputs) {
                if (ts.name == prm.socket) {
                    ts.literal = sock.literal;
                    ts.literal_set = true;
                    ++applied;
                    break;
                }
            }
        }
        if (applied == 0) {
            error = "group '" + n.name + "' overrode nothing: none of its parameters "
                    "matched a socket in '" + inst.name + "'";
            failed = n.name;
            return false;
        }
        const GraphResult r = evaluate_graph_in(*all, inst, -1, scene);
        if (!r.ok) {
            error = "group '" + n.name + "' instantiating '" + inst.name + "': " + r.error;
            failed = n.name;
            return false;
        }
        cache[static_cast<size_t>(idx)] = SockValue::of_mesh(r.mesh);
        state[static_cast<size_t>(idx)] = 2;
        ++count;
        return true;
    }

    /// Read a mesh out of the scene for a `scene_mesh` node: by mesh name
    /// first, then by mesh-node name. With stack set (the default), the
    /// mesh's modifier stack is evaluated through the same
    /// evaluate_modifiers the `modifier_eval` op reports on, so the graph
    /// sees the modified mesh, not the base — that is the composition
    /// between the graph and the P9 slice 1 stack. With stack clear the
    /// base mesh is copied as it is. A missing mesh, or a stack that fails
    /// on the mesh it is given, is refused with the reason named.
    bool resolve_scene_mesh(const GraphNode& n, const std::vector<SockValue>& ins,
                            SockValue& out, std::string& err) {
        const std::string& name = ins[0].s;
        const int use_stack = ins[1].i;
        if (!scene) {
            err = "scene_mesh '" + n.name +
                  "': no scene to read from — this graph was evaluated without one";
            return false;
        }
        const Mesh* found = nullptr;
        for (const Mesh& m : scene->meshes) {
            if (m.name == name) {
                found = &m;
                break;
            }
        }
        if (!found) {
            for (const Node& nd : scene->nodes) {
                if (nd.name == name && nd.type == NodeType::Mesh && nd.mesh >= 0 &&
                    nd.mesh < static_cast<int>(scene->meshes.size())) {
                    found = &scene->meshes[static_cast<size_t>(nd.mesh)];
                    break;
                }
            }
        }
        if (!found) {
            std::string known;
            for (const Mesh& m : scene->meshes) {
                if (!known.empty()) known += ", ";
                known += m.name;
            }
            err = "scene_mesh '" + n.name + "': no mesh or mesh node named '" + name +
                  "'" + (known.empty() ? " (the scene has no meshes)"
                                       : " (meshes in the scene: " + known + ")");
            return false;
        }
        Mesh copy = *found;
        if (use_stack != 0 && !found->modifiers.empty()) {
            std::string merr;
            if (!evaluate_modifiers(*found, copy, merr)) {
                err = "scene_mesh '" + n.name + "': the modifier stack on '" + name +
                      "' failed: " + merr;
                return false;
            }
        }
        out = SockValue::of_mesh(std::move(copy));
        return true;
    }

    bool eval(int idx) {
        if (idx < 0 || idx >= static_cast<int>(g.nodes.size())) {
            error = "no node at index " + std::to_string(idx);
            return false;
        }
        if (state[static_cast<size_t>(idx)] == 2) return true;
        if (state[static_cast<size_t>(idx)] == 1) {
            // Walk back to the node that closed the loop so the message names it.
            error = "cycle: node '" + g.nodes[static_cast<size_t>(idx)].name + "' is already "
                    "being evaluated";
            for (int s : stack) {
                if (s == idx) {
                    error += " (via '";
                    for (int t : stack) error += g.nodes[static_cast<size_t>(t)].name + "' -> '";
                    error += g.nodes[static_cast<size_t>(idx)].name + "')";
                    break;
                }
            }
            failed = g.nodes[static_cast<size_t>(idx)].name;
            return false;
        }
        const GraphNode& n = g.nodes[static_cast<size_t>(idx)];
        if (n.type == "group") {
            return eval_group(idx);
        }
        state[static_cast<size_t>(idx)] = 1;
        stack.push_back(idx);

        // The socket set a node takes. For most types it is the static
        // registry; for an `op` node it depends on which op the node wraps,
        // so it is resolved from the node's `op` literal here, and a node
        // with no op set — or an op the table does not wrap — fails naming
        // the node and what it needs.
        std::vector<SocketSpec> spec;
        if (n.type == "op") {
            std::string op_err;
            if (!op_spec_for_node(n, spec, op_err)) {
                error = op_err;
                failed = n.name;
                stack.pop_back();
                return false;
            }
        } else {
            const NodeDef* def = find_def(n.type);
            if (!def) {
                error = "unknown node type '" + n.type + "'";
                failed = n.name;
                return false;
            }
            spec = def->inputs;
        }
        std::vector<SockValue> ins;
        ins.reserve(spec.size());
        for (size_t k = 0; k < spec.size(); ++k) {
            const SockIn* sock = nullptr;
            for (const SockIn& candidate : n.inputs) {
                if (candidate.name == spec[k].name) {
                    sock = &candidate;
                    break;
                }
            }
            SockValue got;
            if (sock && sock->linked()) {
                if (!eval(sock->link_node)) {
                    stack.pop_back();
                    return false;
                }
                got = cache[static_cast<size_t>(sock->link_node)];
            } else if (sock) {
                got = sock->literal;
            } else {
                got = spec[k].def;
            }
            SockValue coerced;
            std::string cerr;
            if (spec[k].type == SockValue::Type::Mesh && got.type != SockValue::Type::Mesh) {
                // Left at its default, a mesh socket is legitimately empty and the
                // node reports that. Set to something else, it is a type error, and
                // saying "the output node did not produce a mesh" instead would hide
                // the actual mistake.
                if (sock && sock->literal_set) {
                    error = std::string("input '") + spec[k].name + "': cannot use a " +
                            type_name(got.type) + " where a mesh is expected";
                    failed = n.name;
                    stack.pop_back();
                    return false;
                }
                coerced = got;
            } else if (!coerce(got, spec[k].type, coerced, cerr)) {
                error = std::string("input '") + spec[k].name + "': " + cerr;
                failed = n.name;
                stack.pop_back();
                return false;
            }
            ins.push_back(std::move(coerced));
        }
        // `scene_mesh` reads out of the scene rather than computing from its
        // inputs, so it is resolved here, where the scene is in reach, and
        // never reaches run_node.
        if (n.type == "scene_mesh") {
            SockValue resolved;
            std::string serr;
            if (!resolve_scene_mesh(n, ins, resolved, serr)) {
                error = serr;
                failed = n.name;
                stack.pop_back();
                return false;
            }
            cache[static_cast<size_t>(idx)] = std::move(resolved);
            state[static_cast<size_t>(idx)] = 2;
            stack.pop_back();
            ++count;
            return true;
        }
        SockValue out;
        std::string err;
        if (!run_node(n.type, ins, out, err)) {
            error = err;
            failed = n.name;
            stack.pop_back();
            return false;
        }
        cache[static_cast<size_t>(idx)] = std::move(out);
        state[static_cast<size_t>(idx)] = 2;
        stack.pop_back();
        ++count;
        return true;
    }
};

}  // namespace

/// Serialize graphs by node and socket name rather than by index.
///
/// Names rather than indices, so a graph survives a rebuild that renumbers
/// nodes; indices would silently rewire on the next edit. Shared by the undo
/// snapshot, the json sidecar and the glTF export, so there is one format and one
/// implementation of it.
nlohmann::json graph_to_json(const NodeGraph& g) {
    nlohmann::json jg = nlohmann::json::object();
    jg["name"] = g.name;
    jg["output_node"] = g.output_node >= 0 &&
                                g.output_node < static_cast<int>(g.nodes.size())
                            ? g.nodes[static_cast<size_t>(g.output_node)].name
                            : std::string();
    // Exposed parameters, in the same shape graphs_from_json reads: without
    // them a group node in another graph could not be instantiated after a
    // save/load, because the target graph would have no parameters to bind.
    jg["params"] = nlohmann::json::array();
    for (const GraphParam& prm : g.params) {
        nlohmann::json jp = nlohmann::json::object();
        jp["name"] = prm.name;
        jp["type"] = static_cast<int>(prm.type);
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
        jg["params"].push_back(std::move(jp));
    }
    jg["nodes"] = nlohmann::json::array();
    for (const GraphNode& n : g.nodes) {
        nlohmann::json jn = nlohmann::json::object();
        jn["name"] = n.name;
        jn["type"] = n.type;
        if (!n.target_graph.empty()) jn["target_graph"] = n.target_graph;
        jn["x"] = n.x;
        jn["y"] = n.y;
        jn["sockets"] = nlohmann::json::array();
        for (const SockIn& sk : n.inputs) {
            nlohmann::json js = nlohmann::json::object();
            js["name"] = sk.name;
            if (sk.linked() && sk.link_node >= 0 &&
                sk.link_node < static_cast<int>(g.nodes.size())) {
                js["from"] = g.nodes[static_cast<size_t>(sk.link_node)].name;
                js["from_socket"] = sk.link_sock;
            } else {
                js["set"] = sk.literal_set;
                if (sk.literal.type == SockValue::Type::Vec3) {
                    js["value"] = nlohmann::json::array(
                        {sk.literal.v.x, sk.literal.v.y, sk.literal.v.z});
                } else if (sk.literal.type == SockValue::Type::String) {
                    js["value"] = sk.literal.s;
                } else if (sk.literal.type == SockValue::Type::Int) {
                    js["value"] = sk.literal.i;
                } else {
                    js["value"] = sk.literal.f;
                }
            }
            jn["sockets"].push_back(std::move(js));
        }
        jg["nodes"].push_back(std::move(jn));
    }
    return jg;
}


/// Apply the stored literal values of one node's sockets onto its seeded
/// inputs, by socket name. Links are skipped here — their targets are
/// resolved by name in the second pass.
void apply_stored_sockets(GraphNode& n, const nlohmann::json& jn) {
    if (!(jn.contains("sockets") && jn["sockets"].is_array())) return;
    for (const auto& js : jn["sockets"]) {
        const std::string sn = js.value("name", "");
        for (SockIn& sk : n.inputs) {
            if (sk.name != sn) continue;
            if (js.contains("from")) {
                // Link target resolved by name in the second pass.
            } else {
                sk.literal_set = js.value("set", false);
                if (js.contains("value")) {
                    const auto& jv = js["value"];
                    if (jv.is_array() && jv.size() >= 3) {
                        sk.literal = SockValue::of_vec3(
                            {jv[0].get<float>(), jv[1].get<float>(), jv[2].get<float>()});
                    } else if (jv.is_string()) {
                        sk.literal = SockValue::of_string(jv.get<std::string>());
                    } else if (jv.is_number_integer()) {
                        sk.literal = SockValue::of_int(jv.get<int>());
                    } else {
                        sk.literal = SockValue::of_float(jv.get<float>());
                    }
                }
            }
            break;
        }
    }
}

/// Read graphs back, resolving links in a second pass because a node may be
/// linked to one that has not been created yet.
void graphs_from_json(const nlohmann::json& arr, std::vector<NodeGraph>& out) {
    out.clear();
    if (!arr.is_array()) return;
    for (const auto& jg : arr) {
        NodeGraph g;
        g.name = jg.value("name", "Graph");
        const std::string out_name = jg.value("output_node", std::string());
        if (jg.contains("params") && jg["params"].is_array()) {
            for (const auto& jp : jg["params"]) {
                GraphParam prm;
                prm.name = jp.value("name", "");
                prm.type = static_cast<SockValue::Type>(jp.value("type", 0));
                prm.node = jp.value("node", "");
                prm.socket = jp.value("socket", "");
                if (jp.contains("default")) {
                    const auto& jd = jp["default"];
                    if (jd.is_array() && jd.size() >= 3) {
                        prm.def = SockValue::of_vec3(
                            {jd[0].get<float>(), jd[1].get<float>(), jd[2].get<float>()});
                    } else if (jd.is_string()) {
                        prm.def = SockValue::of_string(jd.get<std::string>());
                    } else if (jd.is_number_integer()) {
                        prm.def = SockValue::of_int(jd.get<int>());
                    } else {
                        prm.def = SockValue::of_float(jd.get<float>());
                    }
                }
                if (!prm.name.empty() && !prm.node.empty()) g.params.push_back(std::move(prm));
            }
        }
        if (jg.contains("nodes") && jg["nodes"].is_array()) {
            for (const auto& jn : jg["nodes"]) {
                GraphNode n;
                n.name = jn.value("name", "node");
                n.type = graph_canonical_node_type(jn.value("type", ""));
                n.target_graph = jn.value("target_graph", "");
                n.x = jn.value("x", 0);
                n.y = jn.value("y", 0);
                // Sockets are seeded from the registry so a socket added by a
                // later version still exists, then the stored values are applied.
                if (n.type == "op") {
                    // An `op` node's sockets depend on which op it wraps, so
                    // the stored `op` literal is read first and the node is
                    // seeded from that op's parameters; a stored op the table
                    // no longer wraps keeps only its two base sockets, and
                    // evaluation refuses it by name rather than loading a
                    // node that silently means something else.
                    std::string stored_op;
                    if (jn.contains("sockets") && jn["sockets"].is_array()) {
                        for (const auto& js : jn["sockets"]) {
                            if (js.value("name", "") == "op" && js.contains("value") &&
                                js["value"].is_string()) {
                                stored_op = js["value"].get<std::string>();
                            }
                        }
                    }
                    for (const auto& sp : graph_node_inputs("op")) {
                        SockIn sk;
                        sk.name = sp.first;
                        sk.literal = graph_socket_default("op", sp.first);
                        n.inputs.push_back(sk);
                    }
                    if (const OpSpec* spec = find_op_spec(stored_op)) {
                        for (const SocketSpec& ssp : spec->params) {
                            SockIn sk;
                            sk.name = ssp.name;
                            sk.literal = ssp.def;
                            n.inputs.push_back(sk);
                        }
                    }
                } else if (n.type == "group") {
                    // A `group` node's sockets are the target graph's
                    // parameters, and the target may not be loaded yet — it
                    // is seeded in the second pass, once every graph is in.
                } else {
                    for (const auto& sp : graph_node_inputs(n.type)) {
                        SockIn sk;
                        sk.name = sp.first;
                        sk.literal = graph_socket_default(n.type, sp.first);
                        n.inputs.push_back(sk);
                    }
                }
                apply_stored_sockets(n, jn);
                g.nodes.push_back(std::move(n));
            }
        }
        if (!out_name.empty()) g.output_node = g.find_node(out_name);
        out.push_back(std::move(g));
    }
    // Second pass for links, now that every node name is known — and for
    // group-node sockets, now that every target graph is loaded.
    size_t gi = 0;
    for (const auto& jg : arr) {
        if (gi >= out.size()) break;
        NodeGraph& g = out[gi++];
        if (!(jg.contains("nodes") && jg["nodes"].is_array())) continue;
        for (const auto& jn : jg["nodes"]) {
            const int to_i = g.find_node(jn.value("name", ""));
            if (to_i < 0) continue;
            GraphNode* to = g.node_at(to_i);
            if (to->type == "group" && to->inputs.empty() && !to->target_graph.empty()) {
                for (const GraphParam& prm : graph_group_params(out, to->target_graph)) {
                    SockIn sk;
                    sk.name = prm.name;
                    sk.literal = prm.def;
                    to->inputs.push_back(sk);
                }
                apply_stored_sockets(*to, jn);
            }
            if (!(jn.contains("sockets") && jn["sockets"].is_array())) continue;
            for (const auto& js : jn["sockets"]) {
                if (!js.contains("from")) continue;
                const int from_i = g.find_node(js.value("from", ""));
                const std::string sn = js.value("name", "");
                if (from_i < 0) continue;
                for (SockIn& sk : to->inputs) {
                    if (sk.name == sn) {
                        sk.link_node = from_i;
                        sk.link_sock = js.value("from_socket", 0);
                        break;
                    }
                }
            }
        }
    }
}

nlohmann::json graphs_to_json(const std::vector<NodeGraph>& graphs) {
    nlohmann::json arr = nlohmann::json::array();
    for (const NodeGraph& g : graphs) arr.push_back(graph_to_json(g));
    return arr;
}

std::vector<std::string> graph_node_types() {
    std::vector<std::string> out;
    for (const NodeDef& d : registry()) out.push_back(d.type);
    // `group` is not in the static registry — its sockets come from the
    // target graph — but it is a real node type and must be listed.
    out.push_back("group");
    return out;
}

std::vector<std::string> graph_op_names() {
    std::vector<std::string> out;
    for (const OpSpec& s : op_table()) out.push_back(s.op);
    return out;
}

std::vector<std::pair<std::string, SockValue::Type>> graph_op_inputs(
    const std::string& op) {
    std::vector<std::pair<std::string, SockValue::Type>> out;
    const OpSpec* s = find_op_spec(op);
    if (!s) return out;
    for (const SocketSpec& sp : s->params) out.emplace_back(sp.name, sp.type);
    return out;
}

bool graph_op_reseed(GraphNode& n, std::string& err) {
    const SockIn* op_sock = nullptr;
    for (const SockIn& sk : n.inputs) {
        if (sk.name == "op") {
            op_sock = &sk;
            break;
        }
    }
    if (!op_sock || !op_sock->literal_set || op_sock->literal.type != SockValue::Type::String ||
        op_sock->literal.s.empty()) {
        err = "an 'op' node needs its 'op' socket set to the Kilnz op it wraps "
              "before its other sockets exist";
        return false;
    }
    const OpSpec* spec = find_op_spec(op_sock->literal.s);
    if (!spec) {
        std::string known;
        for (const std::string& o : graph_op_names()) {
            if (!known.empty()) known += ", ";
            known += o;
        }
        err = "unknown op '" + op_sock->literal.s +
              "' for an 'op' node. Wrappable ops: " + known;
        return false;
    }
    // Keep the `op` and `mesh` sockets exactly as they are — a linked mesh
    // stays linked — and replace everything else with the new op's
    // parameters at their defaults.
    std::vector<SockIn> kept;
    for (const SockIn& sk : n.inputs) {
        if (sk.name == "op" || sk.name == "mesh") kept.push_back(sk);
    }
    n.inputs = std::move(kept);
    for (const SocketSpec& sp : spec->params) {
        SockIn sk;
        sk.name = sp.name;
        sk.literal = sp.def;
        n.inputs.push_back(std::move(sk));
    }
    return true;
}

SockValue graph_socket_default(const std::string& type, const std::string& input) {
    const NodeDef* d = find_def(type);
    if (!d) return SockValue{};
    for (const SocketSpec& s : d->inputs) {
        if (input == s.name) return s.def;
    }
    return SockValue{};
}

std::vector<std::pair<std::string, SockValue::Type>> graph_node_inputs(
    const std::string& type) {
    std::vector<std::pair<std::string, SockValue::Type>> out;
    const NodeDef* d = find_def(type);
    if (!d) return out;
    for (const SocketSpec& s : d->inputs) out.emplace_back(s.name, s.type);
    return out;
}

std::vector<GraphParam> graph_group_params(const std::vector<NodeGraph>& all,
                                           const std::string& target) {
    for (const NodeGraph& g : all) {
        if (g.name == target) return g.params;
    }
    return {};
}

std::vector<std::pair<std::string, SockValue::Type>> graph_group_inputs(
    const std::vector<NodeGraph>& all, const std::string& target) {
    std::vector<std::pair<std::string, SockValue::Type>> out;
    for (const GraphParam& p : graph_group_params(all, target)) {
        out.emplace_back(p.name, p.type);
    }
    return out;
}

GraphResult evaluate_graph_in(const std::vector<NodeGraph>& all, const NodeGraph& g,
                              int forced_output, const Scene* scene) {
    GraphResult r;
    if (g.nodes.empty()) {
        r.error = "the graph has no nodes";
        return r;
    }
    int out_idx = forced_output;
    if (out_idx < 0) out_idx = g.output_node;
    if (out_idx < 0) {
        r.error =
            "the graph has no output node. Add one with "
            "graph_node type=output and link a mesh into it.";
        return r;
    }
    const GraphNode* outn = g.node_at(out_idx);
    if (!outn) {
        r.error = "output node index " + std::to_string(out_idx) + " is out of range";
        return r;
    }
    if (outn->type != "output") {
        r.error = "node '" + outn->name + "' is type '" + outn->type +
                  "', not an output node";
        r.failed_node = outn->name;
        return r;
    }
    // Cross-graph cycle check up front. Doing it here rather than with a stack in
    // the evaluator means the message can name the whole path, and it costs one
    // walk of the instantiation graph instead of a guard on every node visit.
    {
        std::vector<std::string> chain{g.name};
        std::function<bool(const std::string&)> walk = [&](const std::string& name) {
            for (const NodeGraph& cand : all) {
                if (cand.name != name) continue;
                for (const GraphNode& n : cand.nodes) {
                    if (n.type != "group") continue;
                    for (const std::string& open : chain) {
                        if (open == n.target_graph) {
                            r.error = "cycle: '" + n.name + "' in '" + name + "' instantiates '" +
                                      n.target_graph + "', which is already being evaluated";
                            r.failed_node = n.name;
                            return true;
                        }
                    }
                    chain.push_back(n.target_graph);
                    if (walk(n.target_graph)) return true;
                    chain.pop_back();
                }
            }
            return false;
        };
        if (walk(g.name)) return r;
    }

    Evaluator ev(g, &all, scene);
    if (!ev.eval(out_idx)) {
        r.error = ev.error;
        r.failed_node = ev.failed;
        return r;
    }
    const SockValue& v = ev.cache[static_cast<size_t>(out_idx)];
    if (v.type != SockValue::Type::Mesh || v.mesh.faces.empty()) {
        r.error = "the output node did not produce a mesh. It must be linked to a node "
                  "that produces geometry, such as primitive, join, union, difference, "
                  "intersect, remesh or displace.";
        r.failed_node = outn->name;
        return r;
    }
    r.ok = true;
    r.nodes_evaluated = ev.count;
    r.mesh = v.mesh;
    r.stats = mesh_stats(r.mesh);
    // One outcome row per node, so an agent can check each step of the
    // graph instead of only the output. Nodes the demand-driven evaluator
    // never reached report evaluated=false and no measurements — they ran
    // nothing, and saying otherwise would be a fabrication.
    for (size_t i = 0; i < g.nodes.size(); ++i) {
        GraphNodeOutcome oc;
        oc.name = g.nodes[i].name;
        oc.type = g.nodes[i].type;
        if (ev.state[i] != 2) {
            r.node_outcomes.push_back(std::move(oc));
            continue;
        }
        oc.evaluated = true;
        const SockValue& cv = ev.cache[i];
        switch (cv.type) {
            case SockValue::Type::Mesh: {
                oc.value_type = "mesh";
                oc.stats = mesh_stats(cv.mesh);
                oc.volume = std::fabs(oc.stats.signed_volume);
                if (!cv.mesh.positions.empty()) {
                    oc.have_bounds = true;
                    Vec3 lo = cv.mesh.positions[0], hi = cv.mesh.positions[0];
                    for (const Vec3& p : cv.mesh.positions) {
                        lo = Vec3{std::min(lo.x, p.x), std::min(lo.y, p.y),
                                  std::min(lo.z, p.z)};
                        hi = Vec3{std::max(hi.x, p.x), std::max(hi.y, p.y),
                                  std::max(hi.z, p.z)};
                    }
                    oc.bmin[0] = lo.x;
                    oc.bmin[1] = lo.y;
                    oc.bmin[2] = lo.z;
                    oc.bmax[0] = hi.x;
                    oc.bmax[1] = hi.y;
                    oc.bmax[2] = hi.z;
                }
                break;
            }
            case SockValue::Type::Float:
                oc.value_type = "float";
                oc.f = cv.f;
                break;
            case SockValue::Type::Int:
                oc.value_type = "int";
                oc.i = cv.i;
                break;
            case SockValue::Type::Vec3:
                oc.value_type = "vec3";
                oc.v = cv.v;
                break;
            case SockValue::Type::String:
                oc.value_type = "string";
                oc.s = cv.s;
                break;
        }
        r.node_outcomes.push_back(std::move(oc));
    }
    return r;
}

GraphResult evaluate_graph(const NodeGraph& g, int forced_output) {
    // Single-graph convenience: the graph itself is the only catalog entry
    // that `group` nodes can resolve against.
    return evaluate_graph_in({g}, g, forced_output);
}

}  // namespace kiln
