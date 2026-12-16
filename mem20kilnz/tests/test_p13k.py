"""Family K: the MSPaint floor (P13 slice 11).

Every test measures something real: the single surface is counted
from the live op table, plain errors are rewrites of real dispatcher
failures, prompt-to-asset builds a real asset through the Family A
plan, NL selection scores live measurements, the progressive summary
counts live nodes, assumption prompts come from the real compiler,
explain-undo narrates a real undo, markers anchor to live node
positions, the plain diff is the same differ explain-undo uses, and
plain confidence renders verify_confidence's measured numbers.

Result shapes in this file are the shapes the engine actually
returns (established by dumping live op outputs), not the shapes
first guessed when the tests were written.

The MSPaint floor is agent-facing, not a human UI: Kilnz is
AI-first with no human frontend (Jesse, Dec 7, 2026; vision gate
V2), so the "canvas" here is the one command surface and the
"markers" are data records anchored to nodes. No test here asserts
a pixel, a window, or a widget.
"""
from __future__ import annotations

import hashlib
import json
import re
from pathlib import Path

import pytest

from mem20kilnz.errors import OpFailed

ROOT = Path(__file__).resolve().parent.parent
PROPOSAL = ROOT / "PROPOSAL.md"


def _sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def _compile(kiln, brief: str) -> dict:
    return kiln.op({"op": "intent_compile", "brief": brief})["data"]


def _build(kiln, brief: str) -> None:
    kiln.ops(_compile(kiln, brief)["plan"]["steps"])


def _two_object_scene(kiln):
    """A red sphere next to a blue cube, built for real."""
    _build(kiln, "a red sphere next to a blue cube")


def _cube(kiln, name="Cube"):
    kiln.op({"op": "create", "primitive": "cube", "name": name})
    return name


# ---------------------------------------------------------------------------
# Registry.
# ---------------------------------------------------------------------------


def test_k_registry_family_k_built(kiln):
    status = kiln.op({"op": "p13_status"})["data"]
    assert status["novel"] == {"total": 255, "built": 255}
    assert status["built"] == 255
    assert status["families"]["K"] == {"total": 10, "built": 10, "novel": True}
    assert status["families"]["L"] == {"total": 43, "built": 43, "novel": True}
    fam_k = kiln.op({"op": "p13_list", "family": "K"})["data"]
    assert fam_k["count"] == 10
    assert fam_k["built"] == 10
    assert [f["id"] for f in fam_k["features"]] == [
        "K%02d" % i for i in range(1, 11)
    ]


def test_k_op_surface_502(kiln):
    assert kiln.ping()["ops"] == 1542
    assert len(kiln.op_names()) == 1542
    for name in (
        "ux_single_canvas",
        "ux_plain_errors",
        "ux_prompt_to_asset",
        "ux_nl_select",
        "ux_progressive",
        "ux_assumption_prompt",
        "ux_explain_undo",
        "ux_canvas_markers",
        "ux_plain_diff",
        "ux_plain_confidence",
    ):
        assert name in kiln.op_names()


# ---------------------------------------------------------------------------
# K01: single canvas.
# ---------------------------------------------------------------------------


def test_k01_single_surface(kiln):
    d = kiln.op({"op": "ux_single_canvas"})["data"]
    assert d["surface"] == "apply_op"
    assert d["ops"] == 1542
    assert d["entry_point_count"] == 4
    assert d["entry_points"] == [
        "literal JSON op",
        "kiln DSL verb",
        "English intent brief",
        "LLM tool call",
    ]
    assert d["modes"] == 0
    assert d["build_ops_reading_mode"] == 0
    assert d["edit_mode"] == "object"
    assert "select_faces" in d["mode_sensitive_ops"]
    assert d["mode_affects"].startswith("sub-selection granularity")


def test_k01_mode_does_not_change_builds(kiln):
    # Entering face mode changes what the selection ops pick, not
    # what a build op does: the same create still builds the same cube.
    kiln.op({"op": "mode", "mode": "face"})
    assert kiln.op({"op": "ux_single_canvas"})["data"]["edit_mode"] == "face"
    _cube(kiln)
    d = kiln.op({"op": "ux_progressive", "action": "detail", "target": "Cube"})["data"]["detail"]
    assert d["triangles"] == 12
    kiln.op({"op": "mode", "mode": "object"})
    assert kiln.op({"op": "ux_single_canvas"})["data"]["edit_mode"] == "object"


# ---------------------------------------------------------------------------
# K02: plain errors.
# ---------------------------------------------------------------------------


def test_k02_explain_not_found(kiln):
    d = kiln.op({"op": "ux_plain_errors", "action": "explain",
                 "error": "select: not found"})["data"]["result"]
    assert d["plain"] == "I couldn't find what you named."
    assert "List the scene" in d["fix"]
    assert d["pattern"] == "not found"


def test_k02_explain_unknown_op_suggests_nearest(kiln):
    d = kiln.op({"op": "ux_plain_errors", "action": "explain",
                 "error": "unknown op 'decimat'"})["data"]["result"]
    assert "decimat" in d["plain"]
    assert d["fix"] == "Did you mean 'decimate'?"
    assert d["pattern"] == "unknown op (nearest)"


def test_k02_explain_unmatched_keeps_raw_out_of_plain_sentence(kiln):
    # P16 criterion 4: the raw error stays in the structured result,
    # but the plain sentence repeats no unknown words or jargon.
    d = kiln.op({"op": "ux_plain_errors", "action": "explain",
                 "error": "frobnicate exploded"})["data"]["result"]
    assert d["pattern"] == "unmatched"
    assert d["raw"] == "frobnicate exploded"
    assert "frobnicate" not in d["plain"]
    assert d["plain"] == "Something went wrong, and I don't know why yet."
    assert d["fix"] == "Try the same command on a copy to get a clearer reason."


def test_k02_catalog(kiln):
    d = kiln.op({"op": "ux_plain_errors", "action": "catalog"})["data"]
    assert d["count"] == 10
    assert all("match" in p and "plain" in p and "fix" in p for p in d["patterns"])


def test_k02_try_failing_op_explains_without_touching_scene(kiln):
    _cube(kiln)
    d = kiln.op({"op": "ux_plain_errors", "action": "try",
                 "try_op": {"op": "select", "target": "Nope"}})["data"]["result"]
    assert d["ok"] is False
    assert d["plain"] == "I couldn't find what you named."
    # The live scene still holds exactly the one cube: try ran on a copy.
    with pytest.raises(OpFailed):
        kiln.op({"op": "select", "target": "TryCube"})
    assert kiln.op({"op": "ux_progressive"})["data"]["objects"] == 1


def test_k02_try_successful_op(kiln):
    d = kiln.op({"op": "ux_plain_errors", "action": "try",
                 "try_op": {"op": "create", "primitive": "cube", "name": "TryCube"}})["data"]["result"]
    assert d["ok"] is True
    assert d["plain"].startswith("That worked:")
    assert kiln.op({"op": "ux_progressive"})["data"]["objects"] == 0


def test_k02_try_refuses_file_writers(kiln, tmp_path):
    with pytest.raises(OpFailed):
        kiln.op({"op": "ux_plain_errors", "action": "try",
                 "try_op": {"op": "export_fbx", "path": str(tmp_path / "x.fbx")}})
    assert not (tmp_path / "x.fbx").exists()


def test_k02_bad_action_and_missing_error(kiln):
    with pytest.raises(OpFailed):
        kiln.op({"op": "ux_plain_errors", "action": "shout"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "ux_plain_errors", "action": "explain"})


# ---------------------------------------------------------------------------
# K03: prompt to asset.
# ---------------------------------------------------------------------------


def test_k03_one_prompt_one_result(kiln):
    d = kiln.op({"op": "ux_prompt_to_asset",
                 "brief": "a red cube next to a blue sphere"})["data"]
    # The plan builds the placement anchor first: the blue sphere is
    # the anchor "a red cube next to ..." sits beside, so it is the
    # first mesh node and the visible result. The intent sphere is
    # 528 triangles (the 2208-tri sphere was the Pillar 5 acceptance
    # asset, built with explicit segments).
    assert d["result"]["name"] == "Sphere"
    assert d["result"]["triangles"] == 528
    assert d["result"]["color"] == "blue"
    assert d["result"]["shape"] == "sphere"
    assert d["result"]["summary"] == "Built Sphere: a blue sphere, 528 triangles."
    assert d["nodes_added"] == ["Sphere", "Cube"]
    assert d["steps_applied"] > 0
    assert d["brief"] == "a red cube next to a blue sphere"


def test_k03_empty_and_unbuildable_briefs_refused(kiln):
    with pytest.raises(OpFailed):
        kiln.op({"op": "ux_prompt_to_asset", "brief": ""})
    with pytest.raises(OpFailed):
        kiln.op({"op": "ux_prompt_to_asset", "brief": "hello there"})
    # Nothing was built by the refusals.
    assert kiln.op({"op": "ux_progressive"})["data"]["objects"] == 0


def test_k03_determinism_same_export_three_times(kiln, tmp_path):
    kiln.op({"op": "ux_prompt_to_asset", "brief": "a red cube next to a blue sphere"})
    hashes = set()
    for i in range(3):
        out = tmp_path / ("k03_%d.glb" % i)
        kiln.export(str(out))
        hashes.add(_sha256(out))
    assert len(hashes) == 1


# ---------------------------------------------------------------------------
# K04: natural-language selection.
# ---------------------------------------------------------------------------


def test_k04_pick_the_round_thing(kiln):
    _two_object_scene(kiln)
    d = kiln.op({"op": "ux_nl_select", "say": "pick the round thing"})["data"]
    assert d["selected"] == "Sphere"
    assert "sphere-shaped" in " ".join(d["why"])


def test_k04_pick_by_color(kiln):
    _two_object_scene(kiln)
    assert kiln.op({"op": "ux_nl_select", "say": "pick the red one"})["data"]["selected"] == "Sphere"
    assert kiln.op({"op": "ux_nl_select", "say": "pick the blue cube"})["data"]["selected"] == "Cube"


def test_k04_pick_by_position(kiln):
    _two_object_scene(kiln)
    # Cube is the anchor at the origin; the sphere sits next to it.
    assert kiln.op({"op": "ux_nl_select", "say": "pick the leftmost"})["data"]["selected"] == "Cube"
    assert kiln.op({"op": "ux_nl_select", "say": "pick the rightmost"})["data"]["selected"] == "Sphere"


def test_k04_tie_is_refused_with_both_names(kiln):
    _cube(kiln, "CubeA")
    _cube(kiln, "CubeB")
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "ux_nl_select", "say": "pick the cube"})
    assert "CubeA" in str(exc.value) and "CubeB" in str(exc.value)


def test_k04_no_match_names_what_the_scene_holds(kiln):
    _two_object_scene(kiln)
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "ux_nl_select", "say": "pick the green thing"})
    assert "Sphere" in str(exc.value) and "Cube" in str(exc.value)


def test_k04_empty_scene(kiln):
    with pytest.raises(OpFailed):
        kiln.op({"op": "ux_nl_select", "say": "pick the round thing"})


# ---------------------------------------------------------------------------
# K05: progressive.
# ---------------------------------------------------------------------------


def test_k05_summary_is_one_sentence_per_asset(kiln):
    _two_object_scene(kiln)
    d = kiln.op({"op": "ux_progressive"})["data"]
    assert d["objects"] == 2
    assert d["triangles"] > 0
    # Anchor first in scene order: the blue cube is the anchor here.
    assert d["lines"][0] == "Cube: a blue cube, 12 triangles."
    assert d["lines"][1] == "Sphere: a red sphere, 528 triangles."
    assert d["lines"][2] == "2 objects, 540 triangles in total."
    assert "detail" in d


def test_k05_detail_is_one_step_deeper(kiln):
    _two_object_scene(kiln)
    d = kiln.op({"op": "ux_progressive", "action": "detail", "target": "Sphere"})["data"]["detail"]
    assert d["name"] == "Sphere"
    assert d["type"] == "mesh"
    assert d["triangles"] == 528
    assert d["vertices"] > 100
    assert d["material"]["color"] == "red"
    assert d["size"] == [1.0, 1.0, 1.0]
    assert d["has_uvs"] is True  # #584: primitives carry UVs


def test_k05_detail_needs_a_real_target(kiln):
    _cube(kiln)
    with pytest.raises(OpFailed):
        kiln.op({"op": "ux_progressive", "action": "detail", "target": "Nope"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "ux_progressive", "action": "detail"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "ux_progressive", "action": "everything"})


# ---------------------------------------------------------------------------
# K06: assumption prompt.
# ---------------------------------------------------------------------------


def test_k06_assumptions_as_questions(kiln):
    d = kiln.op({"op": "ux_assumption_prompt", "brief": "a red cube"})["data"]
    assert d["brief"] == "a red cube"
    assert d["count"] >= 1
    for p in d["prompts"]:
        assert p["assumption"]
        assert p["question"].endswith("— is that right?")
        assert "assume" in p["question"].lower()


def test_k06_uses_stored_spec_when_no_brief(kiln):
    _compile(kiln, "a red cube next to a blue sphere")
    d = kiln.op({"op": "ux_assumption_prompt"})["data"]
    assert d["count"] >= 1
    assert d["brief"] == "a red cube next to a blue sphere"


def test_k06_no_brief_no_spec(kiln):
    with pytest.raises(OpFailed):
        kiln.op({"op": "ux_assumption_prompt"})


# ---------------------------------------------------------------------------
# K07: explain undo.
# ---------------------------------------------------------------------------


def test_k07_undo_says_what_it_undid(kiln):
    _cube(kiln, "CubeA")
    _cube(kiln, "CubeB")
    d = kiln.op({"op": "ux_explain_undo"})["data"]
    assert d["undid"] == ["Added CubeB (12 triangles)."]
    assert d["remaining_undo"] >= 1
    assert kiln.op({"op": "ux_progressive"})["data"]["objects"] == 1
    # The narration and the diff agree: one more undo removes CubeA.
    # The first cube's creation also added the default material, so
    # that undo narrates both the node and the material it brought.
    d2 = kiln.op({"op": "ux_explain_undo"})["data"]
    assert d2["undid"] == ["Added CubeA (12 triangles).", "Added material Material."]
    assert kiln.op({"op": "ux_progressive"})["data"]["objects"] == 0


def test_k07_nothing_to_undo(kiln):
    with pytest.raises(OpFailed):
        kiln.op({"op": "ux_explain_undo"})


def test_k07_undo_after_a_move_narrates_the_move(kiln):
    _cube(kiln, "CubeA")
    kiln.op({"op": "select", "target": "CubeA"})
    kiln.op({"op": "translate", "delta": [1, 0, 0]})
    d = kiln.op({"op": "ux_explain_undo"})["data"]
    assert d["undid"] == ["Moved CubeA 1 m to the right."]


# ---------------------------------------------------------------------------
# K08: canvas markers.
# ---------------------------------------------------------------------------


def test_k08_add_list_clear(kiln):
    _cube(kiln)
    d = kiln.op({"op": "ux_canvas_markers", "action": "add", "target": "Cube",
                 "message": "This cube is too small.", "severity": "warning"})["data"]
    assert d["id"] == "m1"
    assert d["anchor"] == [0.0, 0.0, 0.0]
    assert d["count"] == 1
    listed = kiln.op({"op": "ux_canvas_markers", "action": "list"})["data"]
    assert listed["count"] == 1
    assert listed["markers"][0]["message"] == "This cube is too small."
    assert listed["markers"][0]["target"] == "Cube"
    cleared = kiln.op({"op": "ux_canvas_markers", "action": "clear", "id": "m1"})["data"]
    assert cleared["count"] == 0
    assert kiln.op({"op": "ux_canvas_markers", "action": "list"})["data"]["count"] == 0


def test_k08_add_needs_real_target_and_severity(kiln):
    _cube(kiln)
    with pytest.raises(OpFailed):
        kiln.op({"op": "ux_canvas_markers", "action": "add", "target": "Nope",
                 "message": "x"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "ux_canvas_markers", "action": "add", "target": "Cube",
                 "message": "x", "severity": "urgent"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "ux_canvas_markers", "action": "clear", "id": "m99"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "ux_canvas_markers", "action": "scribble"})


def test_k08_from_gate_marks_real_findings(kiln):
    kiln.op({"op": "create", "primitive": "sphere", "name": "Sphere"})
    d = kiln.op({"op": "ux_canvas_markers", "action": "from_gate",
                 "max_tris_per_mesh": 100})["data"]
    assert d["added"] == 6
    assert d["gate_verdict"] == "fail"
    assert d["count"] == 6
    markers = kiln.op({"op": "ux_canvas_markers", "action": "list"})["data"]["markers"]
    over = [m for m in markers if m["code"] == "over_budget_tris"]
    assert len(over) == 1
    assert over[0]["target"] == "Sphere"
    assert over[0]["severity"] == "error"
    # #584: sphere has UVs, so uv_overlap warns instead of the
    # no_uvs info: two warnings, three infos.
    assert sorted(m["severity"] for m in markers) == ["error", "info", "info", "info", "warning", "warning"]
    # Idempotent: a second run adds nothing; the count is the total
    # marker count, which stays six.
    d2 = kiln.op({"op": "ux_canvas_markers", "action": "from_gate",
                  "max_tris_per_mesh": 100})["data"]
    assert d2["added"] == 0
    assert d2["count"] == 6


def test_k08_markers_survive_save_and_load(kiln, tmp_path):
    _cube(kiln)
    kiln.op({"op": "ux_canvas_markers", "action": "add", "target": "Cube",
             "message": "Check this cube."})
    path = tmp_path / "marked.json"
    kiln.save(str(path))
    kiln.op({"op": "new"})
    assert kiln.op({"op": "ux_canvas_markers", "action": "list"})["data"]["count"] == 0
    kiln.open(str(path))
    listed = kiln.op({"op": "ux_canvas_markers", "action": "list"})["data"]
    assert listed["count"] == 1
    assert listed["markers"][0]["message"] == "Check this cube."
    assert listed["markers"][0]["target"] == "Cube"


# ---------------------------------------------------------------------------
# K09: plain diff.
# ---------------------------------------------------------------------------


def test_k09_diff_after_a_move(kiln):
    _cube(kiln, "CubeA")
    kiln.op({"op": "select", "target": "CubeA"})
    kiln.op({"op": "translate", "delta": [1, 0, 0]})
    d = kiln.op({"op": "ux_plain_diff"})["data"]
    assert d["changed"] is True
    assert d["sentences"] == ["Moved CubeA 1 m to the right."]
    assert d["changes"][0]["kind"] == "node_moved"
    assert d["changes"][0]["target"] == "CubeA"


def test_k09_diff_after_adding_and_recoloring(kiln):
    _cube(kiln, "CubeA")
    _cube(kiln, "CubeB")
    kiln.op({"op": "set_material", "target": "CubeB", "albedo": [0.82, 0.18, 0.14]})
    d = kiln.op({"op": "ux_plain_diff"})["data"]
    # The last op only recolored CubeB; the diff is against the last
    # undo snapshot, so only the recolor shows.
    assert d["sentences"] == ["Material changed colour from silver to red."]
    assert d["changes"][0]["kind"] == "material_color_changed"


def test_k09_nothing_changed_yet(kiln):
    with pytest.raises(OpFailed):
        kiln.op({"op": "ux_plain_diff"})


def test_k09_explicit_snapshots(kiln, tmp_path):
    _cube(kiln, "CubeA")
    snap_path = tmp_path / "snap.json"
    kiln.save(str(snap_path))
    before = json.loads(snap_path.read_text())
    _cube(kiln, "CubeB")
    kiln.save(str(snap_path))
    after = json.loads(snap_path.read_text())
    d = kiln.op({"op": "ux_plain_diff", "before": before, "after": after})["data"]
    assert d["sentences"] == ["Added CubeB (12 triangles)."]
    assert d["changed"] is True


# ---------------------------------------------------------------------------
# K10: plain confidence.
# ---------------------------------------------------------------------------


def test_k10_confidence_in_words_not_decimals(kiln):
    _build(kiln, "a red cube next to a blue sphere")
    d = kiln.op({"op": "ux_plain_confidence"})["data"]
    assert d["word"] in ("certain", "confident", "fairly sure", "unsure", "doubtful", "guessing")
    assert 0.0 <= d["confidence"] <= 1.0
    message = kiln.op({"op": "ux_plain_confidence"})["message"]
    assert not re.search(r"\d", message), message
    assert d["word"] in message
    assert d["weakest"]
    assert d["checks"]


def test_k10_empty_scene(kiln):
    with pytest.raises(OpFailed):
        kiln.op({"op": "ux_plain_confidence"})
