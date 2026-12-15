"""v3.0 P13 slice 6 — Family F: verification as a service (F01-F20).

Family F is the gate other tools call: every op measures the live
scene against a named rule and reports the measurement with its
verdict. All twenty gate ops are read-only. Preflight and
import-sim are fixed, documented rule tables over measured scene
values — no target-engine SDK and no engine install on this host.
Collision proxies are a naming convention (COL_ / UCX_ meshes).
Findings with no fixing op in the kernel are listed under
`unfixable` with the reason, never given a made-up op.

Ground truth recorded here so a regression has to argue with a number:

- Registry: Family F is 20/20 built; novel built is 255
  (16 A + 20 B + 20 C + 30 D + 20 E + 20 F + 20 G + 18 H + 18 I + 20 J + 10 K + 43 L). Op surface is 920
  (438 + 10 P17 factory ops + 4 P17 finishing ops + 1 Alembic op + 2 P3 interop ops + 11 P4/P5 ops + 13 P6 ops + 10 P8 ops + 5 P12 ops + 8 P14 ops + 12 P15 ops + 7 beyond-v3.0 collab ops + 7 beyond-v3.0 marketplace ops + 1 beyond-v3.0 manufacture-kernel op + 3 v4.5 kernel ops + 2 v4.5 neural ops + 6 v4.5 beauty ops + 22 v5 lens ops + 11 v5 reflib ops + 8 v5 refinement ops + 31 v5 protocol/verification ops + 28 v5 UV-flow ops + 28 v5 transmission ops + 28 v5 detail-field ops + 28 v5 intent/planning ops + 28 v5 provenance/merge ops + 28 v5 manufacture/CAM ops + 28 v5 interop/scene/lighting ops + 28 v5 neural-depth ops + 28 v5 grooming ops + 28 v5 cloth/soft-body ops + 34 v6 animation-depth ops). The opset version is
  ``1:1276:fnv1a:8f6cd1fee4587063``.
- A default unit cube is 12 triangles, 8 vertices, volume 1.0.
  It validates with verdict pass: 0 fails, 1 warn
  (collision_missing), 4 infos (no_uvs, no_texel_density,
  no_normal_map, no_lods).
- A default plane validates fail with a `holes` finding; the
  gate's fix for it is `fill`, and running `fill` removes it.
- A cube with `uv_box` has 12 triangles with UVs and an overlap
  fraction of 1.0 (every triangle's UV box covers the whole atlas).
- Texel density on a box-UV'd cube with a 256px checker texture
  is uniform: mean 256.0 texels per world unit, CV 0.0.
- A checker texture used as a normal map measures mean deviation
  72.37 deg — over the 45 deg strong threshold.
- Two unit cubes at the same position interpenetrate; moved 5
  units apart they do not. The push-out axis for coincident cubes
  is 0 (x) with distance 1.0.
- Two cubes sharing one edge, joined and welded, have exactly 1
  non-manifold edge (4 faces) at the shared edge.
- A sphere (32 segments, 960 triangles) builds LODs at exactly
  the 60/30/15% ceilings: 576 / 288 / 144 triangles.
- A 0.01-size cube among unit cubes is a `scale_outlier` warn;
  renaming it to "bad name" is a `naming_violation` fail.
- Unreal preflight on a box-UV'd cube with an enclosing COL_
  proxy passes; without the proxy it fails on collision, and
  without UVs it fails on lightmap_uv.
"""
from __future__ import annotations

import hashlib
import json
from pathlib import Path

import pytest

from mem20kilnz.errors import OpFailed

FAMILY_F_OPS = (
    "gate_validate", "gate_budget", "gate_report", "gate_preflight",
    "gate_import_sim", "gate_perf_predict", "gate_texture_budget",
    "gate_shader_variants", "gate_lod_chain", "gate_collision_proxy",
    "gate_material_count", "gate_uv_overlap", "gate_texel_density",
    "gate_normal_strength", "gate_nonmanifold", "gate_degenerate",
    "gate_scale_consistency", "gate_naming", "gate_interpenetration",
    "gate_fixable",
)


def _sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def _cube(kiln, name="Cube", **kw):
    op = {"op": "create", "primitive": "cube", "name": name}
    op.update(kw)
    kiln.op(op)
    return name


def _codes(data):
    return [f["code"] for f in data["findings"]]


# ---------------------------------------------------------------------------
# Registry and op surface.
# ---------------------------------------------------------------------------


def test_f_registry_counts(kiln):
    status = kiln.op({"op": "p13_status"})["data"]
    assert status["novel"] == {"total": 255, "built": 255}
    assert status["parity"] == {"total": 62, "built": 0}
    assert status["tracked"] == 317
    assert status["built"] == 255
    assert status["families"]["F"] == {"total": 20, "built": 20, "novel": True}
    fam_f = kiln.op({"op": "p13_list", "family": "F"})["data"]
    assert fam_f["count"] == 20
    assert fam_f["built"] == 20
    assert [f["id"] for f in fam_f["features"]] == ["F%02d" % i for i in range(1, 21)]
    assert all(f["status"] == "built" for f in fam_f["features"])
    assert all(f["ops"] for f in fam_f["features"]), "a built feature names its op"
    built = kiln.op({"op": "p13_list", "status": "built"})["data"]
    assert built["count"] == 255
    assert {f["family"] for f in built["features"]} == {"A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L"}


def test_f_op_surface_502(kiln):
    assert kiln.ping()["ops"] == 1276
    names = kiln.op_names()
    for name in FAMILY_F_OPS:
        assert name in names, name


def test_f_opset_version(kiln):
    data = kiln.op({"op": "proto_opset_version"})["data"]
    assert data["version"] == "1:1276:fnv1a:8f6cd1fee4587063"
    assert data["ops"] == 1276


# ---------------------------------------------------------------------------
# F01 gate_validate.
# ---------------------------------------------------------------------------


def test_f01_validate_cube_passes(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    data = kiln.op({"op": "gate_validate"})["data"]
    assert data["verdict"] == "pass"
    assert data["passed"] is True
    # #584: primitives carry UVs now, so no_uvs is gone; the cube's
    # atlas charts trip the gate's bbox uv_overlap measure instead
    # (same measure that reads uv_box as fraction 1.0, see f12).
    assert data["counts"] == {"fail": 0, "warn": 2, "info": 3}
    assert _codes(data) == [
        "uv_overlap", "no_texel_density", "no_normal_map", "no_lods", "collision_missing",
    ]


def test_f01_validate_plane_fails_on_holes(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "plane", "name": "Plane"})
    data = kiln.op({"op": "gate_validate"})["data"]
    assert data["verdict"] == "fail"
    assert data["passed"] is False
    assert "holes" in _codes(data)
    holes = [f for f in data["findings"] if f["code"] == "holes"][0]
    assert holes["severity"] == "fail"
    assert holes["location"]["boundary_edges"] == 4


def test_f01_validate_empty_scene_fails(kiln):
    kiln.op({"op": "new"})
    with pytest.raises(OpFailed, match="no mesh geometry"):
        kiln.op({"op": "gate_validate"})


def test_f01_validate_unknown_mesh_fails(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    with pytest.raises(OpFailed, match="no mesh named"):
        kiln.op({"op": "gate_validate", "mesh": "Nope"})


def test_f01_validate_mesh_filter(kiln):
    kiln.op({"op": "new"})
    _cube(kiln, "Cube")
    kiln.op({"op": "create", "primitive": "plane", "name": "Plane"})
    data = kiln.op({"op": "gate_validate", "mesh": "Cube"})["data"]
    assert data["verdict"] == "pass"
    data = kiln.op({"op": "gate_validate", "mesh": "Plane"})["data"]
    assert data["verdict"] == "fail"


def test_f01_validate_fill_actually_fixes_holes(kiln):
    # The gate names the fix; the fix works when applied. Delete the top
    # face of a cube (a real hole: a boundary loop with no face), confirm
    # gate_validate fails with holes, run the fix op gate_fixable
    # recommends (fill), and confirm the holes finding is gone. A lone
    # plane is NOT used here: its boundary loop already has a face, so
    # fill correctly refuses it ("fill: no loop") — the hole in a plane
    # is its whole face, not a missing face.
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Cube"})
    kiln.op({"op": "select_faces", "region": "top"})
    kiln.op({"op": "delete_faces"})
    data = kiln.op({"op": "gate_validate"})["data"]
    assert data["verdict"] == "fail"
    assert "holes" in _codes(data)
    fix = kiln.op({"op": "gate_fixable"})["data"]
    holes = [f for f in fix["fixable"] if f["code"] == "holes"]
    assert len(holes) == 1
    assert holes[0]["fix_op"] == "fill"
    result = kiln.op({"op": "fill"})
    assert result["ok"] is True
    data = kiln.op({"op": "gate_validate"})["data"]
    assert "holes" not in _codes(data)
    assert data["verdict"] == "pass"


# ---------------------------------------------------------------------------
# F02 gate_budget.
# ---------------------------------------------------------------------------


def test_f02_budget_cube_passes_defaults(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    data = kiln.op({"op": "gate_budget"})["data"]
    assert data["verdict"] == "pass"
    assert data["passed"] is True
    budgets = {b["budget"]: b for b in data["budgets"]}
    assert budgets["max_total_tris"]["measured"] == 12
    assert budgets["max_total_tris"]["pass"] is True
    assert budgets["max_draw_calls"]["measured"] == 1


def test_f02_budget_total_tris_enforced(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    data = kiln.op({"op": "gate_budget", "max_total_tris": 5})["data"]
    assert data["verdict"] == "fail"
    assert data["passed"] is False
    failed = [b for b in data["budgets"] if not b["pass"]]
    assert {b["budget"] for b in failed} == {"max_total_tris"}


def test_f02_budget_per_mesh_named(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    data = kiln.op({"op": "gate_budget", "max_tris_per_mesh": 5})["data"]
    assert data["verdict"] == "fail"
    failed = [b for b in data["budgets"] if not b["pass"]]
    assert failed[0]["budget"] == "max_tris_per_mesh:Cube"
    assert failed[0]["measured"] == 12


# ---------------------------------------------------------------------------
# F03 gate_report.
# ---------------------------------------------------------------------------


def test_f03_report_schema(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    data = kiln.op({"op": "gate_report"})["data"]
    assert data["schema"] == "kiln-gate-report/1"
    assert data["verdict"] == "pass"
    assert data["summary"] == {"findings": 5, "fails": 0, "warns": 2, "infos": 3}
    assert data["findings"][0]["code"] == "uv_overlap"  # #584: cube has UVs
    assert "detail" in data
    assert "uv" in data["detail"]
    assert data["budgets"]["max_tris_per_mesh"] == 65535


# ---------------------------------------------------------------------------
# F04 gate_preflight / F05 gate_import_sim.
# ---------------------------------------------------------------------------


def test_f04_preflight_unity_cube(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    data = kiln.op({"op": "gate_preflight", "target": "unity"})["data"]
    assert data["target"] == "unity"
    assert data["verdict"] == "pass"
    checks = {c["check"]: c["status"] for c in data["checks"]}
    assert checks["vertex_limit"] == "pass"
    assert checks["texture_size"] == "pass"
    assert checks["triangulate_quads"] == "info"
    assert checks["axis_convert"] == "info"
    assert data["measured"]["triangles"] == 12
    assert data["measured"]["quads"] == 6


def test_f04_preflight_unknown_target_fails(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    with pytest.raises(OpFailed, match="target must be"):
        kiln.op({"op": "gate_preflight", "target": "blender"})


def test_f04_preflight_unreal_needs_collision_and_uvs(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    data = kiln.op({"op": "gate_preflight", "target": "unreal"})["data"]
    assert data["verdict"] == "fail"
    checks = {c["check"]: c["status"] for c in data["checks"]}
    assert checks["collision"] == "fail"
    # #584: the cube primitive carries UVs, so lightmap_uv passes
    # out of the box; only the missing proxy fails.
    assert checks["lightmap_uv"] == "pass"
    # Add an enclosing proxy: both checks pass.
    kiln.op({"op": "uv_box", "target": "Cube"})
    kiln.op({"op": "create", "primitive": "cube", "name": "COL_Cube",
             "size": [1.2, 1.2, 1.2]})
    data = kiln.op({"op": "gate_preflight", "target": "unreal"})["data"]
    assert data["verdict"] == "pass"
    checks = {c["check"]: c["status"] for c in data["checks"]}
    assert checks["collision"] == "pass"
    assert checks["lightmap_uv"] == "pass"


def test_f05_import_sim_tables(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    unity = kiln.op({"op": "gate_import_sim", "target": "unity"})["data"]
    assert unity["target"] == "unity"
    pred = unity["predictions"]
    assert pred["triangulate_quads"] == 6
    assert pred["scale_factor"] == 1.0
    assert "Y-up" in pred["axis_convert"]
    assert pred["texture_flip_y"] is True
    assert pred["vertex_split"] == []
    unreal = kiln.op({"op": "gate_import_sim", "target": "unreal"})["data"]
    assert unreal["predictions"]["scale_factor"] == 100.0
    assert unreal["predictions"]["axis_convert"] == "Y-up to Z-up"
    godot = kiln.op({"op": "gate_import_sim", "target": "godot"})["data"]
    assert godot["predictions"]["axis_convert"] == "none: glTF is Y-up natively"
    assert godot["predictions"]["texture_flip_y"] is False


# ---------------------------------------------------------------------------
# F06 gate_perf_predict / F07 gate_texture_budget / F08 variants.
# ---------------------------------------------------------------------------


def test_f06_perf_predict_cube(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    data = kiln.op({"op": "gate_perf_predict"})["data"]
    est = data["estimates"]
    assert est["draw_calls"] == 1
    assert est["triangles"] == 12
    assert est["vertices"] == 8
    assert est["texture_memory_mb"] == 0.0
    assert est["vertex_memory_mb"] == pytest.approx(8 * 32 / 1e6)
    assert "model" in est


def test_f06_perf_predict_budgets_checked(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    data = kiln.op({"op": "gate_perf_predict", "max_draw_calls": 0})["data"]
    assert data["verdict"] == "fail"
    assert data["budgets"]["draw_calls"]["pass"] is False


def test_f07_texture_budget_no_textures(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    data = kiln.op({"op": "gate_texture_budget"})["data"]
    assert data["verdict"] == "pass"
    assert data["textures"] == []
    assert data["total"]["count"] == 0


def test_f07_texture_budget_checker(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    kiln.op({"op": "texture_create", "name": "T_Checker", "kind": "checker",
             "width": 256, "height": 256})
    data = kiln.op({"op": "gate_texture_budget"})["data"]
    assert data["verdict"] == "pass"
    assert len(data["textures"]) == 1
    assert data["textures"][0]["width"] == 256
    assert data["textures"][0]["longest_edge_ok"] is True
    assert data["total"]["memory_mb"] == pytest.approx(0.0038866666666666663)
    over = kiln.op({"op": "gate_texture_budget", "max_texture_px": 128})["data"]
    assert over["verdict"] == "fail"
    assert over["textures"][0]["longest_edge_ok"] is False


def test_f08_shader_variants(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    data = kiln.op({"op": "gate_shader_variants"})["data"]
    assert data["features_used"] == []
    assert data["estimated_variants"] == 1
    assert data["verdict"] == "pass"
    kiln.op({"op": "texture_create", "name": "T_Checker", "kind": "checker",
             "width": 64, "height": 64})
    kiln.op({"op": "set_texture", "target": "Cube", "slot": "base_color",
             "texture": "T_Checker"})
    kiln.op({"op": "set_texture", "target": "Cube", "slot": "normal",
             "texture": "T_Checker"})
    data = kiln.op({"op": "gate_shader_variants"})["data"]
    assert data["features_used"] == ["base_color_texture", "normal_map"]
    assert data["estimated_variants"] == 4
    assert data["distinct_combinations"] == 1
    assert data["model"].startswith("worst case 2^n")


# ---------------------------------------------------------------------------
# F09 gate_lod_chain.
# ---------------------------------------------------------------------------


def test_f09_lod_chain_no_lods_is_info(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    data = kiln.op({"op": "gate_lod_chain"})["data"]
    assert data["verdict"] == "pass"
    assert _codes(data) == ["no_lods"]


def test_f09_lod_chain_sphere_at_ceilings(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball", "segments": 32})
    kiln.op({"op": "lod"})
    data = kiln.op({"op": "gate_lod_chain"})["data"]
    assert data["verdict"] == "pass"
    levels = data["meshes"][0]["levels"]
    assert [lv["triangles"] for lv in levels] == [576, 288, 144]
    assert [lv["ratio"] for lv in levels] == [0.6, 0.3, 0.15]
    assert all(lv["valid"] for lv in levels)


# ---------------------------------------------------------------------------
# F10 gate_collision_proxy.
# ---------------------------------------------------------------------------


def test_f10_collision_missing_warns_by_default(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    data = kiln.op({"op": "gate_collision_proxy"})["data"]
    assert data["verdict"] == "pass"
    assert _codes(data) == ["collision_missing"]
    assert data["findings"][0]["severity"] == "warn"
    assert data["meshes"][0]["enclosed"] is False


def test_f10_collision_missing_fails_when_required(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    data = kiln.op({"op": "gate_collision_proxy", "require_collision": True})["data"]
    assert data["verdict"] == "fail"
    assert data["findings"][0]["severity"] == "fail"


def test_f10_collision_enclosing_proxy_passes(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    kiln.op({"op": "create", "primitive": "cube", "name": "COL_Cube",
             "size": [1.2, 1.2, 1.2]})
    data = kiln.op({"op": "gate_collision_proxy"})["data"]
    assert data["verdict"] == "pass"
    assert data["findings"] == []
    assert data["meshes"][0]["proxy"] == "COL_Cube"
    assert data["meshes"][0]["enclosed"] is True


def test_f10_collision_small_proxy_does_not_enclose(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    kiln.op({"op": "create", "primitive": "cube", "name": "COL_Cube",
             "size": [0.5, 0.5, 0.5]})
    data = kiln.op({"op": "gate_collision_proxy"})["data"]
    assert data["verdict"] == "fail"
    assert _codes(data) == ["collision_not_enclosing"]


# ---------------------------------------------------------------------------
# F11 gate_material_count.
# ---------------------------------------------------------------------------


def test_f11_material_count_defaults(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    data = kiln.op({"op": "gate_material_count"})["data"]
    assert data["verdict"] == "pass"
    assert data["count"] == 1
    assert data["materials"][0]["slots"] == 0


def test_f11_material_count_budget_enforced(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    data = kiln.op({"op": "gate_material_count", "max_materials": 0})["data"]
    assert data["verdict"] == "fail"
    assert _codes(data) == ["over_budget_materials"]


# ---------------------------------------------------------------------------
# F12 gate_uv_overlap.
# ---------------------------------------------------------------------------


def test_f12_uv_overlap_no_uvs_is_info(kiln):
    # #584: a fresh cube carries atlas UVs (12 faces with UV), so
    # the no_uvs info no longer fires for primitives.
    kiln.op({"op": "new"})
    _cube(kiln)
    data = kiln.op({"op": "gate_uv_overlap"})["data"]
    assert data["verdict"] == "pass"
    assert data["meshes"][0]["faces_with_uv"] == 12
    assert "no_uvs" not in _codes(data)


def test_f12_uv_overlap_box_uv_is_full(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    kiln.op({"op": "uv_box", "target": "Cube"})
    data = kiln.op({"op": "gate_uv_overlap"})["data"]
    entry = data["meshes"][0]
    assert entry["faces_with_uv"] == 12
    assert entry["overlap_fraction"] == 1.0
    assert entry["hottest_cell"] == 12
    assert len(entry["heatmap"]) == 256
    assert _codes(data) == ["uv_overlap"]
    assert data["grid"] == 16


# ---------------------------------------------------------------------------
# F13 gate_texel_density.
# ---------------------------------------------------------------------------


def test_f13_texel_density_no_texture_is_info(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    kiln.op({"op": "uv_box", "target": "Cube"})
    data = kiln.op({"op": "gate_texel_density"})["data"]
    assert data["verdict"] == "pass"
    assert _codes(data) == ["no_texel_density"]


def test_f13_texel_density_uniform_cube(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    kiln.op({"op": "uv_box", "target": "Cube"})
    kiln.op({"op": "texture_create", "name": "T_Checker", "kind": "checker",
             "width": 256, "height": 256})
    kiln.op({"op": "set_texture", "target": "Cube", "slot": "base_color",
             "texture": "T_Checker"})
    data = kiln.op({"op": "gate_texel_density"})["data"]
    assert data["verdict"] == "pass"
    density = data["meshes"][0]["density"]
    assert density["mean"] == pytest.approx(256.0)
    assert density["cv"] == pytest.approx(0.0)
    assert density["outliers"] == []
    assert data["findings"] == []


# ---------------------------------------------------------------------------
# F14 gate_normal_strength.
# ---------------------------------------------------------------------------


def test_f14_normal_strength_no_map_is_info(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    data = kiln.op({"op": "gate_normal_strength"})["data"]
    assert data["verdict"] == "pass"
    assert _codes(data) == ["no_normal_map"]


def test_f14_normal_strength_checker_is_too_strong(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    kiln.op({"op": "texture_create", "name": "T_Checker", "kind": "checker",
             "width": 64, "height": 64})
    kiln.op({"op": "set_texture", "target": "Cube", "slot": "normal",
             "texture": "T_Checker"})
    data = kiln.op({"op": "gate_normal_strength"})["data"]
    strength = data["meshes"][0]["strength"]
    assert strength["mean_deg"] == pytest.approx(72.36780515867056)
    assert strength["max_deg"] == 90.0
    assert _codes(data) == ["normal_strength"]
    assert data["findings"][0]["severity"] == "warn"


# ---------------------------------------------------------------------------
# F15 gate_nonmanifold / F16 gate_degenerate.
# ---------------------------------------------------------------------------


def test_f15_nonmanifold_cube_is_clean(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    data = kiln.op({"op": "gate_nonmanifold"})["data"]
    assert data["verdict"] == "pass"
    assert data["meshes"][0]["nonmanifold_edges"] == 0
    assert data["findings"] == []


def test_f15_nonmanifold_shared_edge(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "A",
             "translation": [0, 0.5, 0]})
    kiln.op({"op": "create", "primitive": "cube", "name": "B",
             "translation": [1, 0.5, 1]})
    kiln.op({"op": "join", "target": "A", "other": "B"})
    kiln.op({"op": "weld_distance", "target": "A", "distance": 0.001})
    data = kiln.op({"op": "gate_nonmanifold"})["data"]
    assert data["verdict"] == "fail"
    assert data["meshes"][0]["nonmanifold_edges"] == 1
    loc = data["meshes"][0]["locations"][0]
    assert loc["faces"] == 4
    assert loc["a"] == [0.5, -0.5, 0.5]
    assert loc["b"] == [0.5, 0.5, 0.5]
    assert _codes(data) == ["nonmanifold_edge"]


def test_f16_degenerate_cube_is_clean(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    data = kiln.op({"op": "gate_degenerate"})["data"]
    assert data["verdict"] == "pass"
    entry = data["meshes"][0]
    assert entry["degenerate_faces"] == 0
    assert entry["duplicate_vertices"] == []
    assert entry["non_finite_vertices"] == []
    assert data["findings"] == []


def test_f16_degenerate_duplicate_faces_make_dupes(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    kiln.op({"op": "select_faces", "region": "top"})
    kiln.op({"op": "duplicate_faces", "amount": 0})
    data = kiln.op({"op": "gate_degenerate"})["data"]
    entry = data["meshes"][0]
    assert len(entry["duplicate_vertices"]) == 4
    assert entry["degenerate_faces"] == 0
    assert _codes(data) == ["duplicate_vertices"]
    assert data["findings"][0]["severity"] == "warn"


# ---------------------------------------------------------------------------
# F17 gate_scale_consistency / F18 gate_naming / F19 interpenetration.
# ---------------------------------------------------------------------------


def test_f17_scale_consistency_outlier(kiln):
    kiln.op({"op": "new"})
    _cube(kiln, "Cube")
    _cube(kiln, "Cube2")
    _cube(kiln, "Tiny", size=[0.01, 0.01, 0.01])
    data = kiln.op({"op": "gate_scale_consistency"})["data"]
    assert data["verdict"] == "pass"
    assert _codes(data) == ["scale_outlier"]
    finding = data["findings"][0]
    assert finding["severity"] == "warn"
    assert finding["mesh"] == "Tiny"
    assert finding["location"]["ratio"] == pytest.approx(0.01)


def test_f18_naming_default_names_pass(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    data = kiln.op({"op": "gate_naming"})["data"]
    assert data["verdict"] == "pass"
    assert data["findings"] == []
    assert data["convention"].startswith("PascalCase")


def test_f18_naming_bad_name_fails(kiln):
    kiln.op({"op": "new"})
    _cube(kiln, "Cube")
    kiln.op({"op": "rename", "target": "Cube", "to": "bad name"})
    data = kiln.op({"op": "gate_naming"})["data"]
    assert data["verdict"] == "fail"
    assert _codes(data) == ["naming_violation"]
    assert data["violations"][0]["location"]["kind"] == "node"
    assert data["violations"][0]["location"]["name"] == "bad name"


def test_f19_interpenetration_coincident_cubes(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "CubeA"})
    kiln.op({"op": "create", "primitive": "cube", "name": "CubeB"})
    data = kiln.op({"op": "gate_interpenetration"})["data"]
    assert data["verdict"] == "fail"
    assert _codes(data) == ["interpenetration"]
    pair = data["pairs"][0]
    assert pair["a"] == "CubeA"
    assert pair["b"] == "CubeB"
    assert len(pair["intersecting_triangles"]) > 0
    assert pair["push_out_axis"] == 0
    assert pair["push_out_distance"] == pytest.approx(1.0)
    finding = data["findings"][0]
    assert finding["location"]["push_out_axis"] == 0


def test_f19_interpenetration_apart_cubes_pass(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "CubeA"})
    kiln.op({"op": "create", "primitive": "cube", "name": "CubeB",
             "translation": [5, 0.5, 0]})
    data = kiln.op({"op": "gate_interpenetration"})["data"]
    assert data["verdict"] == "pass"
    assert data["findings"] == []
    assert data["pairs"][0]["intersecting_triangles"] == []


# ---------------------------------------------------------------------------
# F20 gate_fixable.
# ---------------------------------------------------------------------------


def test_f20_fixable_plane(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "plane", "name": "Plane"})
    data = kiln.op({"op": "gate_fixable"})["data"]
    fixable = {(f["code"], f["fix_op"]) for f in data["fixable"]}
    assert ("holes", "fill") in fixable
    assert ("collision_missing", "create") in fixable
    create_fix = [f for f in data["fixable"] if f["code"] == "collision_missing"][0]
    assert create_fix["fix_params"]["primitive"] == "box"
    assert create_fix["fix_params"]["name"] == "COL_Plane"
    # Info findings with no fixing op are unfixable, with the reason.
    # #584: plane carries UVs, so no_uvs is no longer unfixable.
    assert {f["code"] for f in data["unfixable"]} == {
        "no_texel_density", "no_normal_map", "no_lods",
    }
    assert all(f["fix_op"] is None and f["reason"] for f in data["unfixable"])
    assert data["counts"]["total"] == len(data["fixable"]) + len(data["unfixable"])


def test_f20_fixable_nonmanifold_maps_to_remesh(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "A",
             "translation": [0, 0.5, 0]})
    kiln.op({"op": "create", "primitive": "cube", "name": "B",
             "translation": [1, 0.5, 1]})
    kiln.op({"op": "join", "target": "A", "other": "B"})
    kiln.op({"op": "weld_distance", "target": "A", "distance": 0.001})
    data = kiln.op({"op": "gate_fixable"})["data"]
    nm = [f for f in data["fixable"] if f["code"] == "nonmanifold_edge"]
    assert len(nm) == 1
    assert nm[0]["fix_op"] == "remesh"


def test_f20_fixable_over_budget_tris_maps_to_decimate(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    data = kiln.op({"op": "gate_fixable", "max_total_tris": 5})["data"]
    over = [f for f in data["fixable"] if f["code"] == "over_budget_tris"]
    assert len(over) == 1
    assert over[0]["fix_op"] == "decimate"
    assert over[0]["fix_params"]["ratio"] == pytest.approx(5 / 12)


def test_f20_fixable_interpenetration_maps_to_translate(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "CubeA"})
    kiln.op({"op": "create", "primitive": "cube", "name": "CubeB"})
    data = kiln.op({"op": "gate_fixable"})["data"]
    inter = [f for f in data["fixable"] if f["code"] == "interpenetration"]
    assert len(inter) == 1
    assert inter[0]["fix_op"] == "translate"
    assert inter[0]["fix_params"]["target"] == "CubeA"
    assert inter[0]["fix_params"]["delta"][0] == pytest.approx(1.01)


# ---------------------------------------------------------------------------
# Read-only, determinism, DSL verbs.
# ---------------------------------------------------------------------------


def test_f_gate_ops_are_read_only(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    kiln.op({"op": "gate_validate"})
    kiln.op({"op": "gate_report"})
    kiln.op({"op": "gate_fixable"})
    # Undo must reach back to the create, not to a gate op.
    kiln.op({"op": "undo"})
    assert "Cube" not in kiln.node_names()


def test_f_gate_determinism(kiln, tmp_path):
    kiln.op({"op": "new"})
    _cube(kiln)
    kiln.op({"op": "uv_box", "target": "Cube"})
    first = kiln.op({"op": "gate_validate"})["data"]
    second = kiln.op({"op": "gate_validate"})["data"]
    assert first == second
    hashes = set()
    for i in range(3):
        path = tmp_path / ("f%d.glb" % i)
        kiln.export(str(path))
        hashes.add(_sha256(path))
    assert len(hashes) == 1


def test_f_dsl_verbs(kiln):
    kiln.op({"op": "new"})
    _cube(kiln)
    assert kiln.command("gate_validate")["ok"] is True
    assert kiln.command("gate_validate Cube")["ok"] is True
    assert kiln.command("gate_budget")["ok"] is True
    assert kiln.command("gate_report")["ok"] is True
    assert kiln.command("gate_preflight unreal")["ok"] is True
    assert kiln.command("gate_import_sim unity")["ok"] is True
    assert kiln.command("gate_perf_predict")["ok"] is True
    assert kiln.command("gate_texture_budget")["ok"] is True
    assert kiln.command("gate_shader_variants")["ok"] is True
    assert kiln.command("gate_lod_chain")["ok"] is True
    assert kiln.command("gate_collision_proxy")["ok"] is True
    assert kiln.command("gate_material_count")["ok"] is True
    assert kiln.command("gate_uv_overlap")["ok"] is True
    assert kiln.command("gate_texel_density")["ok"] is True
    assert kiln.command("gate_normal_strength")["ok"] is True
    assert kiln.command("gate_nonmanifold")["ok"] is True
    assert kiln.command("gate_degenerate")["ok"] is True
    assert kiln.command("gate_scale_consistency")["ok"] is True
    assert kiln.command("gate_naming")["ok"] is True
    assert kiln.command("gate_interpenetration")["ok"] is True
    assert kiln.command("gate_fixable")["ok"] is True
