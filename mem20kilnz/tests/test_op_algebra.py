"""Tests for the P9 slice 2 op algebra.

The claim is that a graph node of type `op` IS the Kilnz op it names, not a
second implementation of it: it calls the same kernel the op calls, so a
graph and the op sequence it stands for produce the same mesh. The
comparison goes through the exported file on both sides (triangles and
signed volume from mesh_metrics), because the mesh ops return no geometry
in their data — only the graph reports it — and comparing two exports
cannot pass for the wrong reason the way comparing a graph report to an
op message could.

The other claims: a `scene_mesh` node reads a scene mesh with its modifier
stack evaluated (the graph/stack composition); a `group` node instantiates
another graph whose parameters are exposed with `graph_param` and can be
overridden per instance; `graph_evaluate` reports one outcome row per node;
and op/group nodes round-trip through scene JSON.
"""

import hashlib

import pytest

import mesh_metrics as MM
from mem20kilnz.errors import OpFailed


def new_graph(kiln, name="g"):
    kiln.op({"op": "graph_create", "name": name})


def node(kiln, g, ntype, name, **extra):
    kiln.op({"op": "graph_node", "graph": g, "type": ntype, "name": name, **extra})
    return name


def put(kiln, g, name, socket, value):
    kiln.op({"op": "graph_set", "graph": g, "node": name, "socket": socket, "value": value})


def link(kiln, g, to, socket, frm):
    kiln.op({"op": "graph_link", "graph": g, "node": to, "socket": socket, "from": frm})


def cube_node(kiln, g, name, size=(2, 2, 2)):
    node(kiln, g, "primitive", name)
    put(kiln, g, name, "primitive", "cube")
    put(kiln, g, name, "size", list(size))
    return name


def op_node(kiln, g, name, opname):
    """An `op` node wrapping `opname`: setting the `op` socket creates the
    op's parameter sockets, which is the behaviour under test as much as
    the evaluation."""
    node(kiln, g, "op", name)
    put(kiln, g, name, "op", opname)
    return name


def output(kiln, g, frm, name="o"):
    node(kiln, g, "output", name)
    link(kiln, g, name, "mesh", frm)
    return name


def evaluate(kiln, g="g"):
    return kiln.op({"op": "graph_evaluate", "graph": g})["data"]


def exported(kiln, tmp_path, name):
    """Triangles and signed volume of the whole scene, through the file."""
    out = tmp_path / name
    kiln.export(str(out))
    return MM.metrics(out)


# -- the algebra: graph node == the op it names --------------------------


def test_op_mirror_matches_the_mirror_op(kiln, tmp_path):
    # The `translate` op moves the node, not the vertices, so it cannot make
    # the cube asymmetric for this test — the mirror op works on local
    # vertices. An extruded top breaks the symmetry in local space instead,
    # and both sides run the same kernels on the same local mesh.
    kiln.op({"op": "create", "primitive": "cube", "name": "A", "size": [2, 2, 2]})
    kiln.op({"op": "extrude", "region": "top", "amount": 0.35})
    kiln.op({"op": "mirror", "axis": "y"})
    via_ops = exported(kiln, tmp_path, "ops.glb")

    kiln.reset()
    new_graph(kiln)
    cube_node(kiln, "g", "A")
    op_node(kiln, "g", "ex", "extrude")
    put(kiln, "g", "ex", "region", "top")
    put(kiln, "g", "ex", "amount", 0.35)
    link(kiln, "g", "ex", "mesh", "A")
    op_node(kiln, "g", "m", "mirror")
    put(kiln, "g", "m", "axis", "y")
    link(kiln, "g", "m", "mesh", "ex")
    output(kiln, "g", "m")
    via_graph = evaluate(kiln)
    via_graph_file = exported(kiln, tmp_path, "graph.glb")
    assert via_graph["faces"] == via_graph_file["triangles"]
    assert via_graph_file["triangles"] == via_ops["triangles"]
    # The exporter writes the opposite winding from the kernel's internal
    # convention, so exported volumes carry the opposite sign: magnitudes.
    assert abs(via_graph["signed_volume"]) == pytest.approx(
        abs(via_ops["signed_volume"]), rel=1e-6)
    assert abs(via_graph_file["signed_volume"]) == pytest.approx(
        abs(via_ops["signed_volume"]), rel=1e-6)


def test_op_array_matches_the_array_op(kiln, tmp_path):
    kiln.op({"op": "create", "primitive": "cube", "name": "A", "size": [2, 2, 2]})
    kiln.op({"op": "array", "count": 3, "offset": [2, 0, 0]})
    via_ops = exported(kiln, tmp_path, "ops.glb")
    assert via_ops["triangles"] == 36
    assert abs(via_ops["signed_volume"]) == pytest.approx(24.0, abs=1e-9)

    kiln.reset()
    new_graph(kiln)
    cube_node(kiln, "g", "A")
    op_node(kiln, "g", "arr", "array")
    put(kiln, "g", "arr", "count", 3)
    put(kiln, "g", "arr", "offset", [2, 0, 0])
    link(kiln, "g", "arr", "mesh", "A")
    output(kiln, "g", "arr")
    via_graph = evaluate(kiln)
    via_graph_file = exported(kiln, tmp_path, "graph.glb")
    assert via_graph["faces"] == 36
    assert via_graph_file["triangles"] == via_ops["triangles"]
    assert abs(via_graph["signed_volume"]) == pytest.approx(
        abs(via_ops["signed_volume"]), rel=1e-6)


def test_op_subdivide_matches_the_subdivide_op(kiln, tmp_path):
    kiln.op({"op": "create", "primitive": "cube", "name": "A", "size": [2, 2, 2]})
    kiln.op({"op": "subdivide", "cuts": 1})
    via_ops = exported(kiln, tmp_path, "ops.glb")

    kiln.reset()
    new_graph(kiln)
    cube_node(kiln, "g", "A")
    op_node(kiln, "g", "sd", "subdivide")
    put(kiln, "g", "sd", "cuts", 1)
    link(kiln, "g", "sd", "mesh", "A")
    output(kiln, "g", "sd")
    via_graph = evaluate(kiln)
    via_graph_file = exported(kiln, tmp_path, "graph.glb")
    assert via_graph["faces"] == via_graph_file["triangles"] == via_ops["triangles"]
    assert abs(via_graph["signed_volume"]) == pytest.approx(
        abs(via_ops["signed_volume"]), rel=1e-6)


def test_op_decimate_matches_the_decimate_op(kiln, tmp_path):
    kiln.op({"op": "create", "primitive": "sphere", "name": "A", "size": [2, 2, 2]})
    kiln.op({"op": "decimate", "ratio": 0.5})
    via_ops = exported(kiln, tmp_path, "ops.glb")

    kiln.reset()
    new_graph(kiln)
    node(kiln, "g", "primitive", "A")
    put(kiln, "g", "A", "primitive", "sphere")
    put(kiln, "g", "A", "size", [2, 2, 2])
    op_node(kiln, "g", "dc", "decimate")
    put(kiln, "g", "dc", "ratio", 0.5)
    link(kiln, "g", "dc", "mesh", "A")
    output(kiln, "g", "dc")
    via_graph = evaluate(kiln)
    via_graph_file = exported(kiln, tmp_path, "graph.glb")
    assert via_graph["faces"] == via_graph_file["triangles"] == via_ops["triangles"]
    assert abs(via_graph["signed_volume"]) == pytest.approx(
        abs(via_ops["signed_volume"]), rel=1e-6)


def test_op_bevel_matches_the_bevel_op(kiln, tmp_path):
    kiln.op({"op": "create", "primitive": "cube", "name": "A", "size": [2, 2, 2]})
    kiln.op({"op": "bevel", "region": "all", "amount": 0.12})
    via_ops = exported(kiln, tmp_path, "ops.glb")

    kiln.reset()
    new_graph(kiln)
    cube_node(kiln, "g", "A")
    op_node(kiln, "g", "bv", "bevel")
    put(kiln, "g", "bv", "amount", 0.12)
    link(kiln, "g", "bv", "mesh", "A")
    output(kiln, "g", "bv")
    via_graph = evaluate(kiln)
    via_graph_file = exported(kiln, tmp_path, "graph.glb")
    assert via_graph["faces"] == via_graph_file["triangles"] == via_ops["triangles"]
    assert abs(via_graph["signed_volume"]) == pytest.approx(
        abs(via_ops["signed_volume"]), rel=1e-6)
    # And against the analytic chamfer volume, measured in P9 slice 1.
    assert abs(via_graph["signed_volume"]) == pytest.approx(7.836416, abs=1e-4)
    assert via_graph["watertight"]


def test_op_solidify_matches_the_solidify_op(kiln, tmp_path):
    kiln.op({"op": "create", "primitive": "cube", "name": "A", "size": [2, 2, 2]})
    kiln.op({"op": "solidify", "thickness": 0.08})
    via_ops = exported(kiln, tmp_path, "ops.glb")

    kiln.reset()
    new_graph(kiln)
    cube_node(kiln, "g", "A")
    op_node(kiln, "g", "so", "solidify")
    put(kiln, "g", "so", "thickness", 0.08)
    link(kiln, "g", "so", "mesh", "A")
    output(kiln, "g", "so")
    via_graph = evaluate(kiln)
    via_graph_file = exported(kiln, tmp_path, "graph.glb")
    assert via_graph["faces"] == via_graph_file["triangles"] == via_ops["triangles"]
    assert abs(via_graph["signed_volume"]) == pytest.approx(
        abs(via_ops["signed_volume"]), rel=1e-6)


def test_op_extrude_matches_the_extrude_op(kiln, tmp_path):
    kiln.op({"op": "create", "primitive": "cube", "name": "A", "size": [2, 2, 2]})
    kiln.op({"op": "extrude", "region": "top", "amount": 0.35})
    via_ops = exported(kiln, tmp_path, "ops.glb")
    # A 2x2 top face raised 0.35 adds 4 * 0.35 of volume to the cube.
    assert abs(via_ops["signed_volume"]) == pytest.approx(8.0 + 4 * 0.35, abs=1e-4)

    kiln.reset()
    new_graph(kiln)
    cube_node(kiln, "g", "A")
    op_node(kiln, "g", "ex", "extrude")
    put(kiln, "g", "ex", "region", "top")
    put(kiln, "g", "ex", "amount", 0.35)
    link(kiln, "g", "ex", "mesh", "A")
    output(kiln, "g", "ex")
    via_graph = evaluate(kiln)
    via_graph_file = exported(kiln, tmp_path, "graph.glb")
    assert via_graph["faces"] == via_graph_file["triangles"] == via_ops["triangles"]
    assert abs(via_graph["signed_volume"]) == pytest.approx(
        abs(via_ops["signed_volume"]), rel=1e-6)


# -- setting the op creates its sockets ------------------------------------


def test_setting_the_op_socket_creates_that_ops_sockets(kiln):
    new_graph(kiln)
    node(kiln, "g", "op", "n")
    info = kiln.op({"op": "graph_info", "graph": "g"})["data"]
    names = [s["name"] for s in info["nodes"][0]["inputs"]]
    assert names == ["op", "mesh"]
    put(kiln, "g", "n", "op", "mirror")
    info = kiln.op({"op": "graph_info", "graph": "g"})["data"]
    names = [s["name"] for s in info["nodes"][0]["inputs"]]
    assert names == ["op", "mesh", "axis"]
    put(kiln, "g", "n", "op", "array")
    info = kiln.op({"op": "graph_info", "graph": "g"})["data"]
    names = [s["name"] for s in info["nodes"][0]["inputs"]]
    assert names == ["op", "mesh", "count", "offset"]


def test_graph_types_lists_the_wrappable_ops(kiln):
    types = kiln.op({"op": "graph_types"})["data"]["types"]
    by_name = {t["type"]: t for t in types}
    assert "op" in by_name and "scene_mesh" in by_name and "group" in by_name
    wrapped = {o["op"]: o for o in by_name["op"]["ops"]}
    for expected in ("mirror", "array", "bevel", "decimate", "subdivide",
                     "solidify", "extrude", "inset"):
        assert expected in wrapped, expected
    assert {i["name"] for i in wrapped["array"]["inputs"]} == {"count", "offset"}
    assert {i["name"] for i in wrapped["mirror"]["inputs"]} == {"axis"}


def test_an_unknown_op_is_refused_with_the_wrappable_list(kiln):
    new_graph(kiln)
    node(kiln, "g", "op", "n")
    with pytest.raises(OpFailed) as exc:
        put(kiln, "g", "n", "op", "fractal_noise")
    message = str(exc.value)
    assert "unknown op 'fractal_noise'" in message
    assert "mirror" in message and "array" in message


def test_an_op_node_with_no_op_set_refuses_to_evaluate(kiln):
    new_graph(kiln)
    cube_node(kiln, "g", "A")
    node(kiln, "g", "op", "n")
    link(kiln, "g", "n", "mesh", "A")
    output(kiln, "g", "n")
    with pytest.raises(OpFailed) as exc:
        evaluate(kiln)
    assert "needs its 'op' socket set" in str(exc.value)


def test_an_op_node_with_a_bad_parameter_is_refused(kiln):
    new_graph(kiln)
    cube_node(kiln, "g", "A")
    op_node(kiln, "g", "arr", "array")
    put(kiln, "g", "arr", "count", 1)
    link(kiln, "g", "arr", "mesh", "A")
    output(kiln, "g", "arr")
    with pytest.raises(OpFailed) as exc:
        evaluate(kiln)
    assert "count must be 2..16" in str(exc.value)


def test_a_bevel_node_with_all_edges_off_is_refused(kiln):
    new_graph(kiln)
    cube_node(kiln, "g", "A")
    op_node(kiln, "g", "bv", "bevel")
    put(kiln, "g", "bv", "all_edges", 0)
    link(kiln, "g", "bv", "mesh", "A")
    output(kiln, "g", "bv")
    with pytest.raises(OpFailed) as exc:
        evaluate(kiln)
    assert "all_edges" in str(exc.value) or "all edges" in str(exc.value)


def test_an_op_node_with_no_mesh_input_is_refused(kiln):
    new_graph(kiln)
    op_node(kiln, "g", "m", "mirror")
    output(kiln, "g", "m")
    with pytest.raises(OpFailed) as exc:
        evaluate(kiln)
    assert "the mesh input is empty or not a mesh" in str(exc.value)


def test_a_cycle_through_op_nodes_names_the_node_and_the_path(kiln):
    # The cycle detection is shared (run_node's visiting set), but an op
    # node must not bypass it: two op nodes feeding each other.
    new_graph(kiln)
    op_node(kiln, "g", "a", "mirror")
    op_node(kiln, "g", "b", "array")
    link(kiln, "g", "a", "mesh", "b")
    link(kiln, "g", "b", "mesh", "a")
    output(kiln, "g", "a")
    with pytest.raises(OpFailed) as exc:
        evaluate(kiln)
    message = str(exc.value)
    assert "cycle" in message
    assert "a" in message and "b" in message


# -- per-node outcomes -------------------------------------------------------


def test_graph_evaluate_reports_one_outcome_per_node(kiln):
    new_graph(kiln)
    cube_node(kiln, "g", "A")
    op_node(kiln, "g", "arr", "array")
    put(kiln, "g", "arr", "count", 2)
    put(kiln, "g", "arr", "offset", [3, 0, 0])
    link(kiln, "g", "arr", "mesh", "A")
    output(kiln, "g", "arr")
    # A node on no path to the output: it runs nothing, and must say so.
    cube_node(kiln, "g", "spare")
    r = evaluate(kiln)
    by_name = {row["name"]: row for row in r["nodes"]}
    assert by_name["A"]["evaluated"] is True
    assert by_name["A"]["kind"] == "mesh"
    assert by_name["A"]["verts"] == 8
    assert by_name["A"]["triangles"] == 12
    assert abs(by_name["A"]["volume"]) == pytest.approx(8.0, abs=1e-9)
    assert by_name["A"]["bounds_min"] == pytest.approx([-1, -1, -1], abs=1e-9)
    assert by_name["A"]["bounds_max"] == pytest.approx([1, 1, 1], abs=1e-9)
    assert by_name["arr"]["evaluated"] is True
    assert by_name["arr"]["triangles"] == 24
    assert abs(by_name["arr"]["volume"]) == pytest.approx(16.0, abs=1e-9)
    assert by_name["arr"]["bounds_max"] == pytest.approx([4, 1, 1], abs=1e-9)
    assert by_name["spare"]["evaluated"] is False
    assert "volume" not in by_name["spare"]


def test_a_measurement_node_reports_its_value(kiln):
    new_graph(kiln)
    cube_node(kiln, "g", "A")
    node(kiln, "g", "bbox_size", "m")
    link(kiln, "g", "m", "mesh", "A")
    # The output is the mesh, so the measurement node is not on the path to
    # it and reports evaluated=false; linking it into the output instead
    # would fail, because a measurement is not geometry.
    output(kiln, "g", "A")
    r = evaluate(kiln)
    by_name = {row["name"]: row for row in r["nodes"]}
    assert by_name["m"]["evaluated"] is False
    assert by_name["A"]["evaluated"] is True

    # Drive the measurements through the array node instead: the bbox size
    # (a vec3) feeds the array offset, the math node (a float) feeds its
    # count. Both are then on the path to the output and report their
    # computed values.
    kiln.reset()
    new_graph(kiln)
    cube_node(kiln, "g", "A")
    node(kiln, "g", "bbox_size", "m")
    link(kiln, "g", "m", "mesh", "A")
    node(kiln, "g", "math", "two")
    put(kiln, "g", "two", "a", 1)
    put(kiln, "g", "two", "b", 2)
    put(kiln, "g", "two", "op", "add")
    op_node(kiln, "g", "arr", "array")
    link(kiln, "g", "arr", "count", "two")
    link(kiln, "g", "arr", "offset", "m")
    link(kiln, "g", "arr", "mesh", "A")
    output(kiln, "g", "arr")
    r = evaluate(kiln)
    by_name = {row["name"]: row for row in r["nodes"]}
    assert by_name["two"]["evaluated"] is True
    assert by_name["two"]["kind"] == "float"
    assert by_name["two"]["value"] == pytest.approx(3.0, abs=1e-9)
    assert by_name["m"]["evaluated"] is True
    assert by_name["m"]["kind"] == "vec3"
    assert by_name["m"]["value"] == pytest.approx([2, 2, 2], abs=1e-9)
    assert by_name["arr"]["triangles"] == 36
    assert by_name["arr"]["bounds_max"] == pytest.approx([5, 5, 5], abs=1e-9)


# -- scene_mesh: graph / modifier-stack composition -------------------------


def _stacked_cube(kiln):
    kiln.op({"op": "create", "primitive": "cube", "name": "Box", "size": [2, 2, 2]})
    kiln.op({"op": "modifier_add", "target": "Box", "type": "array",
             "count": 3, "offset": [2, 0, 0]})


def test_scene_mesh_reads_the_evaluated_stack(kiln):
    _stacked_cube(kiln)
    new_graph(kiln)
    node(kiln, "g", "scene_mesh", "in")
    put(kiln, "g", "in", "name", "Box")
    output(kiln, "g", "in")
    r = evaluate(kiln)
    assert r["faces"] == 36
    assert abs(r["signed_volume"]) == pytest.approx(24.0, abs=1e-9)


def test_scene_mesh_with_stack_off_reads_the_base(kiln):
    _stacked_cube(kiln)
    new_graph(kiln)
    node(kiln, "g", "scene_mesh", "in")
    put(kiln, "g", "in", "name", "Box")
    put(kiln, "g", "in", "stack", 0)
    output(kiln, "g", "in")
    r = evaluate(kiln)
    assert r["faces"] == 12
    assert abs(r["signed_volume"]) == pytest.approx(8.0, abs=1e-9)


def test_scene_mesh_names_the_missing_mesh_and_what_exists(kiln):
    _stacked_cube(kiln)
    new_graph(kiln)
    node(kiln, "g", "scene_mesh", "in")
    put(kiln, "g", "in", "name", "Ghost")
    output(kiln, "g", "in")
    with pytest.raises(OpFailed) as exc:
        evaluate(kiln)
    message = str(exc.value)
    assert "no mesh or mesh node named 'Ghost'" in message
    # The mesh is named for its primitive, the node for the name it was
    # created with — the message lists the meshes, so it says Cube.
    assert "Cube" in message


def test_a_graph_can_feed_a_stack_and_a_stack_can_feed_a_graph(kiln):
    # Graph -> stack: evaluate a graph, then put a modifier on the result.
    new_graph(kiln)
    cube_node(kiln, "g", "A")
    op_node(kiln, "g", "arr", "array")
    put(kiln, "g", "arr", "count", 2)
    put(kiln, "g", "arr", "offset", [3, 0, 0])
    link(kiln, "g", "arr", "mesh", "A")
    output(kiln, "g", "arr")
    r = evaluate(kiln)
    assert r["name"] == "g_result"
    # The node is named "g_result" (the mesh it holds is "G_result").
    kiln.op({"op": "modifier_add", "target": "g_result", "type": "mirror", "axis": "x"})
    steps = kiln.op({"op": "modifier_eval", "target": "g_result"})["data"]["steps"]
    # Array x2 then mirror x, measured in P9 slice 1: 36 tris, volume 24.0,
    # bounds x [-4, 4] — the mirrored copy overlaps one cube exactly.
    assert steps[1]["triangles"] == 36
    assert steps[1]["volume"] == pytest.approx(24.0, abs=1e-9)
    # Stack -> graph: the mirrored stack feeds a second graph.
    new_graph(kiln, "h")
    node(kiln, "h", "scene_mesh", "in")
    put(kiln, "h", "in", "name", "G_result")
    output(kiln, "h", "in")
    r2 = kiln.op({"op": "graph_evaluate", "graph": "h"})["data"]
    assert r2["faces"] == 36


# -- group nodes and parameters ----------------------------------------------


def _parts_graph(kiln):
    """A sub-graph: a cube arrayed `count` times. The count is exposed."""
    new_graph(kiln, "parts")
    cube_node(kiln, "parts", "A")
    op_node(kiln, "parts", "arr", "array")
    put(kiln, "parts", "arr", "offset", [2, 0, 0])
    link(kiln, "parts", "arr", "mesh", "A")
    output(kiln, "parts", "arr")
    kiln.op({"op": "graph_param", "graph": "parts", "name": "count",
             "node": "arr", "socket": "count", "value": 3})


def test_group_node_instantiates_with_its_defaults(kiln):
    _parts_graph(kiln)
    new_graph(kiln, "main")
    node(kiln, "main", "group", "inst", target="parts")
    output(kiln, "main", "inst")
    r = kiln.op({"op": "graph_evaluate", "graph": "main"})["data"]
    assert r["faces"] == 36
    assert abs(r["signed_volume"]) == pytest.approx(24.0, abs=1e-9)


def test_group_node_overrides_the_parameter(kiln):
    _parts_graph(kiln)
    new_graph(kiln, "main")
    node(kiln, "main", "group", "inst", target="parts")
    put(kiln, "main", "inst", "count", 5)
    output(kiln, "main", "inst")
    r = kiln.op({"op": "graph_evaluate", "graph": "main"})["data"]
    assert r["faces"] == 60
    assert abs(r["signed_volume"]) == pytest.approx(40.0, abs=1e-9)
    # The sub-graph itself is untouched by the instance's override.
    r2 = kiln.op({"op": "graph_evaluate", "graph": "parts"})["data"]
    assert r2["faces"] == 36


def test_graph_param_reports_in_graph_info(kiln):
    _parts_graph(kiln)
    info = kiln.op({"op": "graph_info", "graph": "parts"})["data"]
    assert info["params"] == [{"name": "count", "type": "int", "node": "arr",
                               "socket": "count", "default": 3}]


def test_graph_param_refusals(kiln):
    _parts_graph(kiln)
    with pytest.raises(OpFailed, match="already exposes a parameter named 'count'"):
        kiln.op({"op": "graph_param", "graph": "parts", "name": "count",
                 "node": "arr", "socket": "count"})
    with pytest.raises(OpFailed, match="no node named 'ghost'"):
        kiln.op({"op": "graph_param", "graph": "parts", "name": "x",
                 "node": "ghost", "socket": "count"})
    with pytest.raises(OpFailed, match="has no input 'colour'"):
        kiln.op({"op": "graph_param", "graph": "parts", "name": "x",
                 "node": "arr", "socket": "colour"})
    with pytest.raises(OpFailed, match="does not match socket 'count'"):
        kiln.op({"op": "graph_param", "graph": "parts", "name": "x",
                 "node": "arr", "socket": "count", "type": "string"})
    with pytest.raises(OpFailed, match="is a string but socket 'count'"):
        kiln.op({"op": "graph_param", "graph": "parts", "name": "x",
                 "node": "arr", "socket": "count", "value": "many"})


def test_group_node_without_a_target_graph_is_refused(kiln):
    new_graph(kiln)
    with pytest.raises(OpFailed, match="no graph named 'nope'"):
        node(kiln, "g", "group", "inst", target="nope")
    new_graph(kiln, "empty")
    with pytest.raises(OpFailed, match="exposes no parameters"):
        node(kiln, "g", "group", "inst", target="empty")


def test_graph_param_via_dsl(kiln):
    new_graph(kiln, "parts")
    cube_node(kiln, "parts", "A")
    op_node(kiln, "parts", "arr", "array")
    put(kiln, "parts", "arr", "offset", [2, 0, 0])
    link(kiln, "parts", "arr", "mesh", "A")
    output(kiln, "parts", "arr")
    kiln.command("graph_param parts count arr count 4")
    info = kiln.op({"op": "graph_info", "graph": "parts"})["data"]
    assert info["params"][0]["default"] == 4


# -- persistence and export ----------------------------------------------------


def test_save_and_open_preserve_op_and_group_nodes(kiln, tmp_path):
    _parts_graph(kiln)
    new_graph(kiln, "main")
    node(kiln, "main", "group", "inst", target="parts")
    put(kiln, "main", "inst", "count", 4)
    output(kiln, "main", "inst")
    before = kiln.op({"op": "graph_evaluate", "graph": "main"})["data"]
    scene = tmp_path / "graphs.kiln.json"
    kiln.save(str(scene))
    kiln.op({"op": "new"})
    kiln.open(str(scene))
    info = kiln.op({"op": "graph_info", "graph": "parts"})["data"]
    assert info["params"] == [{"name": "count", "type": "int", "node": "arr",
                               "socket": "count", "default": 3}]
    main_info = kiln.op({"op": "graph_info", "graph": "main"})["data"]
    assert [n["name"] for n in main_info["nodes"]] == ["inst", "o"]
    after = kiln.op({"op": "graph_evaluate", "graph": "main"})["data"]
    assert after["faces"] == before["faces"] == 48
    assert after["signed_volume"] == pytest.approx(before["signed_volume"], abs=1e-9)


def test_op_graph_evaluates_and_exports_byte_identical_three_times(kiln, tmp_path):
    new_graph(kiln)
    cube_node(kiln, "g", "A")
    op_node(kiln, "g", "arr", "array")
    put(kiln, "g", "arr", "count", 3)
    put(kiln, "g", "arr", "offset", [2, 0, 0])
    link(kiln, "g", "arr", "mesh", "A")
    op_node(kiln, "g", "bv", "bevel")
    put(kiln, "g", "bv", "amount", 0.12)
    link(kiln, "g", "bv", "mesh", "arr")
    output(kiln, "g", "bv")
    r = evaluate(kiln)
    assert r["faces"] == 3 * 44
    hashes = set()
    for i in range(3):
        out = tmp_path / f"alg{i}.glb"
        kiln.export(str(out))
        assert MM.metrics(out)["triangles"] == r["faces"]
        hashes.add(hashlib.sha256(out.read_bytes()).hexdigest())
    assert len(hashes) == 1, f"determinism broken: {hashes}"
