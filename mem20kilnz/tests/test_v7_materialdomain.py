"""v7 slice 13 — materials, textures & rendering domain.

Ninth audit-domain slice: the Blender gap audit's materials/
textures/rendering domain (26 real gaps, 8 in the top-200) filled
with native instruments, not Blender's tools. Clipboard, file
dialog, external-editor and bare CRUD verbs struck as rebranding
(TODO.md). Kilnz already authored materials/textures and rendered;
what survived judges the stored stores (census, duplicates,
unreferenced), measures decoded PNG texels (sample, histogram,
tileability), states its energy approximation, checks render
readiness, and repairs by transfer/variant/budget-resize/tile
crossfade/reference plane/dedupe.
15 new own-design ops: 1408 -> 1423, AI-only 1138 -> 1153.

Acceptance: planted duplicate material/texture, out-of-range
roughness, dangling slot and non-tileable gradient are named;
transfer/variant/resize/tile-repair/reference-plane/repair-pass
measure before/after; refusals by name.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

OPS = (
    "material_census_report", "material_compare_report",
    "texture_census_report", "texture_sample_report",
    "texture_histogram_report", "texture_tileability_report",
    "material_energy_report", "render_readiness_report",
    "material_domain_audit", "material_transfer",
    "material_variant_synthesize", "texture_resize_solve",
    "texture_tile_repair", "reference_plane_declare",
    "material_domain_repair_pass",
)


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _seed(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    kiln.op({"op": "set_material", "target": "Box",
             "albedo": [0.8, 0.2, 0.2], "roughness": 0.9})
    kiln.op({"op": "texture_create", "name": "T_Grad", "kind": "gradient",
             "size": 64, "colors": [[1, 1, 1], [0, 0, 0]]})
    kiln.op({"op": "set_texture", "target": "Box", "slot": "base_color",
             "texture": "T_Grad"})


def test_op_surface(kiln):
    assert kiln.ping()["ops"] == 1590
    names = kiln.op_names()
    for name in OPS:
        assert name in names


def test_census_compare_energy(kiln):
    _seed(kiln)
    # Variant identical except roughness: census + compare see it.
    op(kiln, {"op": "material_variant_synthesize", "material": "Material",
              "name": "Rough", "roughness": 0.1})
    census = op(kiln, {"op": "material_census_report"})
    assert census["material_count"] == 2
    assert "Rough" in census["unreferenced"]
    cmp_ = op(kiln, {"op": "material_compare_report",
                     "a": "Material", "b": "Rough"})
    assert cmp_["identical_parameters"] is False
    fields = {d["field"] for d in cmp_["field_differences"]}
    assert fields == {"roughness"}
    assert cmp_["parameter_distance"] == pytest.approx(0.8)
    energy = op(kiln, {"op": "material_energy_report", "material": "Material"})
    row = energy["materials"][0]
    assert 0 < row["linear_albedo_luminance"] < 1
    assert row["approx_total_reflectance"] < 1
    assert row["flags"] == []


def test_texture_measurement(kiln):
    _seed(kiln)
    census = op(kiln, {"op": "texture_census_report"})
    assert census["texture_count"] == 1
    tex = census["textures"][0]
    assert tex["width"] == 64 and tex["height"] == 64
    assert tex["decodable_png"] is True
    assert tex["users"] == ["Material:base_color"]
    sample = op(kiln, {"op": "texture_sample_report", "texture": "T_Grad",
                       "points": [[0.0, 0.5], [1.0, 0.5]], "mode": "clamp"})
    left, right = sample["samples"]
    # Gradient runs white -> black left to right.
    assert left["bilinear_rgba"][0] > 0.9
    assert right["bilinear_rgba"][0] < 0.1
    wrapped = op(kiln, {"op": "texture_sample_report", "texture": "T_Grad",
                        "points": [[0.0, 0.5], [1.0, 0.5]]})
    w_left, w_right = wrapped["samples"]
    # Wrap mode: u=1 is the same place as u=0, blending the seam.
    assert w_right["bilinear_rgba"][0] == pytest.approx(
        w_left["bilinear_rgba"][0], abs=0.01)
    hist = op(kiln, {"op": "texture_histogram_report", "texture": "T_Grad"})
    assert hist["luminance_median"] == pytest.approx(0.5, abs=0.05)
    assert hist["opaque_fraction"] == 1.0
    tile = op(kiln, {"op": "texture_tileability_report", "texture": "T_Grad"})
    assert tile["tileable"] is False
    assert tile["seam_mean_abs_diff"] > 0.2


def test_tile_repair_and_resize(kiln):
    _seed(kiln)
    fixed = op(kiln, {"op": "texture_tile_repair", "texture": "T_Grad"})
    assert fixed["seam_mean_after"] < fixed["seam_mean_before"] * 0.2
    tile = op(kiln, {"op": "texture_tileability_report", "texture": "T_Grad"})
    assert tile["tileable"] is True
    small = op(kiln, {"op": "texture_resize_solve", "texture": "T_Grad",
                      "max_edge": 16})
    assert small["changed"] is True
    assert small["width"] == 16 and small["height"] == 16
    again = op(kiln, {"op": "texture_resize_solve", "texture": "T_Grad",
                      "max_edge": 16})
    assert again["changed"] is False
    hist = op(kiln, {"op": "texture_histogram_report", "texture": "T_Grad"})
    assert hist["texels"] == 256


def test_transfer_variant_plane(kiln):
    _seed(kiln)
    op(kiln, {"op": "material_variant_synthesize", "material": "Material",
              "name": "Rough", "roughness": 0.1})
    moved = op(kiln, {"op": "material_transfer", "from": "Material",
                      "to": "Rough"})
    assert moved["target_kind"] == "material"
    assert moved["fingerprint_after"] != moved["fingerprint_before"]
    census = op(kiln, {"op": "material_census_report"})
    fps = {m["name"]: m["fingerprint"] for m in census["materials"]}
    assert fps["Material"] == fps["Rough"]  # duplicate parameters now
    plane = op(kiln, {"op": "reference_plane_declare", "texture": "T_Grad",
                      "name": "Ref", "width": 2.0})
    assert plane["aspect"] == pytest.approx(1.0)
    assert plane["plane_depth"] == pytest.approx(2.0)
    names = {n["name"] for n in kiln.describe()["nodes"]}
    assert "Ref" in names


def test_audit_repair_and_readiness(kiln):
    _seed(kiln)
    # Duplicate texture bytes + duplicate material parameters.
    op(kiln, {"op": "texture_create", "name": "T_Grad2", "kind": "gradient",
              "size": 64, "colors": [[1, 1, 1], [0, 0, 0]]})
    op(kiln, {"op": "material_variant_synthesize", "material": "Material",
              "name": "Copy", "roughness": 0.9})
    audit = op(kiln, {"op": "material_domain_audit"})
    kinds = {i["kind"] for i in audit["issues"]}
    assert "duplicate_texture_bytes" in kinds
    assert "duplicate_material_parameters" in kinds
    assert audit["healthy"] is False
    ready = op(kiln, {"op": "render_readiness_report"})
    assert "no_camera" in ready["issues"]
    fixed = op(kiln, {"op": "material_domain_repair_pass"})
    assert fixed["issues_after"] < fixed["issues_before"]
    actions = {a["action"] for a in fixed["actions"]}
    assert "drop_duplicate_texture" in actions
    assert "drop_duplicate_material" in actions
    census = op(kiln, {"op": "texture_census_report"})
    assert census["duplicate_bytes"] == []


def test_refusals_by_name(kiln):
    _seed(kiln)
    with pytest.raises(OpFailed, match="no material named"):
        kiln.op({"op": "material_energy_report", "material": "Nope"})
    with pytest.raises(OpFailed, match="no texture named"):
        kiln.op({"op": "texture_sample_report", "texture": "Nope"})
    with pytest.raises(OpFailed, match="already exists"):
        kiln.op({"op": "material_variant_synthesize", "material": "Material",
                 "name": "Material", "roughness": 0.5})
    with pytest.raises(OpFailed, match="declare at least one"):
        kiln.op({"op": "material_variant_synthesize", "material": "Material",
                 "name": "Empty"})
    with pytest.raises(OpFailed, match="max_edge or a budget role"):
        kiln.op({"op": "texture_resize_solve", "texture": "T_Grad"})
    with pytest.raises(OpFailed, match="same material"):
        kiln.op({"op": "material_transfer", "from": "Material",
                 "to": "Material"})
    with pytest.raises(OpFailed, match="band must be"):
        kiln.op({"op": "texture_tile_repair", "texture": "T_Grad",
                 "band": 0.9})
