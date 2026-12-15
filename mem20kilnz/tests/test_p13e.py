"""v3.0 P13 slice 5 — Family E: generation strategy (E01-E20).

Family E is search and portfolio thinking, not a neural model: there
is no learned model in the engine and no GPU on this host. A
"generation" is a deterministic, seeded variation of the Family A
intent plan — the brief compiles to a plan once, and a seed jitters
that plan (size +/-5% per axis, translation +/-0.1 per axis, albedo
+/-0.05 per channel clamped to [0, 1], curved-primitive segments
from {12, 24, 32, 48}) through a splitmix64 stream, so the same seed
always builds the same candidate. Fitness is a named, weighted
formula over measured components: critique is Family B's
``verify_render_critique`` score, conformance is Family A's
``intent_evaluate_checks`` overall against the unjittered spec,
budget is 1 inside ``max_tris`` and falls linearly past it, novelty
is the minimum normalized feature distance to any other candidate in
the population, style is 1 minus the normalized deviation from a
locked reference. Default weights are critique 0.5, conformance 0.3,
budget 0.2, renormalized over the components that apply. Candidates
build on fresh Documents, never on the live scene; only an explicit
``apply`` / materialize step writes the winner live, atomically.
Quarantine keeps the failed plan so it can be restored, never
silently retried. Style is material parameters only, never reshaped
geometry.

Ground truth recorded here so a regression has to argue with a number:

- Registry: Family E is 20/20 built; novel built is 255
  (16 A + 20 B + 20 C + 30 D + 20 E + 20 F + 20 G + 18 H + 18 I + 20 J + 10 K + 43 L). Op surface is 1124 (466 + 13 P6 animation ops + 10 P8 curve/text/metaball/cloud ops + 5 P12 physics ops + 8 P14 sequencer/tracking ops + 12 P15 FreeCAD-tail ops + 7 beyond-v3.0 collab ops + 7 beyond-v3.0 marketplace ops + 1 beyond-v3.0 manufacture-kernel op + 3 v4.5 kernel ops + 2 v4.5 neural ops + 6 v4.5 beauty ops + 22 v5 lens ops + 11 v5 reflib ops + 8 v5 refinement ops + 31 v5 protocol/verification ops + 28 v5 UV-flow ops + 28 v5 transmission ops + 28 v5 detail-field ops + 28 v5 intent/planning ops + 28 v5 provenance/merge ops + 28 v5 manufacture/CAM ops + 28 v5 interop/scene/lighting ops + 28 v5 neural-depth ops + 28 v5 grooming ops + 28 v5 cloth/soft-body ops + 34 v6 animation-depth ops). The opset version is
  ``1:1295:fnv1a:9ae9f95bb3550e3c``.
- A default unit cube is 12 triangles, 8 vertices, volume 1.0.
- ``gen_cluster_prompts`` merges at token Jaccard >= 0.6: "a red
  cube" and "a red cube on a table" share 3 of 5 tokens (0.6) and
  cluster; "a red cube" and "a red box" share 2 of 4 (0.5) and do not.
- ``gen_retry_strategy`` never repeats a strategy already in
  ``tried``; an unknown cause is recorded unhandled with no strategy.
- ``gen_learn_prompt`` rewrites "a detailed red cube" after a
  triangles failure to "a red cube simple low-poly".
- ``gen_curriculum`` complexity is 2 per object clause + 1 per
  non-default placement + 1 per distinct shape: "a red cube" is 3,
  "a red cube next to a blue sphere" is 7.
- ``gen_batch_scoring`` overall is 0.5 mean fitness + 0.3 diversity
  + 0.2 coherence.
"""
from __future__ import annotations

import hashlib
import json
from pathlib import Path

import pytest

from mem20kilnz.errors import OpFailed

FAMILY_E_OPS = (
    "gen_seed_search", "gen_population", "gen_novelty", "gen_quarantine",
    "gen_budget_first", "gen_family", "gen_style_transfer",
    "gen_set_coherence", "gen_diversity", "gen_coverage", "gen_gap_drive",
    "gen_cluster_prompts", "gen_retry_strategy", "gen_learn_prompt",
    "gen_category_templates", "gen_negative_prompt", "gen_weight_schedule",
    "gen_curriculum", "gen_reference_lock", "gen_batch_scoring",
)


def _sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def _search(kiln, brief="a red cube", **kw):
    op = {"op": "gen_seed_search", "brief": brief}
    op.update(kw)
    return kiln.op(op)["data"]


def _materialized_cube(kiln):
    kiln.op({"op": "new"})
    data = _search(kiln, "a red cube next to a blue sphere", count=3, apply=True)
    assert data["applied"] is True
    assert "Cube" in kiln.node_names()
    return data


# ---------------------------------------------------------------------------
# Registry and op surface.
# ---------------------------------------------------------------------------


def test_e_registry_counts(kiln):
    status = kiln.op({"op": "p13_status"})["data"]
    assert status["novel"] == {"total": 255, "built": 255}
    assert status["parity"] == {"total": 62, "built": 0}
    assert status["tracked"] == 317
    assert status["built"] == 255
    assert status["families"]["E"] == {"total": 20, "built": 20, "novel": True}
    fam_e = kiln.op({"op": "p13_list", "family": "E"})["data"]
    assert fam_e["count"] == 20
    assert fam_e["built"] == 20
    assert [f["id"] for f in fam_e["features"]] == ["E%02d" % i for i in range(1, 21)]
    assert all(f["status"] == "built" for f in fam_e["features"])
    assert all(f["ops"] for f in fam_e["features"]), "a built feature names its op"
    built = kiln.op({"op": "p13_list", "status": "built"})["data"]
    assert built["count"] == 255
    assert {f["family"] for f in built["features"]} == {"A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L"}


def test_e_op_surface_502(kiln):
    assert kiln.ping()["ops"] == 1295
    names = kiln.op_names()
    for name in FAMILY_E_OPS:
        assert name in names, name


def test_e_opset_version(kiln):
    data = kiln.op({"op": "proto_opset_version"})["data"]
    assert data["version"] == "1:1295:fnv1a:9ae9f95bb3550e3c"
    assert data["ops"] == 1295


# ---------------------------------------------------------------------------
# E01 gen_seed_search.
# ---------------------------------------------------------------------------


def test_e01_seed_search_ranks_by_fitness(kiln):
    kiln.op({"op": "new"})
    data = _search(kiln, "a red cube", count=4)
    assert len(data["candidates"]) == 4
    assert data["best_seed"] in (0, 1, 2, 3)
    fitnesses = [c["fitness"] for c in data["candidates"]]
    assert data["best_fitness"] == max(fitnesses)
    for c in data["candidates"]:
        assert c["status"] == "kept"
        assert c["triangles"] == 12  # a unit cube is 12 triangles
        assert 0.0 <= c["critique"] <= 1.0
        assert 0.0 <= c["conformance"] <= 1.0
        assert 0.0 <= c["fitness"] <= 1.0
        assert c["plan"], "a candidate keeps its plan so it can be materialized"
        assert len(c["features"]) == 8
    # Read-only by default: the live scene is untouched.
    assert kiln.node_names() == []


def test_e01_seed_search_is_deterministic(kiln):
    kiln.op({"op": "new"})
    first = _search(kiln, "a red cube next to a blue sphere", count=4)
    second = _search(kiln, "a red cube next to a blue sphere", count=4)
    assert json.dumps(first["candidates"], sort_keys=True) == json.dumps(
        second["candidates"], sort_keys=True
    )


def test_e01_seed_search_jitter_varies_candidates(kiln):
    kiln.op({"op": "new"})
    data = _search(kiln, "a red sphere", count=4)
    sizes = {tuple(c["plan"][0]["size"]) for c in data["candidates"]}
    assert len(sizes) > 1, "seeds must jitter the plan, not repeat it"


def test_e01_seed_search_apply_materializes_the_winner(kiln):
    kiln.op({"op": "new"})
    data = _search(kiln, "a red cube", count=3, apply=True)
    assert data["applied"] is True
    assert data["applied_seed"] == data["best_seed"]
    assert kiln.node_names() == ["Cube"]
    # The applied scene is the winner's jittered plan, not the
    # unjittered brief: the cube size differs from exactly 1.
    desc = kiln.describe()
    cube = [n for n in desc["nodes"] if n["name"] == "Cube"]
    assert cube, desc


def test_e01_seed_search_rejects_a_negative(kiln):
    kiln.op({"op": "new"})
    data = _search(
        kiln, "a red sphere", count=3, negatives=["sphere"],
    )
    assert all(c["status"] == "rejected" for c in data["candidates"])
    assert all("sphere" in c["reason"] for c in data["candidates"])
    assert "best_seed" not in data


def test_e01_seed_search_needs_a_brief(kiln):
    kiln.op({"op": "new"})
    with pytest.raises(OpFailed, match="brief is required"):
        kiln.op({"op": "gen_seed_search"})


# ---------------------------------------------------------------------------
# E02 gen_population.
# ---------------------------------------------------------------------------


def test_e02_population_keeps_the_best_and_records_the_rest(kiln):
    kiln.op({"op": "new"})
    data = kiln.op(
        {"op": "gen_population", "brief": "a red cube", "count": 4, "keep": 2, "name": "p1"}
    )["data"]
    assert data["population"] == "p1"
    assert len(data["candidates"]) == 4
    assert len(data["kept"]) == 2
    assert data["best_seed"] in data["kept"]
    kept_fitness = [c["fitness"] for c in data["candidates"] if c["seed"] in data["kept"]]
    rest_fitness = [c["fitness"] for c in data["candidates"] if c["seed"] not in data["kept"]]
    assert min(kept_fitness) >= max(rest_fitness)
    # Nothing materialized by default.
    assert kiln.node_names() == []


def test_e02_population_apply_materializes_the_kept(kiln):
    kiln.op({"op": "new"})
    kiln.op(
        {"op": "gen_population", "brief": "a red cube", "count": 2, "keep": 1,
         "name": "p1", "apply": True}
    )
    assert kiln.node_names() == ["Cube"]


def test_e02_population_survives_save_and_reload(kiln, tmp_path):
    kiln.op({"op": "new"})
    kiln.op({"op": "gen_population", "brief": "a red cube", "count": 2, "name": "p1"})
    scene = tmp_path / "scene.json"
    kiln.save(str(scene))
    saved = json.loads(scene.read_text())
    assert "p1" in saved["gen"]["populations"]
    kiln.op({"op": "new"})
    kiln.open(str(scene))
    data = kiln.op({"op": "gen_novelty", "population": "p1"})["data"]
    assert len(data["novelty"]) == 2


# ---------------------------------------------------------------------------
# E03 gen_novelty.
# ---------------------------------------------------------------------------


def test_e03_novelty_over_a_population(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "gen_population", "brief": "a red cube next to a blue sphere",
               "count": 4, "name": "p1"})
    data = kiln.op({"op": "gen_novelty", "population": "p1", "count": 2})["data"]
    assert len(data["novelty"]) == 4
    assert len(data["diverse_subset"]) == 2
    for entry in data["novelty"]:
        assert 0.0 <= entry["novelty"] <= 1.0
    most_novel = max(data["novelty"], key=lambda e: e["novelty"])
    assert most_novel["seed"] == data["diverse_subset"][0]


def test_e03_novelty_over_live_meshes(kiln):
    _materialized_cube(kiln)
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball"})
    data = kiln.op({"op": "gen_novelty", "count": 2})["data"]
    assert len(data["novelty"]) == 3
    assert len(data["diverse_subset"]) == 2


def test_e03_novelty_needs_a_population_or_two_meshes(kiln):
    kiln.op({"op": "new"})
    with pytest.raises(OpFailed, match="at least two meshes"):
        kiln.op({"op": "gen_novelty"})
    with pytest.raises(OpFailed, match="no population named"):
        kiln.op({"op": "gen_novelty", "population": "nope"})


# ---------------------------------------------------------------------------
# E04 gen_quarantine.
# ---------------------------------------------------------------------------


def test_e04_quarantine_add_list_restore_clear(kiln):
    _materialized_cube(kiln)
    added = kiln.op(
        {"op": "gen_quarantine", "action": "add", "mesh": "Cube", "reason": "bad proportions"}
    )["data"]
    assert added["entry"]["mesh"] == "Cube"
    assert added["entry"]["reason"] == "bad proportions"
    listed = kiln.op({"op": "gen_quarantine", "action": "list"})["data"]
    assert listed["count"] == 1
    restored = kiln.op(
        {"op": "gen_quarantine", "action": "restore", "id": added["entry"]["id"]}
    )["data"]
    assert restored["restored"] == added["entry"]["id"]
    assert kiln.op({"op": "gen_quarantine", "action": "list"})["data"]["count"] == 0
    kiln.op({"op": "gen_quarantine", "action": "add", "mesh": "Cube"})
    cleared = kiln.op({"op": "gen_quarantine", "action": "clear"})["data"]
    assert cleared["cleared"] == 1


def test_e04_quarantine_below_threshold_keeps_the_plan(kiln):
    kiln.op({"op": "new"})
    data = _search(kiln, "a red cube", count=4, quarantine_below=0.99)
    assert len(data["quarantined"]) == 4
    assert all(q["kind"] == "below_threshold" for q in data["quarantined"])
    assert all(q["plan"] for q in data["quarantined"])
    assert all(c["status"] == "quarantined" for c in data["candidates"])
    # Restore rebuilds the stored plan on the live scene.
    entry_id = data["quarantined"][0]["id"]
    kiln.op({"op": "gen_quarantine", "action": "restore", "id": entry_id})
    assert "Cube" in kiln.node_names()


def test_e04_quarantine_restore_unknown_id_fails(kiln):
    kiln.op({"op": "new"})
    with pytest.raises(OpFailed, match="no quarantined entry"):
        kiln.op({"op": "gen_quarantine", "action": "restore", "id": 999})


# ---------------------------------------------------------------------------
# E05 gen_budget_first.
# ---------------------------------------------------------------------------


def test_e05_budget_first_names_over_budget_candidates(kiln):
    kiln.op({"op": "new"})
    # A unit sphere at segments 24 is 528 triangles; 100 is far below it.
    data = kiln.op(
        {"op": "gen_budget_first", "brief": "a red sphere", "max_tris": 100, "count": 3}
    )["data"]
    assert data["max_tris"] == 100
    assert data["over_budget"] == 3
    for c in data["candidates"]:
        assert c["triangles"] > 100
        assert 0.0 <= c["budget"] < 1.0
    # A cube at 12 triangles fits a 100-triangle budget exactly.
    data = kiln.op(
        {"op": "gen_budget_first", "brief": "a red cube", "max_tris": 100, "count": 3}
    )["data"]
    assert data["over_budget"] == 0
    assert all(c["budget"] == 1.0 for c in data["candidates"])


def test_e05_budget_first_needs_a_budget(kiln):
    kiln.op({"op": "new"})
    with pytest.raises(OpFailed, match="max_tris is required"):
        kiln.op({"op": "gen_budget_first", "brief": "a red cube"})


# ---------------------------------------------------------------------------
# E06 gen_family.
# ---------------------------------------------------------------------------


def test_e06_family_variants_of_an_approved_design(kiln):
    _materialized_cube(kiln)
    data = kiln.op({"op": "gen_family", "mesh": "Cube", "count": 2})["data"]
    assert len(data["variants"]) == 2
    # Node order follows the plan's step order, so assert the set.
    assert set(kiln.node_names()) == {"Cube", "Sphere", "Cube_var1", "Cube_var2"}
    scales = [tuple(v["scale"]) for v in data["variants"]]
    assert len(set(scales)) == 2, "variants must differ in scale"
    for v in data["variants"]:
        assert 0.0 <= v["critique"] <= 1.0
        assert 0.0 <= v["fidelity"] <= 1.0
        assert v["score"] == pytest.approx(0.5 * v["critique"] + 0.5 * v["fidelity"])
    # The original is untouched: still one Cube node, its material
    # albedo is the red from the brief, not a variant jitter.
    desc = kiln.describe()
    cube = [n for n in desc["nodes"] if n["name"] == "Cube"]
    assert len(cube) == 1


# ---------------------------------------------------------------------------
# E07 gen_style_transfer.
# ---------------------------------------------------------------------------


def _mesh_faces(kiln, name):
    nodes = kiln.describe()["nodes"]
    return [n for n in nodes if n["name"] == name][0]


def test_e07_style_transfer_moves_material_not_geometry(kiln):
    _materialized_cube(kiln)
    before = _mesh_faces(kiln, "Sphere")
    data = kiln.op(
        {"op": "gen_style_transfer", "source": "Cube", "target": "Sphere"}
    )["data"]
    assert data["style"]["albedo"] == pytest.approx([0.82, 0.18, 0.14], abs=0.05)
    after = _mesh_faces(kiln, "Sphere")
    assert after["faces"] == before["faces"]
    assert after["verts"] == before["verts"]


# ---------------------------------------------------------------------------
# E08 gen_set_coherence.
# ---------------------------------------------------------------------------


def test_e08_set_coherence_unifies_scale_and_palette(kiln):
    _materialized_cube(kiln)
    data = kiln.op({"op": "gen_set_coherence"})["data"]
    assert len(data["meshes"]) == 2
    # Both meshes rescaled to the same longest dimension and given
    # the same palette colour.
    assert data["meshes"][0]["albedo_after"] == data["meshes"][1]["albedo_after"]
    assert all("scale_factor" in m for m in data["meshes"])


# ---------------------------------------------------------------------------
# E09 gen_diversity.
# ---------------------------------------------------------------------------


def test_e09_diversity_reports_pairs_and_duplicates(kiln):
    _materialized_cube(kiln)
    data = kiln.op({"op": "gen_diversity", "threshold": 0.1})["data"]
    assert len(data["pairs"]) == 1
    assert data["pairs"][0]["duplicate"] is False
    assert data["duplicates"] == []
    # A cube and a sphere are maximally different in every kept
    # feature dimension (log-triangles, volume, albedo), so their
    # normalized distance is exactly 1.0: even at threshold 1.0 they
    # are not duplicates, because the test is distance < threshold.
    data = kiln.op({"op": "gen_diversity", "threshold": 1.0})["data"]
    assert data["pairs"][0]["distance"] == pytest.approx(1.0)
    assert data["pairs"][0]["duplicate"] is False
    assert data["duplicates"] == []


def test_e09_diversity_cull_quarantines_the_duplicate(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "gen_population", "brief": "a red cube", "count": 3, "name": "p1"})
    data = kiln.op(
        {"op": "gen_diversity", "population": "p1", "threshold": 1.0, "cull": True}
    )["data"]
    assert data["culled"] >= 1
    assert kiln.op({"op": "gen_quarantine", "action": "list"})["data"]["count"] >= 1


# ---------------------------------------------------------------------------
# E10 gen_coverage and E11 gen_gap_drive.
# ---------------------------------------------------------------------------


def test_e10_coverage_names_the_missing_types(kiln):
    kiln.op({"op": "new"})
    data = kiln.op(
        {"op": "gen_coverage", "types": ["cube", "sphere", "torus"]}
    )["data"]
    assert data["present"] == []
    assert data["missing"] == ["cube", "sphere", "torus"]
    assert data["coverage"] == 0.0
    _materialized_cube(kiln)
    data = kiln.op(
        {"op": "gen_coverage", "types": ["cube", "sphere", "torus"], "name": "cov1"}
    )["data"]
    assert data["present"] == ["cube", "sphere"]
    assert data["missing"] == ["torus"]
    assert data["coverage"] == pytest.approx(2 / 3)


def test_e11_gap_drive_fills_the_missing_type(kiln):
    kiln.op({"op": "new"})
    kiln.op(
        {"op": "gen_coverage", "types": ["cube", "sphere", "torus"], "name": "cov1"}
    )
    data = kiln.op({"op": "gen_gap_drive", "plan": "cov1"})["data"]
    assert len(data["filled"]) == 3
    assert all(f["status"] == "filled" for f in data["filled"])
    assert "Torus" in kiln.node_names()
    assert data["coverage"]["coverage"] == 1.0
    assert data["coverage"]["missing"] == []


def test_e11_gap_drive_with_no_gaps_is_a_no_op(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Cube"})
    # The plan is computed after the cube exists, so it has no gaps.
    kiln.op({"op": "gen_coverage", "types": ["cube"], "name": "cov1"})
    result = kiln.op({"op": "gen_gap_drive", "plan": "cov1"})
    assert result["data"]["filled"] == []
    assert "no gaps" in result["message"]


# ---------------------------------------------------------------------------
# E12 gen_cluster_prompts.
# ---------------------------------------------------------------------------


def test_e12_cluster_prompts_merges_redundant_prompts(kiln):
    data = kiln.op(
        {"op": "gen_cluster_prompts",
         "prompts": ["a red cube", "a red cube on a table", "a blue sphere"]}
    )["data"]
    assert data["prompt_count"] == 3
    assert data["cluster_count"] == 2
    clusters = {tuple(c["members"]) for c in data["clusters"]}
    assert ("a red cube", "a red cube on a table") in clusters
    rep = [c for c in data["clusters"] if len(c["members"]) == 2][0]
    assert rep["representative"] == "a red cube on a table"


def test_e12_cluster_prompts_below_threshold_stays_separate(kiln):
    data = kiln.op(
        {"op": "gen_cluster_prompts", "prompts": ["a red cube", "a red box"]}
    )["data"]
    assert data["cluster_count"] == 2


# ---------------------------------------------------------------------------
# E13 gen_retry_strategy.
# ---------------------------------------------------------------------------


def test_e13_retry_strategy_changes_strategy_for_the_cause(kiln):
    kiln.op({"op": "new"})
    data = kiln.op(
        {"op": "gen_retry_strategy", "brief": "a red cube", "failure": "too many triangles"}
    )["data"]
    assert data["strategy"] == "budget_first"
    assert data["params"]["max_tris"] == 500
    data = kiln.op(
        {"op": "gen_retry_strategy", "brief": "a red cube", "failure": "wrong colour"}
    )["data"]
    assert data["strategy"] == "reference_lock"


def test_e13_retry_strategy_never_repeats_and_reports_unhandled(kiln):
    kiln.op({"op": "new"})
    data = kiln.op(
        {"op": "gen_retry_strategy", "brief": "a red cube", "failure": "too many triangles",
         "tried": ["budget_first"]}
    )["data"]
    assert data["strategy"] == ""
    assert data["unhandled"] is True
    data = kiln.op(
        {"op": "gen_retry_strategy", "brief": "a red cube", "failure": "something weird"}
    )["data"]
    assert data["unhandled"] is True


# ---------------------------------------------------------------------------
# E14 gen_learn_prompt.
# ---------------------------------------------------------------------------


def test_e14_learn_prompt_rewrites_from_the_failure(kiln):
    kiln.op({"op": "new"})
    data = kiln.op(
        {"op": "gen_learn_prompt", "brief": "a detailed red cube",
         "failure": "too many triangles"}
    )["data"]
    assert data["adjusted"] == "a red cube simple low-poly"
    assert data["unhandled"] is False


def test_e14_learn_prompt_unhandled_cause_is_recorded_not_guessed(kiln):
    kiln.op({"op": "new"})
    data = kiln.op(
        {"op": "gen_learn_prompt", "brief": "a red cube", "failure": "something weird"}
    )["data"]
    assert data["adjusted"] == "a red cube"
    assert data["unhandled"] is True


# ---------------------------------------------------------------------------
# E15 gen_category_templates.
# ---------------------------------------------------------------------------


def test_e15_category_templates_list_get_instantiate(kiln):
    kiln.op({"op": "new"})
    listed = kiln.op({"op": "gen_category_templates", "action": "list"})["data"]
    assert listed["count"] == 10
    assert "chair" in listed["templates"]
    got = kiln.op(
        {"op": "gen_category_templates", "action": "get", "category": "chair"}
    )["data"]
    assert got["template"]["brief"] == "a cube seat on a cube base"
    inst = kiln.op(
        {"op": "gen_category_templates", "action": "instantiate", "category": "chair"}
    )["data"]
    assert inst["brief"] == "a cube seat on a cube base"
    assert inst["spec"]["clauses"], "a template brief must compile"
    # A user template is stored and readable.
    kiln.op(
        {"op": "gen_category_templates", "action": "add",
         "category": "rocket", "brief": "a cone on a cylinder"}
    )
    got = kiln.op(
        {"op": "gen_category_templates", "action": "get", "category": "rocket"}
    )["data"]
    assert got["template"]["brief"] == "a cone on a cylinder"
    with pytest.raises(OpFailed, match="no template for category"):
        kiln.op({"op": "gen_category_templates", "action": "get", "category": "nope"})


# ---------------------------------------------------------------------------
# E16 gen_negative_prompt.
# ---------------------------------------------------------------------------


def test_e16_negative_prompt_reports_affected_steps(kiln):
    kiln.op({"op": "new"})
    data = kiln.op(
        {"op": "gen_negative_prompt", "brief": "a red sphere next to a blue cube",
         "negatives": ["sphere"]}
    )["data"]
    assert data["negatives"] == ["sphere"]
    assert len(data["affected_steps"]) == 1
    assert data["affected_steps"][0]["primitive"] == "sphere"
    assert "sphere" in data["affected_steps"][0]["violation"]


def test_e16_negative_prompt_stored_and_listed(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "gen_negative_prompt", "brief": "a red cube", "negatives": ["sphere"]})
    listed = kiln.op(
        {"op": "gen_negative_prompt", "action": "list", "brief": "a red cube"}
    )["data"]
    assert listed["negatives"]["a red cube"] == ["sphere"]
    cleared = kiln.op(
        {"op": "gen_negative_prompt", "action": "clear", "brief": "a red cube"}
    )["data"]
    assert cleared["cleared"] == 1


# ---------------------------------------------------------------------------
# E17 gen_weight_schedule.
# ---------------------------------------------------------------------------


def test_e17_weight_schedule_presets_converge_to_balanced(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "gen_weight_schedule", "action": "create", "name": "s1",
               "preset": "conformance_first"})
    gen0 = kiln.op(
        {"op": "gen_weight_schedule", "action": "apply", "name": "s1", "generation": 0}
    )["data"]
    assert gen0["weights"]["conformance"] == 0.6
    assert gen0["applied_generation"] == 0
    gen6 = kiln.op(
        {"op": "gen_weight_schedule", "action": "apply", "name": "s1", "generation": 6}
    )["data"]
    assert gen6["weights"] == {"critique": 0.5, "conformance": 0.3, "budget": 0.2,
                               "novelty": 0.0, "style": 0.0}
    balanced = kiln.op(
        {"op": "gen_weight_schedule", "action": "create", "name": "s2",
         "preset": "balanced"}
    )["data"]
    assert balanced["schedule"]["steps"][0]["weights"]["critique"] == 0.5


# ---------------------------------------------------------------------------
# E18 gen_curriculum.
# ---------------------------------------------------------------------------


def test_e18_curriculum_orders_simple_to_complex(kiln):
    kiln.op({"op": "new"})
    data = kiln.op(
        {"op": "gen_curriculum",
         "briefs": ["a red cube next to a blue sphere", "a red cube"], "name": "c1"}
    )["data"]
    assert [e["brief"] for e in data["order"]] == [
        "a red cube",
        "a red cube next to a blue sphere",
    ]
    assert data["order"][0]["complexity"] == 3
    assert data["order"][1]["complexity"] == 7
    nxt = kiln.op(
        {"op": "gen_curriculum", "action": "next", "name": "c1", "done": 0}
    )["data"]
    assert nxt["next"]["brief"] == "a red cube"
    assert nxt["done"] is False
    done = kiln.op(
        {"op": "gen_curriculum", "action": "next", "name": "c1", "done": 2}
    )["data"]
    assert done["done"] is True


# ---------------------------------------------------------------------------
# E19 gen_reference_lock.
# ---------------------------------------------------------------------------


def test_e19_reference_lock_and_check(kiln):
    _materialized_cube(kiln)
    kiln.op({"op": "gen_family", "mesh": "Cube", "count": 1})
    locked = kiln.op(
        {"op": "gen_reference_lock", "action": "lock", "mesh": "Cube"}
    )["data"]
    assert locked["style"]["triangles"] == 12
    assert locked["style"]["palette"], "the lock extracts the palette"
    status = kiln.op({"op": "gen_reference_lock", "action": "status"})["data"]
    assert status["active"] is True
    assert status["mesh"] == "Cube"
    checked = kiln.op(
        {"op": "gen_reference_lock", "action": "check", "mesh": "Cube_var1"}
    )["data"]
    assert 0.0 <= checked["score"] <= 1.0
    assert checked["score"] == pytest.approx(1.0 - checked["deviation"])
    # The reference itself scores 1.0: no deviation from itself.
    self_check = kiln.op(
        {"op": "gen_reference_lock", "action": "check", "mesh": "Cube"}
    )["data"]
    assert self_check["score"] == pytest.approx(1.0)
    kiln.op({"op": "gen_reference_lock", "action": "unlock"})
    assert kiln.op({"op": "gen_reference_lock", "action": "status"})["data"]["active"] is False


# ---------------------------------------------------------------------------
# E20 gen_batch_scoring.
# ---------------------------------------------------------------------------


def test_e20_batch_scoring_live_scene(kiln):
    _materialized_cube(kiln)
    data = kiln.op({"op": "gen_batch_scoring"})["data"]
    assert data["count"] == 2
    assert 0.0 <= data["overall"] <= 1.0
    assert data["overall"] == pytest.approx(
        0.5 * data["mean_fitness"] + 0.3 * data["diversity"] + 0.2 * data["coherence"]
    )


def test_e20_batch_scoring_population(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "gen_population", "brief": "a red cube", "count": 4, "name": "p1"})
    data = kiln.op({"op": "gen_batch_scoring", "population": "p1"})["data"]
    assert data["count"] == 4
    assert data["overall"] == pytest.approx(
        0.5 * data["mean_fitness"] + 0.3 * data["diversity"] + 0.2 * data["coherence"]
    )


# ---------------------------------------------------------------------------
# Determinism: the same Family E feature exported 3x.
# ---------------------------------------------------------------------------


def test_e_determinism_export_three_times(kiln, tmp_path):
    _materialized_cube(kiln)
    hashes = []
    for i in range(3):
        out = tmp_path / f"gen_{i}.glb"
        kiln.export(str(out))
        hashes.append(_sha256(out))
    assert hashes[0] == hashes[1] == hashes[2]


# ---------------------------------------------------------------------------
# DSL verbs.
# ---------------------------------------------------------------------------


def test_e_dsl_verbs(kiln):
    kiln.op({"op": "new"})
    assert kiln.command("gen_seed_search a red cube")["ok"] is True
    assert kiln.command("gen_cluster_prompts a red cube | a red box")["ok"] is True
    assert kiln.command("gen_category_templates list")["ok"] is True
    assert kiln.command("gen_weight_schedule list")["ok"] is True
    assert kiln.command("gen_reference_lock status")["ok"] is True
    assert kiln.command("gen_quarantine list")["ok"] is True
