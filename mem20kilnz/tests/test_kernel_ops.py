"""v4.5 slice 2 — kernel ops: normal_strength, material_merge, slot_clear.

These three ops close the Family F gate codes that were honestly
unfixable for lack of a kernel op: `normal_strength`,
`over_budget_materials`, `over_budget_textures`,
`shader_variant_explosion` and `material_slots_over`. The gate now
measures effective normal strength (map texels with the material's
normal_scale applied to tangent-space XY, glTF semantics), and the
`normal_strength` solve shares that measurement, so a repair the
gate names re-validates under the same numbers it was judged by.

Ground truth recorded here so a regression has to argue with a number:

- Op surface is 1124 (529 + 3 v4.5 kernel ops + 2 v4.5 neural ops + 6 v4.5 beauty ops + 22 v5 lens ops + 11 v5 reflib ops + 8 v5 refinement ops + 31 v5 protocol/verification ops + 28 v5 UV-flow ops + 28 v5 transmission ops + 28 v5 detail-field ops + 28 v5 intent/planning ops + 28 v5 provenance/merge ops + 28 v5 manufacture/CAM ops + 28 v5 interop/scene/lighting ops + 28 v5 neural-depth ops + 28 v5 grooming ops + 28 v5 cloth/soft-body ops + 34 v6 animation-depth ops).
- A checker normal map with colours [1,1,0.6]/[0,0,0.6] measures
  mean deviation 81.9505 deg; solving to 23.5 deg lands
  normal_scale 0.0614918 and effective mean 23.5 deg.
- A weak map [0.51,0.5,1]/[0.49,0.5,1] measures 1.14554 deg;
  solving to 23.5 deg lands normal_scale 21.7448.
- A black/white checkerboard used as a normal map floors at
  45.00004 deg effective (half its texels point into the surface);
  scaling cannot fix it and both the op and the gate say so.
- A near-flat map [0.5,0.5,1] measures 0.31776 deg (8-bit
  quantisation); reaching 23.5 deg needs scale ~78.4, over the
  honest cap of 64, and is refused with the numbers named.
"""

from __future__ import annotations

import json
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


def _node(kiln, name):
    return next(n for n in kiln.describe()["nodes"] if n["name"] == name)


def _box_with_normal(kiln, colors):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    kiln.op({"op": "texture_create", "name": "T_N", "kind": "checker",
             "size": 64, "colors": colors})
    kiln.op({"op": "set_texture", "target": "Box", "slot": "normal",
             "texture": "T_N"})


def _fixable(kiln, code, **budgets):
    data = kiln.op({"op": "gate_fixable", **budgets})["data"]
    return [f for f in data["fixable"] if f["code"] == code], \
        [f for f in data["unfixable"] if f["code"] == code]


# ---------------------------------------------------------------------------
# Op surface.
# ---------------------------------------------------------------------------


def test_op_surface_grew_by_three(kiln):
    assert kiln.ping()["ops"] == 1295
    names = kiln.op_names()
    for op in ("normal_strength", "material_merge", "slot_clear"):
        assert op in names


# ---------------------------------------------------------------------------
# normal_strength.
# ---------------------------------------------------------------------------


def test_normal_strength_scale_set_and_measured(kiln):
    _box_with_normal(kiln, [[1, 1, 0.6], [0, 0, 0.6]])
    data = kiln.op({"op": "normal_strength", "target": "Box",
                    "scale": 0.5})["data"]
    assert data["normal_scale_before"] == 1.0
    assert data["normal_scale"] == 0.5
    assert data["mean_deg_before"] == pytest.approx(81.95053302446557)
    assert 0.0 < data["mean_deg"] < data["mean_deg_before"]
    assert _node(kiln, "Box")["normal_scale"] == 0.5


def test_normal_strength_solve_strong_map(kiln):
    _box_with_normal(kiln, [[1, 1, 0.6], [0, 0, 0.6]])
    data = kiln.op({"op": "normal_strength", "target": "Box",
                    "target_mean_deg": 23.5})["data"]
    assert data["normal_scale"] == pytest.approx(0.06149175763130188, rel=1e-5)
    assert data["mean_deg"] == pytest.approx(23.5, abs=1e-4)
    # The gate judges the same effective number: finding gone.
    assert kiln.op({"op": "gate_normal_strength"})["data"]["findings"] == []


def test_normal_strength_solve_weak_map(kiln):
    _box_with_normal(kiln, [[0.51, 0.5, 1], [0.49, 0.5, 1]])
    gate = kiln.op({"op": "gate_normal_strength"})["data"]
    assert gate["meshes"][0]["strength"]["mean_deg"] == \
        pytest.approx(1.1455426214098106)
    assert [f["code"] for f in gate["findings"]] == ["normal_strength"]
    data = kiln.op({"op": "normal_strength", "target": "Box",
                    "target_mean_deg": 23.5})["data"]
    assert data["normal_scale"] == pytest.approx(21.74479866027832, rel=1e-5)
    assert data["mean_deg"] == pytest.approx(23.5, abs=1e-4)
    assert kiln.op({"op": "gate_normal_strength"})["data"]["findings"] == []


def test_normal_strength_refusals(kiln):
    _box_with_normal(kiln, [[1, 1, 0.6], [0, 0, 0.6]])
    for args in ({"scale": 0.0}, {"scale": -1.0},
                 {"scale": 0.5, "target_mean_deg": 20.0}, {},
                 {"target_mean_deg": 0.0}, {"target_mean_deg": 90.0}):
        with pytest.raises(OpFailed):
            kiln.op({"op": "normal_strength", "target": "Box", **args})
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "normal_strength", "material": "Nope", "scale": 0.5})
    assert "Nope" in str(exc.value)
    # Nothing moved.
    assert _node(kiln, "Box")["normal_scale"] == 1.0


def test_normal_strength_solve_needs_a_map(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "normal_strength", "target": "Box",
                 "target_mean_deg": 23.5})
    assert "no normal map" in str(exc.value)
    # Absolute scale still works without a map, mean unmeasured.
    data = kiln.op({"op": "normal_strength", "target": "Box",
                    "scale": 2.0})["data"]
    assert data["normal_scale"] == 2.0
    assert data["mean_deg"] is None


def test_normal_strength_floor_is_refused_and_unfixable(kiln):
    # Black/white checkerboard: half the texels point into the
    # surface, effective mean floors at 45 deg.
    _box_with_normal(kiln, [[1, 1, 1], [0, 0, 0]])
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "normal_strength", "target": "Box",
                 "target_mean_deg": 23.5})
    assert "45.000041" in str(exc.value)
    fixable, unfixable = _fixable(kiln, "normal_strength")
    assert fixable == []
    assert len(unfixable) == 1
    assert "cannot be scaled flat" in unfixable[0]["reason"]


def test_normal_strength_too_flat_is_refused_and_unfixable(kiln):
    _box_with_normal(kiln, [[0.5, 0.5, 1], [0.5, 0.5, 1]])
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "normal_strength", "target": "Box",
                 "target_mean_deg": 23.5})
    assert "78.401989" in str(exc.value)
    fixable, unfixable = _fixable(kiln, "normal_strength")
    assert fixable == []
    assert "too flat" in unfixable[0]["reason"]


# ---------------------------------------------------------------------------
# material_merge.
# ---------------------------------------------------------------------------


def _hero_materials(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    kiln.op({"op": "texture_create", "name": "T_HeroBase", "kind": "checker",
             "size": 64, "material": "Hero", "slot": "base_color"})
    kiln.op({"op": "texture_create", "name": "T_AltBase", "kind": "gradient",
             "size": 64, "material": "HeroAlt", "slot": "base_color"})
    kiln.op({"op": "texture_create", "name": "T_AltNorm", "kind": "checker",
             "size": 64, "material": "HeroAlt", "slot": "normal"})
    kiln.op({"op": "texture_create", "name": "T_AltGlow", "kind": "gradient",
             "size": 64, "material": "HeroAlt", "slot": "emissive"})


def test_material_merge_semantics(kiln):
    _hero_materials(kiln)
    data = kiln.op({"op": "material_merge", "into": "Hero",
                    "from": "HeroAlt"})["data"]
    assert data["materials_before"] == 3  # Box's Material + Hero + HeroAlt
    assert data["materials_after"] == 2
    assert data["slots_adopted"] == ["normal", "emissive"]
    # Hero's own base_color won; HeroAlt's was orphaned and dropped.
    assert data["textures_removed"] == ["T_AltBase"]
    mats = kiln.op({"op": "gate_material_count"})["data"]["materials"]
    assert {m["material"]: m["slots"] for m in mats} == \
        {"Material": 0, "Hero": 3}
    tex = kiln.op({"op": "gate_texture_budget"})["data"]["textures"]
    assert {t["name"] for t in tex} == {"T_HeroBase", "T_AltNorm", "T_AltGlow"}


def test_material_merge_reassigns_nodes_and_into_wins(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    kiln.op({"op": "set_material", "target": "Box",
             "albedo": [0.9, 0.1, 0.1], "roughness": 0.9})
    kiln.op({"op": "texture_create", "name": "T_HeroBase", "kind": "checker",
             "size": 64, "material": "Hero", "slot": "base_color"})
    # Box's auto material is named "Material" (first match).
    data = kiln.op({"op": "material_merge", "into": "Hero",
                    "from": "Material"})["data"]
    assert data["nodes_reassigned"] == 1
    row = _node(kiln, "Box")
    assert row["material"] == "Hero"
    # into wins scalars: Box's red, rough material is gone.
    assert row["albedo"] != pytest.approx([0.9, 0.1, 0.1])
    assert row["roughness"] == pytest.approx(0.45)
    assert row["textures"] == {"base_color": "T_HeroBase"}


def test_material_merge_refusals(kiln):
    _hero_materials(kiln)
    for args in ({"into": "Hero", "from": "Hero"},
                 {"into": "Hero", "from": "Nope"},
                 {"into": "Nope", "from": "Hero"},
                 {"into": "Hero"}):
        with pytest.raises(OpFailed):
            kiln.op({"op": "material_merge", **args})
    assert kiln.op({"op": "gate_material_count"})["data"]["count"] == 3


# ---------------------------------------------------------------------------
# slot_clear.
# ---------------------------------------------------------------------------


def test_slot_clear_drops_unreferenced_texture(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    kiln.op({"op": "texture_create", "name": "T_Glow", "kind": "gradient",
             "size": 64})
    kiln.op({"op": "set_texture", "target": "Box", "slot": "emissive",
             "texture": "T_Glow"})
    data = kiln.op({"op": "slot_clear", "target": "Box",
                    "slot": "emissive"})["data"]
    assert data["was_set"] is True
    assert data["cleared"] == "T_Glow"
    assert data["texture_removed"] == "T_Glow"
    assert _node(kiln, "Box").get("textures", {}) == {}
    assert kiln.op({"op": "gate_texture_budget"})["data"]["total"]["count"] == 0
    # Clearing again is an honest no-op, not an error.
    data = kiln.op({"op": "slot_clear", "target": "Box",
                    "slot": "emissive"})["data"]
    assert data["was_set"] is False
    assert data["cleared"] is None
    assert data["texture_removed"] is None


def test_slot_clear_keeps_shared_texture(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    kiln.op({"op": "texture_create", "name": "T_Shared", "kind": "checker",
             "size": 64})
    kiln.op({"op": "set_texture", "target": "Box", "slot": "base_color",
             "texture": "T_Shared"})
    kiln.op({"op": "set_texture", "target": "Box", "slot": "emissive",
             "texture": "T_Shared"})
    data = kiln.op({"op": "slot_clear", "target": "Box",
                    "slot": "emissive"})["data"]
    assert data["cleared"] == "T_Shared"
    assert data["texture_removed"] is None
    assert _node(kiln, "Box")["textures"] == {"base_color": "T_Shared"}


def test_slot_clear_refusals(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "slot_clear", "target": "Box", "slot": "shininess"})
    assert "shininess" in str(exc.value)
    with pytest.raises(OpFailed):
        kiln.op({"op": "slot_clear", "material": "Nope", "slot": "emissive"})


def test_slot_clear_round_trips_glb_and_save(kiln, tmp_path):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    kiln.op({"op": "uv_box", "target": "Box"})
    kiln.op({"op": "texture_create", "name": "T_Glow", "kind": "gradient",
             "size": 64})
    kiln.op({"op": "set_texture", "target": "Box", "slot": "emissive",
             "texture": "T_Glow"})
    kiln.op({"op": "slot_clear", "target": "Box", "slot": "emissive"})
    glb = tmp_path / "box.glb"
    kiln.export(str(glb))
    mat = _glb_json(glb)["materials"][0]
    assert "emissiveTexture" not in mat.get("pbrMetallicRoughness", {})
    assert "emissiveTexture" not in mat
    path = tmp_path / "scene.json"
    kiln.save(str(path))
    kiln.op({"op": "new"})
    kiln.open(str(path))
    assert _node(kiln, "Box").get("textures", {}) == {}


# ---------------------------------------------------------------------------
# Gate repairs end to end: the named fix actually fixes.
# ---------------------------------------------------------------------------


def test_gate_repair_normal_strength(kiln):
    _box_with_normal(kiln, [[1, 1, 0.6], [0, 0, 0.6]])
    fixable, unfixable = _fixable(kiln, "normal_strength")
    assert unfixable == []
    assert len(fixable) == 1
    assert fixable[0]["fix_op"] == "normal_strength"
    assert fixable[0]["fix_params"] == {"target": "Box",
                                        "target_mean_deg": 23.5}
    kiln.op({"op": fixable[0]["fix_op"], **fixable[0]["fix_params"]})
    assert kiln.op({"op": "gate_normal_strength"})["data"]["findings"] == []


def test_gate_repair_material_slots_over(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    for slot in ("base_color", "normal", "emissive"):
        kiln.op({"op": "texture_create", "name": f"T_{slot}",
                 "kind": "checker", "size": 64})
        kiln.op({"op": "set_texture", "target": "Box", "slot": slot,
                 "texture": f"T_{slot}"})
    fixable, _ = _fixable(kiln, "material_slots_over",
                          max_slots_per_material=2)
    assert len(fixable) == 1
    assert fixable[0]["fix_op"] == "slot_clear"
    # Least structural slot first.
    assert fixable[0]["fix_params"]["slot"] == "emissive"
    kiln.op({"op": fixable[0]["fix_op"], **fixable[0]["fix_params"]})
    fixable, unfixable = _fixable(kiln, "material_slots_over",
                                  max_slots_per_material=2)
    assert fixable == [] and unfixable == []


def test_gate_repair_over_budget_materials_converges(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    kiln.op({"op": "texture_create", "name": "T_A", "kind": "checker",
             "size": 64, "material": "MatA", "slot": "base_color"})
    kiln.op({"op": "texture_create", "name": "T_B", "kind": "gradient",
             "size": 64, "material": "MatB", "slot": "base_color"})
    assert kiln.op({"op": "gate_material_count"})["data"]["count"] == 3
    for _ in range(5):
        fixable, unfixable = _fixable(kiln, "over_budget_materials",
                                      max_materials=1)
        if not fixable and not unfixable:
            break
        assert len(fixable) == 1 and unfixable == []
        assert fixable[0]["fix_op"] == "material_merge"
        kiln.op({"op": fixable[0]["fix_op"], **fixable[0]["fix_params"]})
    assert kiln.op({"op": "gate_material_count"})["data"]["count"] == 1


def test_gate_repair_over_budget_textures(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    kiln.op({"op": "texture_create", "name": "T_A", "kind": "checker",
             "size": 64, "material": "MatA", "slot": "base_color"})
    kiln.op({"op": "texture_create", "name": "T_B", "kind": "gradient",
             "size": 64, "material": "MatB", "slot": "base_color"})
    fixable, unfixable = _fixable(kiln, "over_budget_textures",
                                  max_textures=1)
    assert unfixable == []
    assert len(fixable) == 1
    assert fixable[0]["fix_op"] == "slot_clear"
    kiln.op({"op": fixable[0]["fix_op"], **fixable[0]["fix_params"]})
    assert kiln.op({"op": "gate_texture_budget"})["data"]["total"]["count"] == 1
    fixable, unfixable = _fixable(kiln, "over_budget_textures",
                                  max_textures=1)
    assert fixable == [] and unfixable == []


def test_gate_sub_one_material_budget_stays_unfixable(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    fixable, unfixable = _fixable(kiln, "over_budget_materials",
                                  max_materials=0)
    assert fixable == []
    assert len(unfixable) == 1
    assert "below a single material" in unfixable[0]["reason"]


# ---------------------------------------------------------------------------
# DSL verbs.
# ---------------------------------------------------------------------------


def test_dsl_verbs(kiln):
    _box_with_normal(kiln, [[1, 1, 0.6], [0, 0, 0.6]])
    assert kiln.command("normal_strength Box mean 23.5")["ok"] is True
    assert _node(kiln, "Box")["normal_scale"] == \
        pytest.approx(0.06149175763130188, rel=1e-5)
    assert kiln.command("normal_strength Box 0.5")["ok"] is True
    assert _node(kiln, "Box")["normal_scale"] == 0.5
    kiln.op({"op": "texture_create", "name": "T_Glow", "kind": "gradient",
             "size": 64})
    kiln.op({"op": "set_texture", "target": "Box", "slot": "emissive",
             "texture": "T_Glow"})
    assert kiln.command("slot_clear Box emissive")["ok"] is True
    assert _node(kiln, "Box")["textures"] == {"normal": "T_N"}
    _hero_materials(kiln)
    assert kiln.command("material_merge Hero HeroAlt")["ok"] is True
    mats = kiln.op({"op": "gate_material_count"})["data"]["materials"]
    assert "HeroAlt" not in {m["material"] for m in mats}
    assert kiln.command("slot_clear material Hero emissive")["ok"] is True
