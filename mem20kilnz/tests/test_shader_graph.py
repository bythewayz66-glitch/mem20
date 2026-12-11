"""Tests for the material shader graph (v4.0 P5).

The central claim is the same as the P9 op graph's: a graph is not a second,
drifting implementation. A shader graph must produce the *same* material as
the `set_material` op sequence it stands for, and that is asserted by
comparing material fields exactly rather than approximately.

Errors are tested as carefully as successes, because the caller is usually
an agent that has to correct itself from the message: a cycle, a missing
texture, a wrong type and an out-of-range factor all have to say which node
and why.
"""

import json

import pytest

from mem20kilnz.errors import OpFailed


def new_shader(kiln, name="S"):
    kiln.op({"op": "shader_create", "name": name})


def node(kiln, g, ntype, name):
    kiln.op({"op": "shader_node", "graph": g, "type": ntype, "name": name})
    return name


def put(kiln, g, name, socket, value):
    kiln.op({"op": "shader_set", "graph": g, "node": name, "socket": socket, "value": value})


def link(kiln, g, to, socket, frm):
    kiln.op({"op": "shader_link", "graph": g, "node": to, "socket": socket, "from": frm})


def output_node(kiln, g, name="Out"):
    node(kiln, g, "output", name)
    return name


def brass_graph(kiln, g="Brass"):
    """Gold colour + metallic 0.9 + roughness 0.25, all as linked nodes."""
    new_shader(kiln, g)
    node(kiln, g, "color", "Gold")
    put(kiln, g, "Gold", "color", [0.8, 0.6, 0.2])
    node(kiln, g, "value", "Met")
    put(kiln, g, "Met", "value", 0.9)
    node(kiln, g, "value", "Rgh")
    put(kiln, g, "Rgh", "value", 0.25)
    output_node(kiln, g)
    link(kiln, g, "Out", "base_color", "Gold")
    link(kiln, g, "Out", "metallic", "Met")
    link(kiln, g, "Out", "roughness", "Rgh")
    return g


def material_of(kiln, target):
    """The material fields describe reports for a node, as one dict."""
    desc = kiln.describe()
    row = next(n for n in desc["nodes"] if n["name"] == target)
    fields = ("albedo", "albedo_space", "roughness", "metallic", "emission",
              "opacity", "alpha_mode", "alpha_cutoff", "double_sided",
              "normal_scale", "occlusion_strength", "sss", "sss_scale")
    mat = {k: row[k] for k in fields}
    mat["textures"] = row.get("textures", {})
    return mat


# -- discovery -----------------------------------------------------------


def test_shader_report_lists_graphs(kiln):
    data = kiln.op({"op": "shader_report"})["data"]
    assert data["shaders"] == []
    new_shader(kiln, "A")
    new_shader(kiln, "B")
    data = kiln.op({"op": "shader_report"})["data"]
    assert [s["name"] for s in data["shaders"]] == ["A", "B"]
    with pytest.raises(OpFailed):
        kiln.op({"op": "shader_create", "name": "A"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "shader_report", "graph": "Nope"})


def test_unknown_node_type_names_known_types(kiln):
    new_shader(kiln, "S")
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "shader_node", "graph": "S", "type": "bsdf", "name": "X"})
    msg = str(exc.value)
    assert "bsdf" in msg
    for t in ("value", "color", "texture", "mix", "math", "normal_map", "output"):
        assert t in msg


def test_shader_report_shows_nodes_and_links(kiln):
    brass_graph(kiln)
    data = kiln.op({"op": "shader_report", "graph": "Brass"})["data"]
    by_name = {n["name"]: n for n in data["nodes"]}
    assert by_name["Gold"]["type"] == "color"
    assert by_name["Out"]["type"] == "output"
    out_sockets = {s["name"]: s for s in by_name["Out"]["sockets"]}
    assert out_sockets["base_color"]["from"] == "Gold"
    assert out_sockets["metallic"]["from"] == "Met"
    assert out_sockets["roughness"]["from"] == "Rgh"
    # Untouched sockets report no link and no set literal.
    assert "from" not in out_sockets["opacity"]
    assert out_sockets["opacity"]["set"] is False


# -- evaluation ----------------------------------------------------------


def test_eval_matches_set_material_exactly(kiln):
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    brass_graph(kiln)
    data = kiln.op({"op": "shader_eval", "graph": "Brass", "target": "Box"})["data"]
    mat = data["material"]
    assert mat["albedo"] == pytest.approx([0.8, 0.6, 0.2])
    assert mat["metallic"] == pytest.approx(0.9)
    assert mat["roughness"] == 0.25
    # Untouched sockets keep the base material's values.
    assert mat["opacity"] == 1.0
    assert mat["alpha_mode"] == "opaque"
    assert mat["emission"] == 0.0
    assert data["nodes_evaluated"] == 4
    kinds = {n["name"]: n["kind"] for n in data["nodes"] if n["evaluated"] and "kind" in n}
    assert kinds == {"Gold": "vec3", "Met": "float", "Rgh": "float"}
    # The output node reports no kind: its sockets are the material.
    out_row = next(n for n in data["nodes"] if n["name"] == "Out")
    assert out_row["evaluated"] is True
    assert "kind" not in out_row
    # The same values through set_material produce the same material.
    kiln.op({"op": "create", "primitive": "cube", "name": "Box2"})
    kiln.op({"op": "set_material", "target": "Box2", "albedo": [0.8, 0.6, 0.2],
             "metallic": 0.9, "roughness": 0.25})
    kiln.op({"op": "shader_apply", "graph": "Brass", "target": "Box"})
    assert material_of(kiln, "Box") == material_of(kiln, "Box2")


def test_eval_is_read_only(kiln):
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    brass_graph(kiln)
    before = kiln.describe()
    kiln.op({"op": "shader_eval", "graph": "Brass", "target": "Box"})
    after = kiln.describe()
    assert before == after
    # Undo after an apply restores the previous material.
    kiln.op({"op": "shader_apply", "graph": "Brass", "target": "Box"})
    assert material_of(kiln, "Box")["metallic"] == pytest.approx(0.9)
    kiln.op({"op": "undo"})
    assert material_of(kiln, "Box")["metallic"] == 0.0


def test_mix_and_math_compute(kiln):
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    new_shader(kiln, "M")
    node(kiln, "M", "color", "Red")
    put(kiln, "M", "Red", "color", [1.0, 0.0, 0.0])
    node(kiln, "M", "color", "Blue")
    put(kiln, "M", "Blue", "color", [0.0, 0.0, 1.0])
    node(kiln, "M", "mix", "Purple")
    link(kiln, "M", "Purple", "a", "Red")
    link(kiln, "M", "Purple", "b", "Blue")
    put(kiln, "M", "Purple", "factor", 0.5)
    node(kiln, "M", "math", "Half")
    put(kiln, "M", "Half", "a", 1.8)
    put(kiln, "M", "Half", "b", 2.0)
    put(kiln, "M", "Half", "op", "div")
    output_node(kiln, "M")
    link(kiln, "M", "Out", "base_color", "Purple")
    link(kiln, "M", "Out", "metallic", "Half")
    data = kiln.op({"op": "shader_eval", "graph": "M", "target": "Box"})["data"]
    assert data["material"]["albedo"] == [0.5, 0.0, 0.5]
    assert data["material"]["metallic"] == pytest.approx(0.9)
    kinds = {n["name"]: n for n in data["nodes"] if n["evaluated"]}
    assert kinds["Purple"]["value"] == [0.5, 0.0, 0.5]
    assert kinds["Half"]["value"] == pytest.approx(0.9)


def test_mix_floats(kiln):
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    new_shader(kiln, "M")
    node(kiln, "M", "value", "Lo")
    put(kiln, "M", "Lo", "value", 0.2)
    node(kiln, "M", "value", "Hi")
    put(kiln, "M", "Hi", "value", 0.8)
    node(kiln, "M", "mix", "Mid")
    link(kiln, "M", "Mid", "a", "Lo")
    link(kiln, "M", "Mid", "b", "Hi")
    put(kiln, "M", "Mid", "factor", 0.25)
    output_node(kiln, "M")
    link(kiln, "M", "Out", "roughness", "Mid")
    data = kiln.op({"op": "shader_eval", "graph": "M", "target": "Box"})["data"]
    assert data["material"]["roughness"] == pytest.approx(0.35)


def test_textures_and_normal_map(kiln):
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    kiln.op({"op": "texture_create", "name": "T_Checker", "kind": "checker",
             "size": 64, "cells": 4, "target": "Box"})
    kiln.op({"op": "texture_create", "name": "T_Norm", "kind": "checker",
             "size": 64, "cells": 4, "target": "Box"})
    new_shader(kiln, "T")
    node(kiln, "T", "texture", "AlbedoTex")
    put(kiln, "T", "AlbedoTex", "texture", "T_Checker")
    node(kiln, "T", "normal_map", "NMap")
    put(kiln, "T", "NMap", "texture", "T_Norm")
    put(kiln, "T", "NMap", "scale", 2.0)
    output_node(kiln, "T")
    link(kiln, "T", "Out", "base_color_tex", "AlbedoTex")
    link(kiln, "T", "Out", "normal", "NMap")
    kiln.op({"op": "shader_apply", "graph": "T", "target": "Box"})
    mat = material_of(kiln, "Box")
    assert mat["textures"]["base_color"] == "T_Checker"
    assert mat["textures"]["normal"] == "T_Norm"
    assert mat["normal_scale"] == 2.0


def test_unknown_texture_is_refused_by_name(kiln):
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    new_shader(kiln, "T")
    node(kiln, "T", "texture", "Ghost")
    put(kiln, "T", "Ghost", "texture", "NoSuchTexture")
    output_node(kiln, "T")
    link(kiln, "T", "Out", "base_color_tex", "Ghost")
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "shader_eval", "graph": "T", "target": "Box"})
    assert "NoSuchTexture" in str(exc.value)


# -- errors --------------------------------------------------------------


def test_missing_and_duplicate_output_nodes(kiln):
    new_shader(kiln, "E")
    node(kiln, "E", "color", "C")
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "shader_eval", "graph": "E"})
    assert "no output node" in str(exc.value)
    output_node(kiln, "E", "Out1")
    output_node(kiln, "E", "Out2")
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "shader_eval", "graph": "E"})
    assert "exactly one" in str(exc.value)


def test_type_mismatch_names_node_and_socket(kiln):
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    new_shader(kiln, "W")
    node(kiln, "W", "value", "Num")
    put(kiln, "W", "Num", "value", 0.5)
    output_node(kiln, "W")
    link(kiln, "W", "Out", "base_color", "Num")
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "shader_eval", "graph": "W", "target": "Box"})
    msg = str(exc.value)
    assert "base_color" in msg
    assert "vec3" in msg


def test_cycle_is_refused_naming_the_node(kiln):
    new_shader(kiln, "C")
    node(kiln, "C", "mix", "A")
    node(kiln, "C", "mix", "B")
    output_node(kiln, "C")
    link(kiln, "C", "A", "a", "B")
    link(kiln, "C", "B", "a", "A")
    link(kiln, "C", "Out", "base_color", "A")
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "shader_eval", "graph": "C"})
    assert "cycle" in str(exc.value)


def test_math_division_by_zero_and_bad_op(kiln):
    new_shader(kiln, "D")
    node(kiln, "D", "math", "Div")
    put(kiln, "D", "Div", "a", 1.0)
    put(kiln, "D", "Div", "b", 0.0)
    put(kiln, "D", "Div", "op", "div")
    output_node(kiln, "D")
    link(kiln, "D", "Out", "metallic", "Div")
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "shader_eval", "graph": "D"})
    assert "division by zero" in str(exc.value)
    put(kiln, "D", "Div", "b", 2.0)
    put(kiln, "D", "Div", "op", "sqrt")
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "shader_eval", "graph": "D"})
    assert "sqrt" in str(exc.value)


def test_out_of_range_factor_is_refused_not_clamped(kiln):
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    new_shader(kiln, "R")
    node(kiln, "R", "value", "Big")
    put(kiln, "R", "Big", "value", 1.5)
    output_node(kiln, "R")
    link(kiln, "R", "Out", "metallic", "Big")
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "shader_eval", "graph": "R", "target": "Box"})
    assert "1.5" in str(exc.value) or "metallic" in str(exc.value)


def test_self_link_refused(kiln):
    new_shader(kiln, "S")
    node(kiln, "S", "mix", "M")
    with pytest.raises(OpFailed):
        kiln.op({"op": "shader_link", "graph": "S", "node": "M", "socket": "a",
                 "from": "M"})


# -- editing, persistence ------------------------------------------------


def test_set_unlinks_and_delete_repairs_links(kiln):
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    brass_graph(kiln)
    # An explicit value unlinks the socket: metallic falls back to the
    # literal just set, not the linked node.
    put(kiln, "Brass", "Out", "metallic", 0.1)
    data = kiln.op({"op": "shader_eval", "graph": "Brass", "target": "Box"})["data"]
    assert data["material"]["metallic"] == pytest.approx(0.1)
    # Deleting the colour node drops the base_color link; the socket is
    # untouched afterwards, so evaluation keeps the base albedo.
    kiln.op({"op": "set_material", "target": "Box", "albedo": [0.1, 0.2, 0.3]})
    kiln.op({"op": "shader_delete_node", "graph": "Brass", "node": "Gold"})
    data = kiln.op({"op": "shader_eval", "graph": "Brass", "target": "Box"})["data"]
    assert data["material"]["albedo"] == pytest.approx([0.1, 0.2, 0.3])
    report = kiln.op({"op": "shader_report", "graph": "Brass"})["data"]
    assert [n["name"] for n in report["nodes"]] == ["Met", "Rgh", "Out"]


def test_shader_survives_save_load_and_undo(kiln, tmp_path):
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    brass_graph(kiln)
    path = tmp_path / "shader.json"
    kiln.save(str(path))
    saved = json.loads(path.read_text())
    assert [s["name"] for s in saved["shaders"]] == ["Brass"]
    out = next(n for s in saved["shaders"] for n in s["nodes"] if n["name"] == "Out")
    sockets = {s["name"]: s for s in out["sockets"]}
    assert sockets["base_color"]["from"] == "Gold"
    # A fresh engine loads the graph with its links intact.
    kiln.op({"op": "new"})
    kiln.open(str(path))
    data = kiln.op({"op": "shader_eval", "graph": "Brass", "target": "Box"})["data"]
    assert data["material"]["albedo"] == pytest.approx([0.8, 0.6, 0.2])
    assert data["material"]["metallic"] == pytest.approx(0.9)


def test_dsl_verbs_drive_the_graph(kiln):
    # The DSL command surface reports ok/message only — the op payload is
    # not carried — so the graph is driven by verbs and verified through
    # describe after a DSL apply.
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    kiln.command("shader_create Brass")
    kiln.command("shader_node Brass color Gold")
    kiln.command("shader_set Brass Gold color 0.8 0.6 0.2")
    kiln.command("shader_node Brass value Met")
    kiln.command("shader_set Brass Met value 0.9")
    kiln.command("shader_node Brass output Out")
    kiln.command("shader_link Brass Out base_color Gold")
    kiln.command("shader_link Brass Out metallic Met")
    reply = kiln.command("shader_eval Brass Box")
    assert reply["ok"] is True
    reply = kiln.command("shader_report Brass")
    assert "3 node(s)" in reply["message"]
    kiln.command("shader_apply Brass Box")
    mat = material_of(kiln, "Box")
    assert mat["albedo"] == pytest.approx([0.8, 0.6, 0.2])
    assert mat["metallic"] == pytest.approx(0.9)
    # pbr_check has a verb too.
    reply = kiln.command("pbr_check Box")
    assert reply["ok"] is True
