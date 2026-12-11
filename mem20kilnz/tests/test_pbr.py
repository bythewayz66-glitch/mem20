"""Tests for the glTF 2.0 core PBR fields (v4.0 P5) and the rig gate wiring.

The PBR claim is that kiln holds the full core material model — opacity and
alpha mode, double-sided, normal scale, occlusion strength — and that the
GLB exporter writes exactly what the spec says for those properties and the
importer reads them back. A material that never set them must export exactly
as before: no new keys appear in the file.

The rig claim is that `rig_check` now runs inside `gate_validate` whenever
the scene has a skinned mesh, and that the gate's fix for broken weights is
a real `weight_cleanup` that repairs them.
"""

import json
import math
import struct
from pathlib import Path

import pytest

from mem20kilnz.errors import OpFailed


def _glb_json(path: Path) -> dict:
    raw = path.read_bytes()
    assert raw[:4] == b"glTF"
    off = 12
    while off < len(raw):
        length, ctype = struct.unpack_from("<II", raw, off)
        off += 8
        if ctype == 0x4E4F534A:  # JSON
            return json.loads(raw[off:off + length].decode("utf-8"))
        off += length
    raise AssertionError("no JSON chunk in GLB")


def _material(kiln, target):
    """The material fields describe reports for a node, as one dict."""
    desc = kiln.describe()
    row = next(n for n in desc["nodes"] if n["name"] == target)
    fields = ("albedo", "albedo_space", "roughness", "metallic", "emission",
              "opacity", "alpha_mode", "alpha_cutoff", "double_sided",
              "normal_scale", "occlusion_strength", "sss", "sss_scale")
    mat = {k: row[k] for k in fields}
    mat["textures"] = row.get("textures", {})
    return mat


def _srgb_to_linear(c):
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4


def _skinned_sphere(kiln):
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball", "size": [1, 1, 1]})
    kiln.op({"op": "subdivide", "levels": 2})
    kiln.op({"op": "create", "primitive": "bone", "name": "B1",
             "translation": [-0.4, 0, 0]})
    kiln.op({"op": "create", "primitive": "bone", "name": "B2",
             "translation": [0.4, 0, 0]})
    kiln.op({"op": "select", "target": "Ball"})
    kiln.op({"op": "skin", "bones": ["B1", "B2"], "falloff": 0.6})


# -- set_material: the new fields ----------------------------------------


def test_set_material_pbr_fields_round_trip_through_save(kiln, tmp_path):
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    kiln.op({"op": "set_material", "target": "Box", "albedo": [0.8, 0.2, 0.1],
             "opacity": 0.5, "alpha_mode": "blend", "double_sided": True,
             "normal_scale": 2.0, "occlusion_strength": 0.5})
    mat = _material(kiln, "Box")
    assert mat["opacity"] == 0.5
    assert mat["alpha_mode"] == "blend"
    assert mat["double_sided"] is True
    assert mat["normal_scale"] == 2.0
    assert mat["occlusion_strength"] == 0.5
    assert mat["alpha_cutoff"] == 0.5
    path = tmp_path / "mat.json"
    kiln.save(str(path))
    kiln.op({"op": "new"})
    kiln.open(str(path))
    assert _material(kiln, "Box") == mat


def test_set_material_refuses_out_of_range_pbr_values(kiln):
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    bad = [
        ({"opacity": 1.5}, "opacity"),
        ({"opacity": -0.1}, "opacity"),
        ({"alpha_mode": "cutout"}, "alpha_mode"),
        ({"alpha_cutoff": 0.0}, "alpha_cutoff"),
        ({"alpha_cutoff": 1.0}, "alpha_cutoff"),
        ({"normal_scale": 0.0}, "normal_scale"),
        ({"normal_scale": -1.0}, "normal_scale"),
        ({"occlusion_strength": 1.5}, "occlusion_strength"),
    ]
    for args, field in bad:
        with pytest.raises(OpFailed) as exc:
            kiln.op({"op": "set_material", "target": "Box", **args})
        assert field in str(exc.value)
    # The material is unchanged after the refusals.
    mat = _material(kiln, "Box")
    assert mat["opacity"] == 1.0
    assert mat["alpha_mode"] == "opaque"
    assert mat["normal_scale"] == 1.0


def test_mask_cutoff_is_accepted(kiln):
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    kiln.op({"op": "set_material", "target": "Box", "alpha_mode": "mask",
             "alpha_cutoff": 0.25, "opacity": 1.0})
    mat = _material(kiln, "Box")
    assert mat["alpha_mode"] == "mask"
    assert mat["alpha_cutoff"] == 0.25


# -- GLB export / import ---------------------------------------------------


def _pbr_scene(kiln):
    kiln.op({"op": "create", "primitive": "cube", "name": "Box", "size": [1, 1, 1]})
    kiln.op({"op": "uv_box"})
    kiln.op({"op": "texture_create", "name": "T_Checker", "kind": "checker",
             "size": 64, "cells": 8})
    kiln.op({"op": "set_texture", "target": "Box", "slot": "base_color",
             "texture": "T_Checker"})
    kiln.op({"op": "texture_create", "name": "T_Norm", "kind": "checker",
             "size": 64, "cells": 8})
    kiln.op({"op": "set_texture", "target": "Box", "slot": "normal",
             "texture": "T_Norm"})
    kiln.op({"op": "texture_create", "name": "T_Occ", "kind": "checker",
             "size": 64, "cells": 8})
    kiln.op({"op": "set_texture", "target": "Box", "slot": "occlusion",
             "texture": "T_Occ"})
    kiln.op({"op": "set_material", "target": "Box", "albedo": [0.8, 0.2, 0.1],
             "roughness": 0.35, "metallic": 0.7, "opacity": 0.5,
             "alpha_mode": "blend", "double_sided": True, "normal_scale": 2.0,
             "occlusion_strength": 0.5})


def test_glb_writes_core_pbr_properties(kiln, tmp_path):
    _pbr_scene(kiln)
    path = tmp_path / "pbr.glb"
    kiln.export(str(path))
    doc = _glb_json(path)
    mat = doc["materials"][0]
    assert mat["pbrMetallicRoughness"]["baseColorFactor"][3] == pytest.approx(0.5)
    assert mat["alphaMode"] == "BLEND"
    assert mat["doubleSided"] is True
    assert mat["normalTexture"]["scale"] == pytest.approx(2.0)
    assert mat["occlusionTexture"]["strength"] == pytest.approx(0.5)
    # The factors are still there, unchanged.
    assert mat["pbrMetallicRoughness"]["metallicFactor"] == pytest.approx(0.7)
    assert mat["pbrMetallicRoughness"]["roughnessFactor"] == pytest.approx(0.35)


def test_glb_mask_writes_cutoff(kiln, tmp_path):
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    kiln.op({"op": "set_material", "target": "Box", "alpha_mode": "mask",
             "alpha_cutoff": 0.25})
    path = tmp_path / "mask.glb"
    kiln.export(str(path))
    mat = _glb_json(path)["materials"][0]
    assert mat["alphaMode"] == "MASK"
    assert mat["alphaCutoff"] == pytest.approx(0.25)


def test_glb_round_trip_recovers_pbr_fields(kiln, tmp_path):
    _pbr_scene(kiln)
    path = tmp_path / "pbr.glb"
    kiln.export(str(path))
    kiln.op({"op": "new"})
    kiln.op({"op": "import", "path": str(path)})
    mat = _material(kiln, "Box")
    assert mat["opacity"] == pytest.approx(0.5)
    assert mat["alpha_mode"] == "blend"
    assert mat["double_sided"] is True
    assert mat["normal_scale"] == pytest.approx(2.0)
    assert mat["occlusion_strength"] == pytest.approx(0.5)
    assert mat["metallic"] == pytest.approx(0.7)
    assert mat["roughness"] == pytest.approx(0.35)
    # The albedo went out linear and comes back linear.
    assert mat["albedo_space"] == "linear"
    for got, srgb in zip(mat["albedo"], [0.8, 0.2, 0.1]):
        assert got == pytest.approx(_srgb_to_linear(srgb), abs=1e-4)
    assert mat["textures"]["base_color"] == "T_Checker"
    assert mat["textures"]["normal"] == "T_Norm"
    assert mat["textures"]["occlusion"] == "T_Occ"


def test_default_material_exports_no_new_keys(kiln, tmp_path):
    """A material that never set the PBR fields exports exactly as before:
    no alphaMode, no doubleSided, no normal scale, no occlusion strength,
    and baseColorFactor alpha 1.0."""
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    kiln.op({"op": "uv_box"})
    kiln.op({"op": "texture_create", "name": "T_Norm", "kind": "checker",
             "size": 64, "cells": 8})
    kiln.op({"op": "set_texture", "target": "Box", "slot": "normal",
             "texture": "T_Norm"})
    kiln.op({"op": "texture_create", "name": "T_Occ", "kind": "checker",
             "size": 64, "cells": 8})
    kiln.op({"op": "set_texture", "target": "Box", "slot": "occlusion",
             "texture": "T_Occ"})
    path = tmp_path / "plain.glb"
    kiln.export(str(path))
    mat = _glb_json(path)["materials"][0]
    assert "alphaMode" not in mat
    assert "alphaCutoff" not in mat
    assert "doubleSided" not in mat
    assert mat["pbrMetallicRoughness"]["baseColorFactor"][3] == pytest.approx(1.0)
    assert "scale" not in mat["normalTexture"]
    assert "strength" not in mat["occlusionTexture"]


# -- pbr_check -------------------------------------------------------------


def test_pbr_check_clean_scene_is_compliant(kiln):
    _pbr_scene(kiln)
    data = kiln.op({"op": "pbr_check"})["data"]
    assert data["checked"] == 1
    assert data["compliant"] == 1
    assert data["failed"] == 0
    row = data["materials"][0]
    assert row["compliant"] is True
    assert row["issues"] == []
    assert row["exports"]["alphaMode"] == "BLEND"
    assert row["exports"]["doubleSided"] is True


def test_pbr_check_flags_out_of_range_factor(kiln):
    # set_material takes roughness without a range check, so the checker
    # is what catches an impossible factor — that is its job.
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    kiln.op({"op": "set_material", "target": "Box", "roughness": 2.0})
    data = kiln.op({"op": "pbr_check"})["data"]
    assert data["compliant"] == 0
    assert data["failed"] == 1
    assert any("roughness" in i for i in data["materials"][0]["issues"])
    # Targeted check on the same node agrees.
    data = kiln.op({"op": "pbr_check", "target": "Box"})["data"]
    assert data["checked"] == 1
    assert data["failed"] == 1
    with pytest.raises(OpFailed):
        kiln.op({"op": "pbr_check", "target": "Nope"})


# -- rig check inside the gate --------------------------------------------


def test_gate_passes_clean_skinned_mesh(kiln):
    _skinned_sphere(kiln)
    data = kiln.op({"op": "gate_validate"})["data"]
    assert data["passed"] is True
    # gate_report carries the per-check detail; gate_validate only the verdict.
    report = kiln.op({"op": "gate_report"})["data"]
    assert report["verdict"] == "pass"
    rig = report["detail"]["rig"]
    assert rig["meshes"] == 1
    assert rig["bad_sum"] == 0
    assert rig["zero_weight"] == 0
    assert rig["bad_joint"] == 0
    assert rig["unbound_bones"] == 0


def test_gate_ignores_rig_when_nothing_is_skinned(kiln):
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    # Loose bones, no skin: the rig check must not run at all. (A full
    # biped rig would fail the gate on bone naming — Shoulder.L and kin —
    # which is pre-existing gate behaviour, not this check.)
    kiln.op({"op": "create", "primitive": "bone", "name": "B1",
             "translation": [-0.4, 0, 0]})
    kiln.op({"op": "create", "primitive": "bone", "name": "B2",
             "translation": [0.4, 0, 0]})
    data = kiln.op({"op": "gate_validate"})["data"]
    assert data["passed"] is True
    report = kiln.op({"op": "gate_report"})["data"]
    assert report["detail"]["rig"]["meshes"] == 0


def test_gate_fails_broken_weights_and_fix_repairs_them(kiln, tmp_path):
    _skinned_sphere(kiln)
    path = tmp_path / "broken.json"
    kiln.save(str(path))
    doc = json.loads(path.read_text())
    mesh = doc["meshes"][0]
    assert mesh["skin"], "the test scene has no skin to break"
    # Break the first vertex's weights: 0.5 + 0 + 0 + 0 sums to 0.5, not 1.
    mesh["skin"][0]["w"] = [0.5, 0.0, 0.0, 0.0]
    path.write_text(json.dumps(doc))
    kiln.op({"op": "new"})
    kiln.open(str(path))
    data = kiln.op({"op": "gate_validate"})["data"]
    assert data["passed"] is False
    codes = [f["code"] for f in data["findings"]]
    assert "rig_bad_weight_sum" in codes
    # The gate's own fix names the repair.
    fix = kiln.op({"op": "gate_fixable"})["data"]
    rig_fixes = [f for f in fix["fixable"] if f["code"] == "rig_bad_weight_sum"]
    assert len(rig_fixes) == 1
    assert rig_fixes[0]["fix_op"] == "weight_cleanup"
    assert rig_fixes[0]["fix_params"]["mode"] == "normalise"
    assert rig_fixes[0]["fix_params"]["target"] == "Ball"
    # Run the fix through the op it names, and the gate passes again.
    kiln.op({"op": "weight_cleanup", "target": "Ball", "mode": "normalise"})
    data = kiln.op({"op": "gate_validate"})["data"]
    assert data["passed"] is True


def test_weight_cleanup_target_is_addressable(kiln):
    _skinned_sphere(kiln)
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    data = kiln.op({"op": "weight_cleanup", "target": "Ball", "mode": "normalise"})["data"]
    assert data["verts"] > 0
    with pytest.raises(OpFailed):
        kiln.op({"op": "weight_cleanup", "target": "Nope", "mode": "normalise"})


def test_skin_measures_weights_in_world_space(kiln, tmp_path):
    """Regression: `skin` compared mesh-local vertices against world bone
    positions, so a mesh translated away from the origin bound to the
    bones nearest the origin — a body box at y=0.9 skinned to a biped got
    foot weights on its chest and zero weight on every upper-body bone
    (found by the Blender biped re-pose check, Dec 10, 2026)."""
    kiln.op({"op": "create", "primitive": "cube", "name": "Body",
             "size": [0.6, 1.8, 0.4], "translation": [0, 0.9, 0]})
    kiln.op({"op": "subdivide", "levels": 3})
    kiln.op({"op": "rig", "kind": "biped"})
    bones = [n["name"] for n in kiln.describe()["nodes"] if n["type"] == "bone"]
    assert len(bones) == 19
    kiln.op({"op": "select", "target": "Body"})
    kiln.op({"op": "skin", "bones": bones, "falloff": 0.6})
    path = tmp_path / "biped.glb"
    kiln.export(str(path))
    doc = _glb_json(path)
    skin = doc["skins"][0]
    joint_names = [doc["nodes"][j]["name"] for j in skin["joints"]]
    assert set(joint_names) == set(bones)
    # Read JOINTS_0 / WEIGHTS_0 back out of the binary chunk.
    raw = path.read_bytes()
    off = 12
    binchunk = None
    while off < len(raw):
        length, ctype = struct.unpack_from("<II", raw, off)
        off += 8
        if ctype == 0x004E4942:  # BIN
            binchunk = raw[off:off + length]
        off += length
    assert binchunk is not None

    def accessor(idx):
        acc = doc["accessors"][idx]
        view = doc["bufferViews"][acc["bufferView"]]
        start = view.get("byteOffset", 0) + acc.get("byteOffset", 0)
        comp = {5126: "f", 5123: "H", 5125: "I", 5121: "B"}[acc["componentType"]]
        ncomp = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[acc["type"]]
        size = struct.calcsize(comp)
        return [struct.unpack_from("<" + comp * ncomp, binchunk,
                                   start + i * ncomp * size)
                for i in range(acc["count"])]

    prim = doc["meshes"][0]["primitives"][0]
    joints = accessor(prim["attributes"]["JOINTS_0"])
    weights = accessor(prim["attributes"]["WEIGHTS_0"])
    totals = {name: 0.0 for name in joint_names}
    for js, ws in zip(joints, weights):
        for j, w in zip(js, ws):
            if w > 0:
                totals[joint_names[j]] += w
    # Upper-body bones carry real weight now; before the fix every one of
    # these was exactly 0 and the feet carried most of the body. (Chest
    # and the hands still get none — the 26-vertex box has no vertex
    # whose four nearest bones include them. That is geometry, not the
    # bug.)
    for name in ("Head", "Shoulder.L", "Shoulder.R", "UpperArm.L", "UpperArm.R"):
        assert totals[name] > 0, "%s has no weight: %s" % (name, totals)


def test_gate_warns_on_unbound_bones(kiln):
    _skinned_sphere(kiln)
    # A loose bone that binds to nothing.
    kiln.op({"op": "create", "primitive": "bone", "name": "B3",
             "translation": [0, 1.5, 0]})
    data = kiln.op({"op": "gate_validate"})["data"]
    warns = [f for f in data["findings"] if f["code"] == "rig_unbound_bones"]
    assert len(warns) == 1
    assert warns[0]["severity"] == "warn"
    # A warning is not a failure: the gate still passes.
    assert data["passed"] is True
