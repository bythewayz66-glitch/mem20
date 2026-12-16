"""v3.0 P13 slice 1 — the 255 AI-native features: framework + Family A.

The registry lists the 255 AI-native features by family (A-L) plus the 62
parity-equal features tracked separately (family M). A feature is marked
built only when its implementing op exists, is dispatched, advertised,
documented and tested — this file is the test for Family A (A01-A16), the
intent compiler: a deterministic, rule-based compiler over a documented
grammar (shapes, sizes, colours, finishes, counts, placement, styles,
negatives), not a language model. Words outside the grammar are reported
as unmapped and become blocking questions instead of being guessed at.

Ground truth recorded here so a regression has to argue with a number:

- Registry: 255 novel (A16 B20 C20 D30 E20 F20 G20 H18 I18 J20 K10 L43)
  + 62 parity-equal (M) = 317 tracked. Family A is 16/16 built; every
  other family is 0 built in this slice. (Family B landed in slice 2,
  tests/test_p13b.py: 20/20 built, novel built 36, op surface 220.)
- "a red cube next to a blue sphere" compiles to a red Cube and a blue
  Sphere, the Cube placed next to the Sphere (anchor first: Sphere at
  [0.5, 0.5, 0], Cube at [1.6, 0.5, 0] — 0.5 + 0.5 + 0.1 gap + 0.5),
  and conforms 1.0 after the plan runs. Before this slice the same brief
  came out with both objects blue and "next" unmapped: the attribute
  window overlapped the next shape's colour, and the placement phrase
  required the target shape to follow the preposition directly.
- "a cube above a sphere" puts the Cube at [0.5, 1.5, 0] on top of the
  Sphere at [0.5, 0.5, 0]; "a cube on the ground" adds a 12 m Ground
  plane first.
- Medieval style lock: palette brown/gray/gold/beige, roughness
  0.5-1.0, metallic 0-0.3. A rough brown cube (roughness 0.8) passes;
  a smooth blue cube (roughness 0.2, blue) fails on colour and
  roughness. A default cube (roughness 0.45) fails the medieval
  roughness range — the lock is a real constraint, not a label.
- Expand-set "forest" is 14 assets (5 trees of trunk+canopy, 3 rocks,
  1 ground) and expands identically twice: fixed layouts, no random.
"""
from __future__ import annotations

import hashlib
import json
import re
import struct
from pathlib import Path

import pytest

from mem20kilnz.errors import OpFailed

ROOT = Path(__file__).resolve().parent.parent
PROPOSAL = ROOT / "PROPOSAL.md"

# Verified by grep over PROPOSAL.md section 6.2 (see test_registry_matches_proposal):
# family -> (novel count). Family M is parity-equal, not novel.
FAMILY_COUNTS = {
    "A": 16, "B": 20, "C": 20, "D": 30, "E": 20, "F": 20,
    "G": 20, "H": 18, "I": 18, "J": 20, "K": 10, "L": 43,
}
PARITY_COUNT = 62

FAMILY_A_OPS = (
    "intent_compile", "intent_clarify", "intent_conformance", "intent_deviate",
    "intent_infer_params", "intent_negatives", "intent_multimodal", "intent_spec_diff",
    "intent_to_tests", "intent_from_doc", "intent_completeness", "intent_assumptions",
    "intent_decompose", "intent_expand_set", "intent_ambiguity_report", "intent_style_lock",
)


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


def _compile(kiln, brief: str) -> dict:
    return kiln.op({"op": "intent_compile", "brief": brief})["data"]


def _run_plan(kiln, compiled: dict) -> None:
    kiln.ops(compiled["plan"]["steps"])


def _conform(kiln) -> dict:
    return kiln.op({"op": "intent_conformance"})["data"]


def _objects(spec: dict) -> list[dict]:
    return [c for c in spec["clauses"] if c["kind"] == "object"]


# ---------------------------------------------------------------------------
# Registry.
# ---------------------------------------------------------------------------

def test_registry_matches_proposal():
    """The registry's counts are the proposal's counts, verified by grep,
    never by hand: 255 novel across A-L, 62 parity-equal in M. The grep
    mirrors tools/gen_p13_registry.py exactly — the same feature-line
    pattern over the whole file, so a feature added to the proposal
    without regenerating the registry fails here."""
    text = PROPOSAL.read_text(encoding="utf-8")
    novel = re.findall(r"^- ([A-L])\d\d ", text, re.MULTILINE)
    parity = re.findall(r"^- (M)\d\d ", text, re.MULTILINE)
    assert len(novel) == 255, len(novel)
    assert len(parity) == PARITY_COUNT, len(parity)
    for family, count in FAMILY_COUNTS.items():
        assert novel.count(family) == count, (family, novel.count(family))


def test_p13_status(kiln):
    status = kiln.op({"op": "p13_status"})["data"]
    assert status["novel"] == {"total": 255, "built": 255}
    assert status["parity"] == {"total": 62, "built": 0}
    assert status["tracked"] == 317
    assert status["built"] == 255
    for family, count in FAMILY_COUNTS.items():
        fam = status["families"][family]
        assert fam["total"] == count, family
        assert fam["built"] == (16 if family == "A" else 20 if family in ("B", "C", "E", "F", "G", "J")
                                else 30 if family == "D" else 18 if family == "H"
                                else 18 if family == "I" else 10 if family == "K"
                                else 43 if family == "L"
                                else 0), family
    assert status["families"]["M"] == {"total": 62, "built": 0, "novel": False}


def test_p13_list_filters(kiln):
    all_features = kiln.op({"op": "p13_list"})["data"]
    assert all_features["count"] == 317
    assert all_features["built"] == 255
    fam_a = kiln.op({"op": "p13_list", "family": "A"})["data"]
    assert fam_a["count"] == 16
    assert fam_a["built"] == 16
    assert [f["id"] for f in fam_a["features"]] == ["A%02d" % i for i in range(1, 17)]
    assert all(f["status"] == "built" for f in fam_a["features"])
    assert all(f["ops"] for f in fam_a["features"]), "a built feature names its op"
    fam_b = kiln.op({"op": "p13_list", "family": "B"})["data"]
    assert fam_b["count"] == 20
    assert fam_b["built"] == 20
    assert all(f["status"] == "built" for f in fam_b["features"])
    fam_d = kiln.op({"op": "p13_list", "family": "D"})["data"]
    assert fam_d["count"] == 30
    assert fam_d["built"] == 30
    assert all(f["status"] == "built" for f in fam_d["features"])
    fam_e = kiln.op({"op": "p13_list", "family": "E"})["data"]
    assert fam_e["count"] == 20
    assert fam_e["built"] == 20
    assert all(f["status"] == "built" for f in fam_e["features"])
    built = kiln.op({"op": "p13_list", "status": "built"})["data"]
    assert built["count"] == 255
    assert {f["family"] for f in built["features"]} == {"A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L"}
    novel = kiln.op({"op": "p13_list", "novel": True})["data"]
    assert novel["count"] == 255
    parity = kiln.op({"op": "p13_list", "parity": True})["data"]
    assert parity["count"] == 62


def test_op_surface_502(kiln):
    assert kiln.ping()["ops"] == 1439
    names = kiln.op_names()
    for name in FAMILY_A_OPS + ("p13_list", "p13_status"):
        assert name in names, name


# ---------------------------------------------------------------------------
# A01 intent_compile.
# ---------------------------------------------------------------------------

def test_a01_compile_red_cube_next_to_blue_sphere(kiln):
    kiln.op({"op": "new"})
    compiled = _compile(kiln, "a red cube next to a blue sphere")
    spec = compiled["spec"]
    assert spec["unmapped"] == [], spec["unmapped"]
    assert spec["questions"] == [], spec["questions"]
    objs = _objects(spec)
    assert [o["name"] for o in objs] == ["Cube", "Sphere"]
    cube, sphere = objs
    assert cube["color_name"] == "red"
    assert cube["color"] == pytest.approx([0.82, 0.18, 0.14], abs=0.01)
    assert sphere["color_name"] == "blue"
    assert sphere["color"] == pytest.approx([0.22, 0.42, 0.82], abs=0.01)
    assert cube["placement"] == {"type": "next_to", "target": "sphere"}
    # Anchor first: the sphere is placed, then the cube next to it.
    steps = compiled["plan"]["steps"]
    assert [s["name"] for s in steps] == ["Sphere", "Cube"]
    assert steps[0]["translation"] == pytest.approx([0.5, 0.5, 0.0])
    assert steps[1]["translation"] == pytest.approx([1.6, 0.5, 0.0])
    # The compiled state lives on the scene.
    intent = json.loads(kiln.op({"op": "describe"})["message"])["intent"]
    assert intent["brief"] == "a red cube next to a blue sphere"
    assert intent["clauses"] == 2
    assert intent["plan_steps"] == 2


def test_a01_compile_above_and_ground(kiln):
    kiln.op({"op": "new"})
    compiled = _compile(kiln, "a cube above a sphere")
    steps = compiled["plan"]["steps"]
    assert [s["name"] for s in steps] == ["Sphere", "Cube"]
    assert steps[1]["translation"] == pytest.approx([0.5, 1.5, 0.0])
    kiln.op({"op": "new"})
    compiled = _compile(kiln, "a cube on the ground")
    steps = compiled["plan"]["steps"]
    assert [s["name"] for s in steps] == ["Ground", "Cube"]
    assert steps[0]["size"] == pytest.approx([12, 1, 12])
    assert steps[1]["translation"] == pytest.approx([0.0, 0.5, 0.0])


def test_a01_compile_refuses_unbuildable_brief(kiln):
    kiln.op({"op": "new"})
    with pytest.raises(OpFailed, match="no buildable object"):
        kiln.op({"op": "intent_compile", "brief": "hello there"})
    with pytest.raises(OpFailed, match="brief is required"):
        kiln.op({"op": "intent_compile", "brief": "   "})


def test_a01_compile_counts_and_sizes(kiln):
    kiln.op({"op": "new"})
    compiled = _compile(kiln, "three 2m red cubes in a row")
    objs = _objects(compiled["spec"])
    assert len(objs) == 1
    assert objs[0]["count"] == 3
    assert objs[0]["size"] == pytest.approx([2, 2, 2])
    assert len(compiled["plan"]["steps"]) == 3
    xs = [s["translation"][0] for s in compiled["plan"]["steps"]]
    assert xs == pytest.approx([1.0, 3.2, 5.4])


# ---------------------------------------------------------------------------
# A02 intent_clarify.
# ---------------------------------------------------------------------------

def test_a02_clarify_unmapped_word(kiln):
    kiln.op({"op": "new"})
    compiled = _compile(kiln, "a cube made of flibberty")
    assert "flibberty" in compiled["spec"]["unmapped"]
    questions = kiln.op({"op": "intent_clarify"})["data"]["questions"]
    assert any("flibberty" in q for q in questions)
    # The same questions come back for an explicit brief, without compiling.
    kiln.op({"op": "new"})
    data = kiln.op({"op": "intent_clarify", "brief": "a cube made of flibberty"})["data"]
    assert data["unmapped"] == ["flibberty"]
    assert any("flibberty" in q for q in data["questions"])


def test_a02_clarify_empty_brief_asks_what_to_build(kiln):
    kiln.op({"op": "new"})
    with pytest.raises(OpFailed, match="no brief given"):
        kiln.op({"op": "intent_clarify"})
    data = kiln.op({"op": "intent_clarify", "brief": "hello"})["data"]
    assert data["questions"] == [
        "What should I build? Name a shape: cube, sphere, cylinder, cone, torus or plane."
    ]


# ---------------------------------------------------------------------------
# A03 intent_conformance / A04 intent_deviate.
# ---------------------------------------------------------------------------

def test_a03_conformance_after_plan(kiln):
    kiln.op({"op": "new"})
    compiled = _compile(kiln, "a red cube next to a blue sphere")
    _run_plan(kiln, compiled)
    result = _conform(kiln)
    assert result["conform"] is True
    assert result["overall"] == pytest.approx(1.0)
    assert result["violations"] == []
    kinds = [c["kind"] for c in result["checks"]]
    assert kinds.count("exists") == 2
    assert kinds.count("size") == 2
    assert kinds.count("color") == 2
    assert kinds.count("placement") == 2
    assert all(c["score"] == 1.0 for c in result["checks"])


def test_a04_deviate_names_the_wrong_colour(kiln):
    kiln.op({"op": "new"})
    _compile(kiln, "a red cube")
    # Build the wrong asset by hand: a blue cube, not the red one planned.
    kiln.op({"op": "create", "primitive": "cube", "name": "Cube",
             "size": [1, 1, 1], "translation": [0.5, 0.5, 0],
             "albedo": [0.22, 0.42, 0.82]})
    result = _conform(kiln)
    assert result["conform"] is False
    assert result["overall"] < 1.0
    deviated = kiln.op({"op": "intent_deviate"})["data"]
    assert deviated["conform"] is False
    colour = [v for v in deviated["violations"] if v["kind"] == "color"]
    assert len(colour) == 1
    assert colour[0]["measured"] == pytest.approx([0.22, 0.42, 0.82], abs=0.01)
    assert colour[0]["expected"] == pytest.approx([0.82, 0.18, 0.14], abs=0.01)


def test_a03_conformance_needs_something_compiled(kiln):
    kiln.op({"op": "new"})
    with pytest.raises(OpFailed, match="nothing compiled"):
        kiln.op({"op": "intent_conformance"})


# ---------------------------------------------------------------------------
# A05 intent_infer_params / A11 completeness / A12 assumptions.
# ---------------------------------------------------------------------------

def test_a05_infer_params(kiln):
    kiln.op({"op": "new"})
    data = kiln.op({"op": "intent_infer_params", "brief": "a big red cube"})["data"]
    obj = data["objects"][0]
    assert obj["shape"] == "cube"
    assert obj["size"] == pytest.approx([2, 2, 2])
    assert obj["color_name"] == "red"
    # Fully specified: nothing was assumed. (A silent brief is A12's case.)
    assert data["assumptions"] == []
    with pytest.raises(OpFailed, match="brief is required"):
        kiln.op({"op": "intent_infer_params", "brief": ""})


def test_a11_completeness(kiln):
    kiln.op({"op": "new"})
    short = kiln.op({"op": "intent_completeness", "brief": "a cube"})["data"]
    assert short["score"] == pytest.approx(0.4)
    assert "size" in short["missing"]
    assert "color" in short["missing"]
    full = kiln.op({"op": "intent_completeness",
                    "brief": "a big red cube next to a blue sphere on the ground"})["data"]
    assert full["score"] == pytest.approx(1.0)
    assert full["missing"] == []


def test_a12_assumptions(kiln):
    kiln.op({"op": "new"})
    data = kiln.op({"op": "intent_assumptions", "brief": "a cube"})["data"]
    assert any("no size given for the cube; using 1 m" in a for a in data["assumptions"])
    assert data["brief"] == "a cube"


# ---------------------------------------------------------------------------
# A06 intent_negatives.
# ---------------------------------------------------------------------------

def test_a06_negatives(kiln):
    kiln.op({"op": "new"})
    compiled = _compile(kiln, "a cube, no cylinders")
    _run_plan(kiln, compiled)
    data = kiln.op({"op": "intent_negatives"})["data"]
    assert data["satisfied"] is True
    # Add the forbidden shape: the negative now fails.
    kiln.op({"op": "create", "primitive": "cylinder", "name": "Tube",
             "size": [0.5, 1, 0.5], "translation": [3, 0.5, 0]})
    data = kiln.op({"op": "intent_negatives"})["data"]
    assert data["satisfied"] is False
    assert any(n["target"] == "cylinder" and n["score"] == 0 for n in data["negatives"])


def test_a06_negative_with_attributes_does_not_build(kiln):
    kiln.op({"op": "new"})
    compiled = _compile(kiln, "a cube, no red cylinders")
    # The forbidden shape is not built: the plan holds only the cube.
    # (Before the fix, "cylinders" stayed in the stream as a shape word
    # and the plan built the very cylinder the brief forbade.)
    assert [s["name"] for s in compiled["plan"]["steps"]] == ["Cube"]
    _run_plan(kiln, compiled)
    assert kiln.op({"op": "intent_negatives"})["data"]["satisfied"] is True


def test_a06_negative_sharp_edges(kiln):
    kiln.op({"op": "new"})
    compiled = _compile(kiln, "a cube with no sharp edges")
    _run_plan(kiln, compiled)
    # A flat-shaded cube has sharp edges by the smooth-shading proxy.
    data = kiln.op({"op": "intent_negatives"})["data"]
    assert data["satisfied"] is False
    kiln.op({"op": "new"})
    compiled = _compile(kiln, "a sphere with no sharp edges")
    _run_plan(kiln, compiled)
    # A smooth-shaded sphere has none.
    data = kiln.op({"op": "intent_negatives"})["data"]
    assert data["satisfied"] is True


# ---------------------------------------------------------------------------
# A07 intent_multimodal.
# ---------------------------------------------------------------------------

def test_a07_multimodal_mesh_reference(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "sphere", "name": "Hero",
             "size": [1, 1, 1], "translation": [0, 0.5, 0],
             "albedo": [0.82, 0.18, 0.14]})
    data = kiln.op({"op": "intent_multimodal", "text": "a red cube",
                    "mesh": "Hero"})["data"]
    spec = data["spec"]
    refs = [c for c in spec["clauses"] if c["kind"] == "reference_mesh"]
    assert len(refs) == 1
    assert refs[0]["name"] == "Hero"
    assert refs[0]["size"] == pytest.approx([1, 1, 1])
    assert refs[0]["verts"] > 100
    assert refs[0]["color"] == pytest.approx([0.82, 0.18, 0.14], abs=0.01)
    assert _objects(spec)[0]["color_name"] == "red"


def test_a07_multimodal_refuses_missing_reference(kiln):
    kiln.op({"op": "new"})
    with pytest.raises(OpFailed, match="no mesh node named 'Ghost'"):
        kiln.op({"op": "intent_multimodal", "mesh": "Ghost"})
    with pytest.raises(OpFailed, match="no texture named 'Ghost'"):
        kiln.op({"op": "intent_multimodal", "image": "Ghost"})
    with pytest.raises(OpFailed, match="at least one of text, image, mesh, sketch"):
        kiln.op({"op": "intent_multimodal"})


# ---------------------------------------------------------------------------
# A08 intent_spec_diff.
# ---------------------------------------------------------------------------

def test_a08_spec_diff(kiln):
    kiln.op({"op": "new"})
    data = kiln.op({"op": "intent_spec_diff",
                    "brief_a": "a red cube", "brief_b": "a blue cube"})["data"]
    assert data["similarity"] < 1.0
    assert data["added"] or data["removed"] or data["changed"]
    changed = [c for c in data["changed"] if c["shape"] == "cube"]
    assert len(changed) == 1
    same = kiln.op({"op": "intent_spec_diff",
                    "brief_a": "a red cube", "brief_b": "a red cube"})["data"]
    assert same["similarity"] == pytest.approx(1.0)
    assert same["added"] == []
    assert same["removed"] == []
    assert same["changed"] == []
    with pytest.raises(OpFailed, match="brief_a.*brief_b|both required"):
        kiln.op({"op": "intent_spec_diff", "brief_a": "a red cube"})


# ---------------------------------------------------------------------------
# A09 intent_to_tests.
# ---------------------------------------------------------------------------

def test_a09_to_tests_then_conformance(kiln):
    kiln.op({"op": "new"})
    _compile(kiln, "a red cube")
    suite = kiln.op({"op": "intent_to_tests"})["data"]["suite"]
    kinds = [c["kind"] for c in suite["checks"]]
    assert kinds.count("exists") == 1
    assert kinds.count("size") == 1
    assert kinds.count("color") == 1
    assert kinds.count("placement") == 1
    intent = json.loads(kiln.op({"op": "describe"})["message"])["intent"]
    assert intent["suite_checks"] == len(suite["checks"])
    # Build the asset from the stored plan and score against the stored suite.
    plan = json.loads(kiln.op({"op": "describe"})["message"])["intent"]
    assert plan["plan_steps"] == 1
    kiln.op({"op": "create", "primitive": "cube", "name": "Cube",
             "size": [1, 1, 1], "translation": [0.5, 0.5, 0],
             "albedo": [0.82, 0.18, 0.14]})
    result = _conform(kiln)
    assert result["conform"] is True


# ---------------------------------------------------------------------------
# A10 intent_from_doc.
# ---------------------------------------------------------------------------

def test_a10_from_doc(kiln):
    kiln.op({"op": "new"})
    doc = "- Build a red cube\n- The cube must be 2m wide\nSome prose here."
    data = kiln.op({"op": "intent_from_doc", "doc": doc})["data"]
    assert len(data["requirements"]) == 2
    assert data["ignored_lines"] == 1
    assert data["requirements"][0]["text"] == "Build a red cube"
    first = data["requirements"][0]["clauses"]
    assert [c for c in first if c["kind"] == "object"][0]["color_name"] == "red"
    second = data["requirements"][1]["clauses"]
    # "2m wide": the number sets a uniform 2 m, then "wide" doubles
    # width and depth — [4, 2, 4]. The composition rule is the point:
    # a number and a size word compose, they do not override each other.
    assert [c for c in second if c["kind"] == "object"][0]["size"] == pytest.approx([4, 2, 4])
    with pytest.raises(OpFailed, match="'doc' is required"):
        kiln.op({"op": "intent_from_doc", "doc": "  "})


# ---------------------------------------------------------------------------
# A13 intent_decompose.
# ---------------------------------------------------------------------------

def test_a13_decompose(kiln):
    kiln.op({"op": "new"})
    _compile(kiln, "a cube on the ground next to a sphere")
    data = kiln.op({"op": "intent_decompose"})["data"]
    ids = data["order"]
    assert ids == ["ground", "build_Sphere", "build_Cube", "verify"]
    by_id = {t["id"]: t for t in data["tasks"]}
    assert by_id["build_Cube"]["depends_on"] == ["build_Sphere", "ground"]
    assert by_id["build_Sphere"]["depends_on"] == ["ground"]
    assert by_id["verify"]["depends_on"] == ["ground", "build_Sphere", "build_Cube"]
    assert by_id["verify"]["ops"] == [{"op": "intent_conformance"}]


# ---------------------------------------------------------------------------
# A14 intent_expand_set.
# ---------------------------------------------------------------------------

def test_a14_expand_set_forest(kiln):
    kiln.op({"op": "new"})
    data = kiln.op({"op": "intent_expand_set", "theme": "forest"})["data"]
    assert len(data["assets"]) == 14
    assert len(data["plan"]["steps"]) == 14
    names = [a["name"] for a in data["assets"]]
    assert names.count("Ground") == 1
    assert sum(1 for n in names if n.startswith("Trunk")) == 5
    assert sum(1 for n in names if n.startswith("Canopy")) == 5
    assert sum(1 for n in names if n.startswith("Rock")) == 3
    # Deterministic: the same theme expands to the same set twice.
    again = kiln.op({"op": "intent_expand_set", "theme": "forest"})["data"]
    assert again["assets"] == data["assets"]
    assert again["plan"] == data["plan"]
    for theme, count in (("medieval street", 8), ("village", 10)):
        got = kiln.op({"op": "intent_expand_set", "theme": theme})["data"]
        assert len(got["assets"]) == count, theme
    with pytest.raises(OpFailed, match="unknown theme"):
        kiln.op({"op": "intent_expand_set", "theme": "underwater city"})


# ---------------------------------------------------------------------------
# A15 intent_ambiguity_report.
# ---------------------------------------------------------------------------

def test_a15_ambiguity_report(kiln):
    kiln.op({"op": "new"})
    _compile(kiln, "a round flat cube")
    data = kiln.op({"op": "intent_ambiguity_report"})["data"]
    by_word = {a["word"]: a for a in data["ambiguous"]}
    assert "round" in by_word
    assert "rounded edges" in by_word["round"]["reading_taken"]
    assert "flat" in by_word
    assert "thin" in by_word["flat"]["reading_taken"]
    assert len(by_word["round"]["readings"]) == 2


# ---------------------------------------------------------------------------
# A16 intent_style_lock.
# ---------------------------------------------------------------------------

def test_a16_style_lock_medieval_pass_and_fail(kiln):
    # Pass: a rough brown cube honours the medieval lock.
    kiln.op({"op": "new"})
    kiln.op({"op": "intent_style_lock", "style": "medieval"})
    compiled = _compile(kiln, "a rough brown cube")
    _run_plan(kiln, compiled)
    result = _conform(kiln)
    assert result["conform"] is True
    style_checks = [c for c in result["checks"] if c["kind"] == "style"]
    assert len(style_checks) == 1
    assert style_checks[0]["score"] == 1.0
    # Fail: a smooth blue cube breaks it on colour and roughness.
    kiln.op({"op": "new"})
    kiln.op({"op": "intent_style_lock", "style": "medieval"})
    compiled = _compile(kiln, "a smooth blue cube")
    _run_plan(kiln, compiled)
    result = _conform(kiln)
    assert result["conform"] is False
    style_checks = [c for c in result["checks"] if c["kind"] == "style"]
    assert len(style_checks) == 1
    assert style_checks[0]["score"] < 1.0
    assert style_checks[0]["measured"]["color_ok"] == 0
    assert style_checks[0]["measured"]["roughness_ok"] == 0


def test_a16_style_lock_refusals(kiln):
    kiln.op({"op": "new"})
    with pytest.raises(OpFailed, match="unknown style"):
        kiln.op({"op": "intent_style_lock", "style": "baroque"})
    with pytest.raises(OpFailed, match="unknown palette colour"):
        kiln.op({"op": "intent_style_lock", "palette": ["flibberty"]})
    data = kiln.op({"op": "intent_style_lock",
                    "palette": ["red", "blue"], "roughness": [0.2, 0.6],
                    "metallic": [0, 0.1], "banned": ["cylinder"]})["data"]
    assert data["style"]["name"] == "custom"
    assert len(data["style"]["palette"]) == 2
    assert data["style"]["banned"] == ["cylinder"]


# ---------------------------------------------------------------------------
# Plan execution, export, determinism, DSL, undo, save/load.
# ---------------------------------------------------------------------------

def test_plan_builds_and_exports_glb(kiln, tmp_path):
    kiln.op({"op": "new"})
    compiled = _compile(kiln, "a red cube next to a blue sphere")
    _run_plan(kiln, compiled)
    out = tmp_path / "asset.glb"
    kiln.export(str(out))
    glb = _glb_json(out)
    names = [n.get("name") for n in glb.get("nodes", [])]
    assert "Cube" in names
    assert "Sphere" in names
    assert len(glb.get("meshes", [])) == 2


def test_determinism_three_exports_byte_identical(kiln, tmp_path):
    hashes = []
    for i in range(3):
        kiln.op({"op": "new"})
        compiled = _compile(kiln, "a red cube next to a blue sphere")
        _run_plan(kiln, compiled)
        out = tmp_path / ("asset%d.glb" % i)
        kiln.export(str(out))
        hashes.append(hashlib.sha256(out.read_bytes()).hexdigest())
    assert hashes[0] == hashes[1] == hashes[2]


def test_dsl_verbs(kiln):
    # The command path returns {"line": ...} as its data by design (see
    # m_command in src/rpc/rpc.cpp): a DSL verb is verified by running
    # it and then reading the state back through the op surface.
    kiln.op({"op": "new"})
    assert kiln.command("intent_compile a red cube")["ok"] is True
    intent = json.loads(kiln.op({"op": "describe"})["message"])["intent"]
    assert intent["brief"] == "a red cube"
    assert intent["clauses"] == 1
    assert kiln.command("p13_status")["ok"] is True
    assert kiln.op({"op": "p13_status"})["data"]["tracked"] == 317
    assert kiln.command("p13_list family A")["ok"] is True
    assert kiln.op({"op": "p13_list", "family": "A"})["data"]["count"] == 16
    kiln.command("intent_style_lock medieval")
    intent = json.loads(kiln.op({"op": "describe"})["message"])["intent"]
    assert intent["style_lock"] == "medieval"
    assert kiln.command("intent_expand_set forest")["ok"] is True
    # A DSL brief with two briefs separated by |.
    assert kiln.command("intent_spec_diff a red cube | a blue cube")["ok"] is True
    diff = kiln.op({"op": "intent_spec_diff",
                    "brief_a": "a red cube", "brief_b": "a blue cube"})["data"]
    assert diff["similarity"] < 1.0


def test_undo_restores_empty_intent(kiln):
    kiln.op({"op": "new"})
    _compile(kiln, "a red cube")
    assert json.loads(kiln.op({"op": "describe"})["message"])["intent"]
    kiln.op({"op": "undo"})
    assert json.loads(kiln.op({"op": "describe"})["message"])["intent"] == {}


def test_save_load_round_trips_intent(kiln, tmp_path):
    kiln.op({"op": "new"})
    _compile(kiln, "a red cube next to a blue sphere")
    kiln.op({"op": "intent_style_lock", "style": "medieval"})
    path = tmp_path / "scene.json"
    kiln.save(str(path))
    kiln.op({"op": "new"})
    assert json.loads(kiln.op({"op": "describe"})["message"])["intent"] == {}
    kiln.open(str(path))
    intent = json.loads(kiln.op({"op": "describe"})["message"])["intent"]
    assert intent["brief"] == "a red cube next to a blue sphere"
    assert intent["clauses"] == 2
    assert intent["style_lock"] == "medieval"
