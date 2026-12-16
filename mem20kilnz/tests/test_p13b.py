"""v3.0 P13 slice 2 — Family B: self-verification (B01-B20).

Family B checks the asset against itself, its brief and its own
history — no vision model, no learned proportions, no ML calibration
anywhere. The rules are written down in engine/src/scene/verify.hpp
and measured from the live scene:

- B02 silhouette is the projected coverage mask rasterised from the
  same camera math as the preview renderer (the preview bakes a
  gradient backdrop + ground grid and carries no alpha channel, so
  the mask cannot come from the render).
- B03 proportions come from a documented reference-ratio table
  (humanoid leg/height 0.48-0.53, torso 0.28-0.34), never a model.
- B09 confidence is a weighted aggregate (silhouette 0.25, topology
  0.30, material 0.25, proportion 0.20), not ML calibration.
- B01 is the only mutating verify op (it applies corrections); B13
  and B17 write files but change nothing in the scene. Every other
  Family B op is read-only: running one must not push an undo step.
- B04's colour half compares channel dominance, not absolute sRGB:
  a render shades its pixels and the preview adds a grey ambient
  wash, so a red cube renders as (227, 113, 99), far from its
  (0.82, 0.18, 0.14) albedo in absolute terms, but stays
  red-dominant on every face.

Ground truth recorded here so a regression has to argue with a number:

- Registry: Family B is 20/20 built; novel built is 36 (16 A + 20 B).
  Op surface is 220 (200 + 20 Family B ops).
- A default unit cube: silhouette score 0.798 (coverage 0.021,
  verdict "weak" — the auto-framed cube is small in frame, the
  check measures framing, not the mesh); a 4 m cube reads 1.0
  ("readable", coverage 0.346). Topology clean, score 1.0.
  Confidence 0.949, weakest check "proportion" (generic basis,
  confidence 0.4). Render class "ok".
- A plane is the open-surface case: 4 boundary edges, not
  watertight, one "holes" defect, repair plan is a single `fill`
  step for the plane.
- Adversarial on a cube: 3 stresses, 1 breaks (decimate_25:
  12 faces to 2, volume drift 1.0).
- B01 on a near-black cube (albedo 0.02): adds a Sun light and
  converges; the score barely moves (0.563 to 0.569) because the
  material, not the light, is the limit — the correction is real
  but the cube stays dark, and the test says so.
- B04 on "a red cube next to a blue sphere" after the plan runs:
  intent 1.0, colour 0.5 (red presence 0.785, blue 0.215 — each
  colour's share of the covered pixels), combined 0.75.
- B20 runs the stored suite: 10/10 on the A09 flow, whether the
  suite was generated before the plan ran or after it. The
  suite-ordering wart is fixed in P13 slice 3 (Family C):
  `intent_to_tests` with no brief reuses the stored plan instead of
  rebuilding it, so a post-plan suite names the plan's meshes
  (Cube/Sphere), not the deduped Cube_2/Sphere_2 a rebuild would
  produce. See test_p13c.py::test_c_wart_suite_after_plan_scores_full.
"""
from __future__ import annotations

import hashlib
import json
import struct
from pathlib import Path

import pytest

from mem20kilnz.errors import OpFailed

FAMILY_B_OPS = (
    "verify_render_critique", "verify_silhouette", "verify_proportion",
    "verify_conform", "verify_multi_view", "verify_topology_health",
    "verify_repair_plan", "verify_adversarial", "verify_confidence",
    "verify_uncertainty", "verify_hallucination_guard", "verify_convergence",
    "verify_contact_sheet", "verify_material_critique", "verify_render_classify",
    "verify_oracle_synth", "verify_evidence", "verify_self_diff",
    "verify_regression_gate", "verify_spec_oracle_run",
)


def _cube(kiln, name: str = "Box", size=None):
    kiln.op({"op": "new"})
    op = {"op": "create", "primitive": "cube", "name": name}
    if size is not None:
        op["size"] = size
    kiln.op(op)


def _compile(kiln, brief: str) -> dict:
    return kiln.op({"op": "intent_compile", "brief": brief})["data"]


def _run_plan(kiln, compiled: dict) -> None:
    kiln.ops(compiled["plan"]["steps"])


def _png_size(path: Path) -> tuple[int, int]:
    """Width/height from a PNG IHDR, no image library needed."""
    raw = path.read_bytes()
    assert raw[:8] == b"\x89PNG\r\n\x1a\n", "not a PNG"
    w, h = struct.unpack_from(">II", raw, 16)
    return w, h


def _node_names(kiln) -> list[str]:
    return [n["name"] for n in json.loads(kiln.op({"op": "describe"})["message"])["nodes"]]


# ---------------------------------------------------------------------------
# Registry and op surface.
# ---------------------------------------------------------------------------


def test_b_registry_counts(kiln):
    status = kiln.op({"op": "p13_status"})["data"]
    assert status["novel"] == {"total": 255, "built": 255}
    assert status["parity"] == {"total": 62, "built": 0}
    assert status["tracked"] == 317
    assert status["built"] == 255
    assert status["families"]["B"] == {"total": 20, "built": 20, "novel": True}
    fam_b = kiln.op({"op": "p13_list", "family": "B"})["data"]
    assert fam_b["count"] == 20
    assert fam_b["built"] == 20
    assert [f["id"] for f in fam_b["features"]] == ["B%02d" % i for i in range(1, 21)]
    assert all(f["status"] == "built" for f in fam_b["features"])
    assert all(f["ops"] for f in fam_b["features"]), "a built feature names its op"
    built = kiln.op({"op": "p13_list", "status": "built"})["data"]
    assert built["count"] == 255
    assert {f["family"] for f in built["features"]} == {"A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L"}


def test_b_op_surface_502(kiln):
    assert kiln.ping()["ops"] == 1311
    names = kiln.op_names()
    for name in FAMILY_B_OPS:
        assert name in names, name


# ---------------------------------------------------------------------------
# B02 silhouette.
# ---------------------------------------------------------------------------


def test_b02_silhouette_cube(kiln):
    _cube(kiln)
    data = kiln.op({"op": "verify_silhouette"})["data"]
    assert data["coverage"] == pytest.approx(0.0211, abs=0.002)
    assert data["components"] == 1
    assert data["holes"] == 0
    assert data["hull_ratio"] == pytest.approx(1.0)
    assert data["score"] == pytest.approx(0.7978, abs=0.002)
    assert data["verdict"] == "weak"


def test_b02_silhouette_big_cube_reads_clean(kiln):
    # The default cube scores "weak" because it is small in frame, not
    # because the mesh is bad: a 4 m cube in the same auto-frame reads
    # 1.0. The check measures framing.
    _cube(kiln, size=[4, 4, 4])
    data = kiln.op({"op": "verify_silhouette"})["data"]
    assert data["coverage"] == pytest.approx(0.346, abs=0.01)
    assert data["score"] == pytest.approx(1.0)
    assert data["verdict"] == "readable"


def test_b02_silhouette_needs_geometry(kiln):
    kiln.op({"op": "new"})
    with pytest.raises(OpFailed, match="no mesh geometry"):
        kiln.op({"op": "verify_silhouette"})


# ---------------------------------------------------------------------------
# B01 render critique (the only mutating verify op).
# ---------------------------------------------------------------------------


def test_b01_critique_adds_sun_to_dark_scene(kiln):
    _cube(kiln)
    kiln.op({"op": "set_material", "name": "Box", "albedo": [0.02, 0.02, 0.02]})
    data = kiln.op({"op": "verify_render_critique"})["data"]
    assert data["corrections"] == ["added a Sun light (there was none)"]
    assert data["converged"] is True
    assert data["rounds"][0]["mean_luminance"] == pytest.approx(0.131, abs=0.005)
    # The correction is real but the cube stays dark: the material, not
    # the light, is the limit. The score barely moves and the test says
    # so instead of claiming a fix that did not happen.
    assert data["score"] == pytest.approx(0.569, abs=0.005)
    assert data["rounds"][0]["score"] == pytest.approx(0.563, abs=0.005)
    assert "Sun" in _node_names(kiln)


def test_b01_critique_rejects_bad_rounds(kiln):
    _cube(kiln)
    with pytest.raises(OpFailed, match="max_rounds must be 1..12"):
        kiln.op({"op": "verify_render_critique", "max_rounds": 0})


# ---------------------------------------------------------------------------
# B03 proportion.
# ---------------------------------------------------------------------------


def test_b03_proportion_generic_cube(kiln):
    _cube(kiln)
    data = kiln.op({"op": "verify_proportion"})["data"]
    assert data["basis"] == "generic"
    assert data["score"] == pytest.approx(1.0)
    assert [c["name"] for c in data["checks"]] == ["aspect"]


def test_b03_proportion_rig_basis(kiln):
    _cube(kiln)
    # Bone heights are read from world matrices (bone translations
    # are parent-local). Foot at 0, hips at 0.9, chest at 1.46, head
    # at 1.8: leg/height 0.5, torso/height 0.311 — both inside the
    # reference table.
    for name, y in [("Foot.L", 0.0), ("Hips", 0.9), ("Chest", 1.46), ("Head", 1.8)]:
        kiln.op({"op": "create", "primitive": "bone", "name": name,
                 "translation": [0, y, 0]})
    data = kiln.op({"op": "verify_proportion"})["data"]
    assert data["basis"] == "rig"
    assert data["score"] == pytest.approx(1.0)
    by_name = {c["name"]: c for c in data["checks"]}
    assert by_name["leg_ratio"]["score"] == pytest.approx(1.0)
    assert "0.500000" in by_name["leg_ratio"]["reason"]
    assert by_name["torso_ratio"]["score"] == pytest.approx(1.0)


def test_b03_proportion_brief_basis(kiln):
    kiln.op({"op": "new"})
    compiled = _compile(kiln, "a red cube 2m wide")
    _run_plan(kiln, compiled)
    data = kiln.op({"op": "verify_proportion"})["data"]
    assert data["basis"] == "brief"
    assert data["score"] == pytest.approx(1.0)
    assert data["checks"][0]["name"] == "proportion:Cube"


# ---------------------------------------------------------------------------
# B04 conformance (render + intent).
# ---------------------------------------------------------------------------


def test_b04_conform_red_cube_blue_sphere(kiln):
    kiln.op({"op": "new"})
    compiled = _compile(kiln, "a red cube next to a blue sphere")
    _run_plan(kiln, compiled)
    data = kiln.op({"op": "verify_conform"})["data"]
    assert data["intent_score"] == pytest.approx(1.0)
    assert len(data["checks"]) == 10
    assert all(c["score"] == pytest.approx(1.0) for c in data["checks"])
    # Colour is channel dominance, not absolute sRGB: red is present
    # in most covered pixels, blue in about a fifth (the sphere is
    # smaller in frame). The combined score is the honest mean.
    # (Matched by dominant channel: the stored expected triples are
    # float32-rounded, so exact tuple lookup would be a lie.)
    red = next(c for c in data["colours"] if c["expected"][0] > 0.8)
    blue = next(c for c in data["colours"] if c["expected"][2] > 0.8)
    assert red["presence"] == pytest.approx(0.785, abs=0.05)
    assert blue["presence"] == pytest.approx(0.215, abs=0.05)
    assert data["colour_score"] == pytest.approx(0.5, abs=0.05)
    assert data["score"] == pytest.approx(0.75, abs=0.05)


def test_b04_conform_needs_brief(kiln):
    _cube(kiln)
    with pytest.raises(OpFailed, match="no stored brief"):
        kiln.op({"op": "verify_conform"})


# ---------------------------------------------------------------------------
# B05 multi-view.
# ---------------------------------------------------------------------------


def test_b05_multi_view_cube(kiln):
    _cube(kiln)
    data = kiln.op({"op": "verify_multi_view"})["data"]
    assert [v["view"] for v in data["views"]] == [
        "front", "side", "three_quarter", "top"]
    assert all(0 <= v["score"] <= 1 for v in data["views"])
    assert data["worst_view"] == "top"
    assert data["worst_score"] == pytest.approx(0.5, abs=0.02)


# ---------------------------------------------------------------------------
# B06 topology health, B07 repair plan.
# ---------------------------------------------------------------------------


def test_b06_topology_cube_clean(kiln):
    _cube(kiln)
    data = kiln.op({"op": "verify_topology_health"})["data"]
    assert data["verdict"] == "clean"
    assert data["score"] == pytest.approx(1.0)
    assert data["defects"] == []
    mesh = data["meshes"][0]
    assert mesh["name"] == "Cube"
    assert mesh["faces"] == 12
    assert mesh["watertight"] is True
    assert mesh["boundary_edges"] == 0


def test_b06_b07_plane_open_surface(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "plane", "name": "Floor"})
    topo = kiln.op({"op": "verify_topology_health"})["data"]
    assert topo["verdict"] == "defects"
    assert topo["meshes"][0]["watertight"] is False
    assert topo["meshes"][0]["boundary_edges"] == 4
    assert topo["defects"][0]["defect"] == "holes"
    plan = kiln.op({"op": "verify_repair_plan"})["data"]
    assert len(plan["steps"]) == 1
    assert plan["steps"][0]["op"] == "fill"
    assert plan["steps"][0]["params"] == {"target": "Plane"}
    assert plan["unfixable"] == []


def test_b07_repair_plan_cube_is_empty(kiln):
    _cube(kiln)
    data = kiln.op({"op": "verify_repair_plan"})["data"]
    assert data["steps"] == []
    assert data["unfixable"] == []


# ---------------------------------------------------------------------------
# B08 adversarial.
# ---------------------------------------------------------------------------


def test_b08_adversarial_cube(kiln):
    _cube(kiln)
    data = kiln.op({"op": "verify_adversarial"})["data"]
    assert [s["stress"] for s in data["stresses"]] == [
        "decimate_25", "displace_0.2", "scale_0.01"]
    assert data["broke"] == 1
    decimate = data["stresses"][0]
    assert decimate["broke"] is True
    assert decimate["faces_after"] == 2
    assert decimate["volume_drift"] == pytest.approx(1.0)
    assert all(s["broke"] is False for s in data["stresses"][1:])


# ---------------------------------------------------------------------------
# B09 confidence, B10 uncertainty.
# ---------------------------------------------------------------------------


def test_b09_b10_confidence_cube(kiln):
    _cube(kiln)
    conf = kiln.op({"op": "verify_confidence"})["data"]
    assert conf["confidence"] == pytest.approx(0.9494, abs=0.002)
    by_name = {c["name"]: c for c in conf["checks"]}
    assert by_name["silhouette"]["weight"] == pytest.approx(0.25)
    assert by_name["topology"]["weight"] == pytest.approx(0.30)
    assert by_name["material"]["weight"] == pytest.approx(0.25)
    assert by_name["proportion"]["weight"] == pytest.approx(0.20)
    assert by_name["proportion"]["confidence"] == pytest.approx(0.4)
    unc = kiln.op({"op": "verify_uncertainty"})["data"]
    assert unc["confidence"] == conf["confidence"]
    assert unc["weakest"] == "proportion"
    assert unc["weakest_confidence"] == pytest.approx(0.4)


# ---------------------------------------------------------------------------
# B11 hallucination guard, B12 convergence.
# ---------------------------------------------------------------------------


def test_b11_hallucination_guard(kiln):
    _cube(kiln)
    data = kiln.op({"op": "verify_hallucination_guard", "claimed": [
        {"op": "create", "name": "Box"}, {"op": "subsurf"}]})["data"]
    assert data["claimed"] == 2
    assert [a["op"] for a in data["applied"]] == ["create"]
    assert [h["op"] for h in data["hallucinated"]] == ["subsurf"]
    assert data["failed"] == []


def test_b11_hallucination_guard_needs_claimed(kiln):
    _cube(kiln)
    with pytest.raises(OpFailed, match="needs 'claimed'"):
        kiln.op({"op": "verify_hallucination_guard"})


def test_b12_convergence_stop_and_continue(kiln):
    _cube(kiln)
    stop = kiln.op({"op": "verify_convergence",
                    "scores": [0.5, 0.7, 0.71]})["data"]
    assert stop["decision"] == "stop"
    assert stop["last_improvement"] == pytest.approx(0.01)
    go = kiln.op({"op": "verify_convergence",
                  "scores": [0.5, 0.7, 0.9]})["data"]
    assert go["decision"] == "continue"
    assert go["last_improvement"] == pytest.approx(0.2)


def test_b12_convergence_needs_a_series(kiln):
    _cube(kiln)
    with pytest.raises(OpFailed, match="at least two measured"):
        kiln.op({"op": "verify_convergence", "scores": [0.5]})


# ---------------------------------------------------------------------------
# B13 contact sheet, B14 material critique, B15 render classify.
# ---------------------------------------------------------------------------


def test_b13_contact_sheet(kiln, tmp_path):
    _cube(kiln)
    path = tmp_path / "sheet.png"
    data = kiln.op({"op": "verify_contact_sheet", "path": str(path)})["data"]
    assert data["views"] == ["front", "side", "three_quarter", "top"]
    assert path.exists()
    assert _png_size(path) == (320, 180)


def test_b14_material_critique_cube(kiln):
    _cube(kiln)
    data = kiln.op({"op": "verify_material_critique"})["data"]
    assert data["score"] == pytest.approx(1.0)
    assert data["materials"][0]["issues"] == []


def test_b14_material_critique_dark_albedo(kiln):
    _cube(kiln)
    kiln.op({"op": "set_material", "name": "Box", "albedo": [0.02, 0.02, 0.02]})
    data = kiln.op({"op": "verify_material_critique"})["data"]
    assert data["score"] == pytest.approx(0.75)
    assert data["materials"][0]["issues"] == [
        "albedo near black (luminance 0.020000): renders as a hole"]


def test_b15_render_classify_cube(kiln):
    _cube(kiln)
    data = kiln.op({"op": "verify_render_classify"})["data"]
    assert data["class"] == "ok"
    assert data["mean_luminance"] == pytest.approx(0.676, abs=0.01)
    assert data["covered_pixels"] == 304


def test_b15_render_classify_needs_geometry(kiln):
    kiln.op({"op": "new"})
    with pytest.raises(OpFailed, match="no mesh geometry"):
        kiln.op({"op": "verify_render_classify"})


# ---------------------------------------------------------------------------
# B16 oracle synth, B20 spec oracle run.
# ---------------------------------------------------------------------------


def test_b16_oracle_synth_chair(kiln):
    _cube(kiln)
    data = kiln.op({"op": "verify_oracle_synth", "type": "chair"})["data"]
    oracle = data["oracle"]
    assert oracle["type"] == "chair"
    assert len(oracle["checks"]) == 6
    kinds = [c["kind"] for c in oracle["checks"]]
    assert kinds.count("exists") == 3
    assert kinds.count("count") == 1
    assert kinds.count("size") == 2
    count = [c for c in oracle["checks"] if c["kind"] == "count"][0]
    assert count["target"] == "Leg"
    assert count["expected"] == 4


def test_b16_oracle_synth_unknown_type(kiln):
    _cube(kiln)
    with pytest.raises(OpFailed, match="unknown type 'starship'"):
        kiln.op({"op": "verify_oracle_synth", "type": "starship"})


def test_b20_spec_oracle_run_stored_suite(kiln):
    # The A09 flow: the suite is generated BEFORE the plan runs, so
    # its targets are the plan's names (Sphere, Cube). A suite
    # generated AFTER the plan runs scores 10/10 too since the
    # slice-3 wart fix (intent_to_tests reuses the stored plan);
    # see test_p13c.py::test_c_wart_suite_after_plan_scores_full.
    kiln.op({"op": "new"})
    compiled = _compile(kiln, "a red cube next to a blue sphere")
    kiln.op({"op": "intent_to_tests"})
    _run_plan(kiln, compiled)
    data = kiln.op({"op": "verify_spec_oracle_run"})["data"]
    assert data["passed"] == 10
    assert data["total"] == 10
    assert data["overall"] == pytest.approx(1.0)


def test_b20_spec_oracle_run_inline_suite(kiln):
    _cube(kiln)
    data = kiln.op({"op": "verify_spec_oracle_run", "suite": {"checks": [
        {"kind": "exists", "target": "Box", "shape": "cube"},
        {"kind": "exists", "target": "Missing", "shape": "cube"},
    ]}})["data"]
    assert data["passed"] == 1
    assert data["total"] == 2
    assert data["overall"] == pytest.approx(0.5)


def test_b20_spec_oracle_run_needs_suite(kiln):
    _cube(kiln)
    with pytest.raises(OpFailed, match="no stored suite"):
        kiln.op({"op": "verify_spec_oracle_run"})


# ---------------------------------------------------------------------------
# B17 evidence, B18 self-diff, B19 regression gate.
# ---------------------------------------------------------------------------


def test_b17_evidence_bundle(kiln, tmp_path):
    _cube(kiln)
    bundle = tmp_path / "evidence"
    data = kiln.op({"op": "verify_evidence", "dir": str(bundle)})["data"]
    assert data["meshes"] == 1
    assert data["journal_entries"] >= 1
    assert (bundle / "preview.png").exists()
    assert (bundle / "contact_sheet.png").exists()
    manifest = json.loads((bundle / "manifest.json").read_text())
    assert manifest["version"] == 1
    assert len(manifest["meshes"]) == 1
    assert manifest["meshes"][0]["name"] == "Cube"
    assert manifest["meshes"][0]["watertight"] is True
    assert manifest["topology"]["defects"] == []
    assert manifest["journal"][0]["op"] == "new"


def _evidence_manifest(kiln, tmp_path) -> Path:
    _cube(kiln)
    bundle = tmp_path / "evidence"
    kiln.op({"op": "verify_evidence", "dir": str(bundle)})
    return bundle / "manifest.json"


def test_b18_self_diff_same_then_changed(kiln, tmp_path):
    manifest = _evidence_manifest(kiln, tmp_path)
    same = kiln.op({"op": "verify_self_diff", "baseline": str(manifest)})["data"]
    assert same["changed"] == 0
    assert same["added"] == 0
    assert same["removed"] == 0
    assert same["meshes"][0]["status"] == "same"
    assert same["meshes"][0]["hash_match"] is True
    # Node scale is a transform, not geometry: it changes nothing
    # here. Real geometry change is a decimate.
    kiln.op({"op": "decimate", "name": "Box", "ratio": 0.5})
    diff = kiln.op({"op": "verify_self_diff", "baseline": str(manifest)})["data"]
    assert diff["changed"] == 1
    mesh = diff["meshes"][0]
    assert mesh["status"] == "changed"
    assert mesh["hash_match"] is False
    assert mesh["faces"] == 6
    assert mesh["faces_before"] == 12
    # #584: cube UVs change QEM collapse choice; measured drift 0.67-0.69.
    assert mesh["volume_drift"] == pytest.approx(0.68, abs=0.03)


def test_b18_self_diff_needs_baseline(kiln):
    _cube(kiln)
    with pytest.raises(OpFailed, match="needs 'baseline'"):
        kiln.op({"op": "verify_self_diff"})


def test_b19_regression_gate_pass_then_fail(kiln, tmp_path):
    manifest = _evidence_manifest(kiln, tmp_path)
    ok = kiln.op({"op": "verify_regression_gate",
                  "baseline": str(manifest)})["data"]
    assert ok["regressions"] == []
    kiln.op({"op": "decimate", "name": "Box", "ratio": 0.5})
    with pytest.raises(OpFailed, match="2 regression"):
        kiln.op({"op": "verify_regression_gate", "baseline": str(manifest)})
    # Loosening both tolerances past the measured drift lets the same
    # change through: the gate is a measurement, not a veto.
    loose = kiln.op({"op": "verify_regression_gate", "baseline": str(manifest),
                     "volume_tolerance": 1.0, "faces_tolerance": 1.0})["data"]
    assert loose["regressions"] == []


# ---------------------------------------------------------------------------
# Read-only split: verify ops must not push undo, except B01.
# ---------------------------------------------------------------------------


def test_b_readonly_ops_do_not_push_undo(kiln):
    _cube(kiln)
    for op in ["verify_silhouette", "verify_proportion", "verify_topology_health",
               "verify_confidence", "verify_render_classify", "verify_multi_view"]:
        assert kiln.op({"op": op})["ok"] is True
    kiln.op({"op": "undo"})
    assert _node_names(kiln) == []


def test_b01_critique_does_push_undo(kiln):
    _cube(kiln)
    kiln.op({"op": "set_material", "name": "Box", "albedo": [0.02, 0.02, 0.02]})
    assert kiln.op({"op": "verify_render_critique"})["ok"] is True
    assert "Sun" in _node_names(kiln)
    kiln.op({"op": "undo"})
    assert "Sun" not in _node_names(kiln)
    assert "Box" in _node_names(kiln)


# ---------------------------------------------------------------------------
# DSL verbs.
# ---------------------------------------------------------------------------


def test_b_dsl_verbs(kiln, tmp_path):
    _cube(kiln)
    assert kiln.command("verify_silhouette")["ok"] is True
    assert kiln.command("verify_proportion")["ok"] is True
    assert kiln.command("verify_topology_health")["ok"] is True
    assert kiln.command("verify_confidence")["ok"] is True
    assert kiln.command("verify_convergence 0.5 0.7 0.71")["ok"] is True
    assert kiln.command("verify_oracle_synth chair")["ok"] is True
    sheet = tmp_path / "sheet.png"
    assert kiln.command(f"verify_contact_sheet {sheet}")["ok"] is True
    assert sheet.exists()
    bundle = tmp_path / "evidence"
    assert kiln.command(f"verify_evidence {bundle}")["ok"] is True
    assert (bundle / "manifest.json").exists()
    assert kiln.command(f"verify_self_diff {bundle / 'manifest.json'}")["ok"] is True
    assert kiln.command(f"verify_regression_gate {bundle / 'manifest.json'}")["ok"] is True
    assert kiln.command("verify_hallucination_guard create color")["ok"] is True
    # A failing verb raises through command(), it does not return ok False.
    with pytest.raises(OpFailed, match="no stored suite"):
        kiln.command("verify_spec_oracle_run")


# ---------------------------------------------------------------------------
# Determinism.
# ---------------------------------------------------------------------------


def test_b_determinism_three_exports_byte_identical(kiln, tmp_path):
    _cube(kiln)
    # Read-only verify ops must not change what gets exported.
    kiln.op({"op": "verify_silhouette"})
    kiln.op({"op": "verify_confidence"})
    kiln.op({"op": "verify_topology_health"})
    hashes = []
    for i in range(3):
        path = tmp_path / f"cube_{i}.glb"
        kiln.export(str(path))
        hashes.append(hashlib.sha256(path.read_bytes()).hexdigest())
    assert len(set(hashes)) == 1, hashes


def test_b_determinism_verify_twice_identical(kiln):
    _cube(kiln)
    first = kiln.op({"op": "verify_silhouette"})["data"]
    second = kiln.op({"op": "verify_silhouette"})["data"]
    assert first == second
    first = kiln.op({"op": "verify_confidence"})["data"]
    second = kiln.op({"op": "verify_confidence"})["data"]
    assert first == second
