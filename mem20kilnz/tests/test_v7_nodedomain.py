"""v7 slice 10 — node graphs domain.

Sixth audit-domain slice: the Blender gap audit's NEW node-graphs
domain (57 real gaps, 15 of the top-200) filled with native
instruments, not Blender's tools. Zone/mask/group editor verbs,
backdrop sampling, view layers and clipboard/selection state struck
as rebranding or already covered (TODO.md). Kilnz already had two
real graph systems (procedural op graph + material shader graph);
what survived measures and repairs them: topology/reachability/dead
nodes/cycles, socket and parameter audits predicting evaluation
failures, group dependency tree, measured evaluation cost, declared
parameter sweep, shader value ranges, prune/link repair, composed
domain audit/repair.
15 new own-design ops: 1363 -> 1378, AI-only 1093 -> 1108.

Acceptance: planted dead node, type-mismatched link, link cycle and
unset mesh input are named before evaluation; prune/repair remove
exactly the planted defects with before/after counts; a parameter
sweep measures output volume moving with array count and leaves the
scene untouched; group recursion is named; shader out-of-range
literal is named; refusals by name.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

OPS = (
    "graph_topology_report", "graph_socket_audit", "graph_parameter_audit",
    "graph_group_dependency_report", "graph_cost_report", "graph_param_sweep",
    "shader_topology_report", "shader_socket_audit",
    "shader_value_range_report", "graph_domain_audit",
    "graph_dead_node_prune", "graph_link_repair", "shader_dead_node_prune",
    "shader_link_repair", "graph_domain_repair_pass",
)


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _graph(kiln, name="g"):
    kiln.op({"op": "graph_create", "name": name})


def _node(kiln, g, ntype, name, **kw):
    kiln.op({"op": "graph_node", "graph": g, "type": ntype, "name": name, **kw})


def _link(kiln, g, to, socket, frm):
    kiln.op({"op": "graph_link", "graph": g, "node": to, "socket": socket,
             "from": frm})


def _cube_graph(kiln, g="g"):
    """primitive cube (size 2) -> output, plus a dead primitive."""
    _graph(kiln, g)
    _node(kiln, g, "primitive", "A")
    kiln.op({"op": "graph_set", "graph": g, "node": "A", "socket": "size",
             "value": [2, 2, 2]})
    _node(kiln, g, "primitive", "Dead")
    _node(kiln, g, "output", "o")
    _link(kiln, g, "o", "mesh", "A")
    return g


def test_op_surface(kiln):
    assert kiln.ping()["ops"] == 1558
    names = kiln.op_names()
    for n in OPS:
        assert n in names


def test_topology_dead_and_cost(kiln):
    kiln.reset()
    _cube_graph(kiln)
    t = op(kiln, {"op": "graph_topology_report", "graph": "g"})
    assert t["nodes"] == 3 and t["links"] == 1
    assert t["dead_nodes"] == ["Dead"] and t["dead_count"] == 1
    assert t["reachable_from_output"] == 2
    assert t["max_depth"] == 1 and not t["has_cycle"]
    assert t["output_node"] == "o"
    c = op(kiln, {"op": "graph_cost_report", "graph": "g"})
    assert c["evaluated"] and c["nodes_evaluated"] == 2
    assert c["output_faces"] == 12  # triangulated cube
    assert abs(c["output_volume"] - 8.0) < 1e-6
    assert c["face_work"] >= c["output_faces"]
    assert c["heaviest_node"] in ("A", "o")


def test_socket_audit_names_planted_defects(kiln):
    kiln.reset()
    _graph(kiln)
    _node(kiln, "g", "math", "M")
    _node(kiln, "g", "mesh_translate", "T")   # mesh socket fed a float
    _link(kiln, "g", "T", "mesh", "M")
    _node(kiln, "g", "join", "J")             # b left unset
    _link(kiln, "g", "J", "a", "T")
    _node(kiln, "g", "output", "o")
    _link(kiln, "g", "o", "mesh", "J")
    a = op(kiln, {"op": "graph_socket_audit", "graph": "g"})
    codes = {i["code"] for i in a["issues"]}
    assert "link_type_mismatch" in codes
    assert "unset_mesh_input" in codes
    assert not a["healthy"]
    # Repair drops the bad link; the unset input remains named.
    r = op(kiln, {"op": "graph_link_repair", "graph": "g"})
    assert r["repaired_count"] == 1
    assert r["repaired"][0]["reason"] == "link_type_mismatch"
    # Mismatch becomes an honestly-named unset mesh input.
    assert r["issues_after"] == r["issues_before"]
    a2 = op(kiln, {"op": "graph_socket_audit", "graph": "g"})
    codes2 = {i["code"] for i in a2["issues"]}
    assert "link_type_mismatch" not in codes2
    assert "unset_mesh_input" in codes2


def test_cycle_named_and_prune(kiln):
    kiln.reset()
    _cube_graph(kiln)
    _node(kiln, "g", "mesh_translate", "X")
    _node(kiln, "g", "mesh_translate", "Y")
    _link(kiln, "g", "X", "mesh", "Y")
    _link(kiln, "g", "Y", "mesh", "X")
    t = op(kiln, {"op": "graph_topology_report", "graph": "g"})
    assert t["has_cycle"]
    assert "X" in t["cycle"] and "Y" in t["cycle"]
    p = op(kiln, {"op": "graph_dead_node_prune", "graph": "g"})
    assert set(p["removed"]) == {"Dead", "X", "Y"}
    assert p["nodes_before"] == 5 and p["nodes_after"] == 2
    t2 = op(kiln, {"op": "graph_topology_report", "graph": "g"})
    assert t2["dead_count"] == 0 and not t2["has_cycle"]
    # The pruned graph still evaluates to the same cube.
    c = op(kiln, {"op": "graph_cost_report", "graph": "g"})
    assert c["evaluated"] and abs(c["output_volume"] - 8.0) < 1e-6


def _parts(kiln):
    _graph(kiln, "parts")
    _node(kiln, "parts", "primitive", "A")
    kiln.op({"op": "graph_set", "graph": "parts", "node": "A",
             "socket": "size", "value": [2, 2, 2]})
    _node(kiln, "parts", "op", "arr")
    kiln.op({"op": "graph_set", "graph": "parts", "node": "arr",
             "socket": "op", "value": "array"})
    kiln.op({"op": "graph_set", "graph": "parts", "node": "arr",
             "socket": "offset", "value": [3, 0, 0]})
    _link(kiln, "parts", "arr", "mesh", "A")
    _node(kiln, "parts", "output", "o")
    _link(kiln, "parts", "o", "mesh", "arr")
    kiln.op({"op": "graph_param", "graph": "parts", "name": "count",
             "node": "arr", "socket": "count", "value": 3})


def test_param_audit_sweep_and_group_tree(kiln):
    kiln.reset()
    _parts(kiln)
    pa = op(kiln, {"op": "graph_parameter_audit", "graph": "parts"})
    assert pa["healthy"] and pa["param_count"] == 1
    assert pa["params"][0]["bound"]
    sw = op(kiln, {"op": "graph_param_sweep", "graph": "parts",
                   "param": "count", "values": [2, 3, 4]})
    vols = [r["volume"] for r in sw["rows"]]
    assert vols == pytest.approx([16.0, 24.0, 32.0], abs=1e-6)
    assert sw["volume_range"] == pytest.approx(16.0, abs=1e-6)
    # Sweep is read-only: the graph still evaluates at its default.
    c = op(kiln, {"op": "graph_cost_report", "graph": "parts"})
    assert abs(c["output_volume"] - 24.0) < 1e-6
    # Group instantiation + dependency tree.
    _graph(kiln, "main")
    _node(kiln, "main", "group", "inst", target="parts")
    _node(kiln, "main", "output", "o")
    _link(kiln, "main", "o", "mesh", "inst")
    dep = op(kiln, {"op": "graph_group_dependency_report", "graph": "main"})
    assert dep["healthy"] and dep["edge_count"] == 1
    assert dep["edges"][0]["to_graph"] == "parts" and dep["max_depth"] >= 1
    pa2 = op(kiln, {"op": "graph_parameter_audit", "graph": "parts"})
    assert pa2["params"][0]["instances"] == 1


def test_shader_domain(kiln):
    kiln.reset()
    kiln.op({"op": "shader_create", "name": "Brass"})
    kiln.op({"op": "shader_node", "graph": "Brass", "type": "color",
             "name": "Gold"})
    kiln.op({"op": "shader_set", "graph": "Brass", "node": "Gold",
             "socket": "color", "value": [0.8, 0.6, 0.2]})
    kiln.op({"op": "shader_node", "graph": "Brass", "type": "value",
             "name": "Dead"})
    kiln.op({"op": "shader_node", "graph": "Brass", "type": "output",
             "name": "Out"})
    kiln.op({"op": "shader_link", "graph": "Brass", "node": "Out",
             "socket": "base_color", "from": "Gold"})
    # Planted: colour (vec3) into metallic (float), roughness literal 1.5.
    kiln.op({"op": "shader_link", "graph": "Brass", "node": "Out",
             "socket": "metallic", "from": "Gold"})
    kiln.op({"op": "shader_set", "graph": "Brass", "node": "Out",
             "socket": "roughness", "value": 1.5})
    t = op(kiln, {"op": "shader_topology_report", "graph": "Brass"})
    assert t["dead_nodes"] == ["Dead"]
    a = op(kiln, {"op": "shader_socket_audit", "graph": "Brass"})
    assert "link_type_mismatch" in {i["code"] for i in a["issues"]}
    vr = op(kiln, {"op": "shader_value_range_report", "graph": "Brass"})
    assert vr["literal_issue_count"] >= 1
    assert any(i["socket"] == "roughness" for i in vr["issues"])
    assert not vr["healthy"]
    r = op(kiln, {"op": "shader_link_repair", "graph": "Brass"})
    assert r["repaired_count"] == 1
    p = op(kiln, {"op": "shader_dead_node_prune", "graph": "Brass"})
    assert p["removed"] == ["Dead"]
    # Fix the literal; the graph then evaluates clean.
    kiln.op({"op": "shader_set", "graph": "Brass", "node": "Out",
             "socket": "roughness", "value": 0.25})
    vr2 = op(kiln, {"op": "shader_value_range_report", "graph": "Brass"})
    assert vr2["healthy"] and vr2["evaluated"]
    assert vr2["material"]["roughness"] == pytest.approx(0.25)


def test_domain_audit_and_repair_pass(kiln):
    kiln.reset()
    _cube_graph(kiln)
    kiln.op({"op": "shader_create", "name": "S"})
    kiln.op({"op": "shader_node", "graph": "S", "type": "value", "name": "V"})
    kiln.op({"op": "shader_node", "graph": "S", "type": "output", "name": "Out"})
    d = op(kiln, {"op": "graph_domain_audit"})
    assert d["graph_count"] == 1 and d["shader_count"] == 1
    assert d["total_dead_nodes"] == 2 and not d["healthy"]
    r = op(kiln, {"op": "graph_domain_repair_pass"})
    assert r["nodes_pruned"] == 2
    assert r["after"]["total_dead_nodes"] == 0
    assert r["healthy"]


def test_refusals_by_name(kiln):
    kiln.reset()
    with pytest.raises(OpFailed, match="no graph named 'ghost'"):
        kiln.op({"op": "graph_topology_report", "graph": "ghost"})
    with pytest.raises(OpFailed, match="no shader graph named 'ghost'"):
        kiln.op({"op": "shader_socket_audit", "graph": "ghost"})
    _cube_graph(kiln)
    with pytest.raises(OpFailed, match="exposes no parameter named 'nope'"):
        kiln.op({"op": "graph_param_sweep", "graph": "g", "param": "nope",
                 "values": [1]})
    _parts(kiln)
    with pytest.raises(OpFailed, match="does not match parameter type"):
        kiln.op({"op": "graph_param_sweep", "graph": "parts",
                 "param": "count", "values": ["many"]})
    with pytest.raises(OpFailed, match="at most 32"):
        kiln.op({"op": "graph_param_sweep", "graph": "parts",
                 "param": "count", "values": list(range(33))})
    # DSL verbs reach the same ops.
    kiln.command("graph_topology_report g")
    kiln.command("graph_domain_audit")
