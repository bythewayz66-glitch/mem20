"""v3.0 P13 slice 3 — Family C: provenance and determinism (C01-C20).

Family C makes assets that can rebuild themselves, byte for byte — no
vision model, no learned model, no neural anything. Lineage is derived
by replaying the recorded op journal and diffing geometry; the recipe
is the journal itself; minimisation is greedy replay-and-compare.
Content addressing is FNV-1a over the canonical JSON dump
(``fnv1a:<16 hex>``), a kiln-local hash — NOT the braid's BLAKE3 ``br``
CID, because the engine has no BLAKE3 and no Ed25519 and cannot mint
a braid node. ``prov_braid_commit`` builds the commit record the
braid bridge accepts and keeps the hash chain in the scene; the signed
submission is the Python layer's job (``mem20kilnz.braid``), which
reports honestly when the braid extension is not built.

Ground truth recorded here so a regression has to argue with a number:

- Registry: Family C is 20/20 built; novel built is 56 (16 A + 20 B
  + 20 C). Op surface is 240 (220 + 20 Family C ops).
- A default unit cube: 8 vertices, 12 faces, volume 1.0. Its
  vertices are all produced by journal entry 1 (the create; entry 0
  is ``new``). A translate does not re-attribute them — node
  transforms do not move mesh positions. Decimating to 0.5 remaps
  the mesh (12 faces to 6) and the lineage says so.
- ``prov_rng_isolation`` is a pure function of (master seed, stream
  name, draw index): same stream + offset gives the same draws,
  different streams give different draws, and offset 4 continues
  offset 0.
- Minimising [new, create, translate, color] keeps only the create:
  translate moves the node and color repaints the material, neither
  changes the geometry signature.
- The Family A suite-ordering wart is fixed in this slice (see
  ``test_c_wart_suite_after_plan_scores_full``): a suite generated
  AFTER the plan runs now names the plan's meshes and scores 10/10,
  because ``intent_to_tests`` reuses the stored plan instead of
  rebuilding it (a rebuild dedupes against the live meshes and would
  name Cube_2/Sphere_2).
"""
from __future__ import annotations

import hashlib
import json
import struct
from pathlib import Path

import pytest

from mem20kilnz.braid import braid_available, submit_lineage_commit
from mem20kilnz.errors import OpFailed

FAMILY_C_OPS = (
    "prov_seed", "prov_recipe", "prov_replay", "prov_stamp",
    "prov_environment", "prov_rng_isolation", "prov_determinism_check",
    "prov_cross_machine", "prov_vertex_lineage", "prov_scene_graph_lineage",
    "prov_change_journal", "prov_rebuild_verify", "prov_tamper_detect",
    "prov_lineage_through_edit", "prov_semantic_diff", "prov_intent_diff",
    "prov_braid_commit", "prov_recipe_portable", "prov_recipe_minimize",
    "prov_honest_origin",
)


def _cube(kiln, name: str = "Cube"):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": name})


def _compile(kiln, brief: str) -> dict:
    return kiln.op({"op": "intent_compile", "brief": brief})["data"]


def _run_plan(kiln, compiled: dict) -> None:
    kiln.ops(compiled["plan"]["steps"])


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


def _sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


# ---------------------------------------------------------------------------
# Registry and op surface.
# ---------------------------------------------------------------------------


def test_c_registry_counts(kiln):
    status = kiln.op({"op": "p13_status"})["data"]
    assert status["novel"] == {"total": 255, "built": 255}
    assert status["parity"] == {"total": 62, "built": 0}
    assert status["tracked"] == 317
    assert status["built"] == 255
    assert status["families"]["C"] == {"total": 20, "built": 20, "novel": True}
    fam_c = kiln.op({"op": "p13_list", "family": "C"})["data"]
    assert fam_c["count"] == 20
    assert fam_c["built"] == 20
    assert [f["id"] for f in fam_c["features"]] == ["C%02d" % i for i in range(1, 21)]
    assert all(f["status"] == "built" for f in fam_c["features"])
    assert all(f["ops"] for f in fam_c["features"]), "a built feature names its op"
    built = kiln.op({"op": "p13_list", "status": "built"})["data"]
    assert built["count"] == 255
    assert {f["family"] for f in built["features"]} == {"A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L"}


def test_c_op_surface_502(kiln):
    assert kiln.ping()["ops"] == 1590
    names = kiln.op_names()
    for name in FAMILY_C_OPS:
        assert name in names, name


def test_c_dsl_verbs(kiln):
    # Every Family C op has a same-name DSL verb: the advisory
    # no-verb count stays at the pinned 42. Each verb parses — an
    # unrecognised verb answers "I couldn't parse that", which no
    # prov verb may. prov_tamper_detect is the one bare verb that
    # fails at the op level (no stored manifest yet), and the test
    # asserts that failure rather than a parse failure.
    _cube(kiln)
    lines = {
        "prov_seed": "prov_seed",
        "prov_recipe": "prov_recipe",
        "prov_replay": "prov_replay",
        "prov_stamp": "prov_stamp",
        "prov_environment": "prov_environment",
        "prov_rng_isolation": "prov_rng_isolation hero",
        "prov_determinism_check": "prov_determinism_check build",
        "prov_cross_machine": "prov_cross_machine",
        "prov_vertex_lineage": "prov_vertex_lineage",
        "prov_scene_graph_lineage": "prov_scene_graph_lineage",
        "prov_change_journal": "prov_change_journal",
        "prov_rebuild_verify": "prov_rebuild_verify",
        "prov_tamper_detect": "prov_tamper_detect",
        "prov_lineage_through_edit": "prov_lineage_through_edit Cube",
        "prov_semantic_diff": "prov_semantic_diff",
        "prov_intent_diff": "prov_intent_diff",
        "prov_braid_commit": "prov_braid_commit",
        "prov_recipe_portable": "prov_recipe_portable",
        "prov_recipe_minimize": "prov_recipe_minimize",
        "prov_honest_origin": "prov_honest_origin",
    }
    assert set(lines) == set(FAMILY_C_OPS)
    for name, line in lines.items():
        result = kiln.try_command(line)
        assert "couldn't parse" not in (result.get("message") or ""), name
        if name == "prov_tamper_detect":
            assert result["ok"] is False
            assert "no stored manifest" in result["message"]
        else:
            assert result["ok"] is True, (name, result.get("message"))


# ---------------------------------------------------------------------------
# C01 seed, C02 recipe, C04 stamp, C05 environment.
# ---------------------------------------------------------------------------


def test_c01_seed_set_and_report(kiln):
    _cube(kiln)
    data = kiln.op({"op": "prov_seed"})["data"]
    assert data["has_seed"] is False
    assert data["seed"] is None
    data = kiln.op({"op": "prov_seed", "seed": 42})["data"]
    assert data["seed"] == 42
    assert data["has_seed"] is True
    data = kiln.op({"op": "prov_seed"})["data"]
    assert data["seed"] == 42
    assert data["has_seed"] is True


def test_c01_seed_rejects_bad_values(kiln):
    _cube(kiln)
    with pytest.raises(OpFailed, match="positive integer"):
        kiln.op({"op": "prov_seed", "seed": 0})
    with pytest.raises(OpFailed, match="positive integer"):
        kiln.op({"op": "prov_seed", "seed": "abc"})


def test_c02_recipe_is_the_journal(kiln):
    _cube(kiln)
    data = kiln.op({"op": "prov_recipe"})["data"]
    assert data["embed_on_export"] is False
    assert data["complete"] is True
    assert data["recipe_hash"].startswith("fnv1a:")
    kinds = [step["op"] for step in data["recipe"]]
    assert kinds == ["new", "create"]
    assert data["recipe"][1]["name"] == "Cube"
    data = kiln.op({"op": "prov_recipe", "embed": True})["data"]
    assert data["embed_on_export"] is True


def test_c04_stamp_fields_and_store(kiln):
    kiln.op({"op": "new"})
    _compile(kiln, "a red cube")
    data = kiln.op({"op": "prov_stamp"})["data"]
    assert data["spec_hash"].startswith("fnv1a:")
    assert data["engine_version"] == 1
    assert data["op_count"] == 1590
    assert data["op_set_hash"].startswith("fnv1a:")
    assert data["stored"] is False
    data = kiln.op({"op": "prov_stamp", "store": True})["data"]
    assert data["stored"] is True
    # The stored stamp is the same stamp.
    again = kiln.op({"op": "prov_stamp"})["data"]
    assert again["op_set_hash"] == data["op_set_hash"]


def test_c05_environment(kiln):
    _cube(kiln)
    data = kiln.op({"op": "prov_environment"})["data"]
    assert data["platform"] == "linux"
    assert data["arch"] in ("x86_64", "aarch64")
    assert data["compiler"]
    assert data["assimp"].startswith("5.")
    assert data["zlib"]
    assert data["op_count"] == 1590
    assert data["protocol_version"] == 1
    assert data["cores"] >= 1


# ---------------------------------------------------------------------------
# C01/C02/C04 embedded in GLB extras; determinism 3x.
# ---------------------------------------------------------------------------


def test_c_seed_stamp_recipe_embed_in_glb(kiln, tmp_path):
    _cube(kiln)
    kiln.op({"op": "prov_seed", "seed": 42})
    kiln.op({"op": "prov_recipe", "embed": True})
    kiln.op({"op": "prov_stamp", "store": True})
    out = tmp_path / "asset.glb"
    kiln.export(str(out))
    extras = _glb_json(out)["asset"]["extras"]["kiln"]
    assert extras["seed"] == 42
    assert extras["stamp"]["op_count"] == 1590
    assert extras["recipe_hash"].startswith("fnv1a:")
    assert [step["op"] for step in extras["recipe"]] == ["new", "create", "prov_seed",
                                                         "prov_recipe", "prov_stamp"]
    assert extras["manifest"]["meshes"][0]["name"] == "Cube"
    assert extras["manifest"]["meshes"][0]["faces"] == 12


def test_c_no_provenance_export_has_no_kiln_extras(kiln, tmp_path):
    _cube(kiln)
    out = tmp_path / "plain.glb"
    kiln.export(str(out))
    assert "extras" not in _glb_json(out)["asset"]


def test_c_determinism_same_export_three_times(kiln, tmp_path):
    _cube(kiln)
    kiln.op({"op": "prov_seed", "seed": 7})
    kiln.op({"op": "prov_recipe", "embed": True})
    hashes = []
    for i in range(3):
        out = tmp_path / ("run%d.glb" % i)
        kiln.export(str(out))
        hashes.append(_sha256(out))
    assert hashes[0] == hashes[1] == hashes[2]


# ---------------------------------------------------------------------------
# C03 replay.
# ---------------------------------------------------------------------------


def test_c03_replay_live_journal(kiln):
    _cube(kiln)
    kiln.op({"op": "color", "albedo": [0.8, 0.2, 0.1]})
    data = kiln.op({"op": "prov_replay"})["data"]
    assert data["source"] == "journal"
    assert data["identical"] is True
    assert data["replayed"] == 3
    assert data["live"]["meshes"][0]["name"] == "Cube"
    assert data["live"] == data["replayed_scene"]


def test_c03_replay_from_embedded_recipe(kiln, tmp_path):
    _cube(kiln)
    kiln.op({"op": "prov_seed", "seed": 99})
    kiln.op({"op": "prov_recipe", "embed": True})
    out = tmp_path / "asset.glb"
    kiln.export(str(out))
    kiln.op({"op": "new"})
    data = kiln.op({"op": "prov_replay", "path": str(out)})["data"]
    assert data["source"] == "file"
    assert data["identical"] is True
    assert data["meshes"][0]["name"] == "Cube"
    assert data["meshes"][0]["match"] is True


def test_c03_replay_without_recipe_fails(kiln, tmp_path):
    _cube(kiln)
    out = tmp_path / "plain.glb"
    kiln.export(str(out))
    with pytest.raises(OpFailed, match="no embedded recipe"):
        kiln.op({"op": "prov_replay", "path": str(out)})


# ---------------------------------------------------------------------------
# C06 RNG isolation, C07 determinism check, C08 cross-machine.
# ---------------------------------------------------------------------------


def test_c06_rng_streams_are_independent(kiln):
    _cube(kiln)
    a = kiln.op({"op": "prov_rng_isolation", "stream": "hero", "count": 8})["data"]
    b = kiln.op({"op": "prov_rng_isolation", "stream": "hero", "count": 8})["data"]
    assert a["draws"] == b["draws"], "same stream + offset gives the same draws"
    c = kiln.op({"op": "prov_rng_isolation", "stream": "villain", "count": 8})["data"]
    assert a["draws"] != c["draws"], "different streams give different draws"
    assert all(0.0 <= d < 1.0 for d in a["draws"])


def test_c06_rng_offset_continues_the_stream(kiln):
    _cube(kiln)
    full = kiln.op({"op": "prov_rng_isolation", "stream": "hero", "count": 8})["data"]["draws"]
    first = kiln.op({"op": "prov_rng_isolation", "stream": "hero", "count": 4,
                     "offset": 0})["data"]["draws"]
    rest = kiln.op({"op": "prov_rng_isolation", "stream": "hero", "count": 4,
                    "offset": 4})["data"]["draws"]
    assert first + rest == full


def test_c06_rng_seed_changes_the_draws(kiln):
    _cube(kiln)
    before = kiln.op({"op": "prov_rng_isolation", "stream": "hero", "count": 4})["data"]
    assert before["master_seed_set"] is False
    kiln.op({"op": "prov_seed", "seed": 42})
    after = kiln.op({"op": "prov_rng_isolation", "stream": "hero", "count": 4})["data"]
    assert after["master_seed_set"] is True
    assert before["draws"] != after["draws"]


def test_c07_determinism_check_files(kiln, tmp_path):
    _cube(kiln)
    a = tmp_path / "a.glb"
    b = tmp_path / "b.glb"
    kiln.export(str(a))
    kiln.export(str(b))
    data = kiln.op({"op": "prov_determinism_check", "a": str(a), "b": str(b)})["data"]
    assert data["identical"] is True
    assert data["first_diff"] is None
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball"})
    kiln.export(str(b))
    data = kiln.op({"op": "prov_determinism_check", "a": str(a), "b": str(b)})["data"]
    assert data["identical"] is False
    assert isinstance(data["first_diff"], int)


def test_c07_determinism_check_build(kiln):
    _cube(kiln)
    kiln.op({"op": "color", "albedo": [0.8, 0.2, 0.1]})
    data = kiln.op({"op": "prov_determinism_check", "build": True})["data"]
    assert data["mode"] == "build"
    assert data["identical"] is True
    assert data["bytes"] > 0


def test_c08_cross_machine_safe_after_seed(kiln):
    kiln.op({"op": "new"})
    data = kiln.op({"op": "prov_cross_machine"})["data"]
    assert data["cross_machine_safe"] is False
    assert any(c["name"] == "seed_fixed" and not c["pass"] for c in data["checks"])
    assert "does not run on another machine" in data["note"]
    _cube(kiln)
    kiln.op({"op": "prov_seed", "seed": 5})
    data = kiln.op({"op": "prov_cross_machine"})["data"]
    assert data["cross_machine_safe"] is True
    assert all(c["pass"] for c in data["checks"])


# ---------------------------------------------------------------------------
# C09 vertex lineage, C10 scene graph lineage, C14 edit chain.
# ---------------------------------------------------------------------------


def test_c09_vertex_lineage_cube(kiln):
    _cube(kiln)
    data = kiln.op({"op": "prov_vertex_lineage"})["data"]
    mesh = data["meshes"]["Cube"]
    assert mesh["vertices"] == 8
    assert mesh["lineage"] == [1] * 8, "every vertex comes from the create (journal entry 1)"
    assert mesh["ops"] == {"1": "create"}
    assert mesh["remapped_at"] == []


def test_c09_translate_does_not_reattribute(kiln):
    _cube(kiln)
    kiln.op({"op": "translate", "delta": [1, 0, 0]})
    data = kiln.op({"op": "prov_vertex_lineage"})["data"]
    mesh = data["meshes"]["Cube"]
    assert mesh["lineage"] == [1] * 8, "a node transform moves no mesh positions"


def test_c09_decimate_remaps_and_says_so(kiln):
    _cube(kiln)
    kiln.op({"op": "decimate", "ratio": 0.5})
    data = kiln.op({"op": "prov_vertex_lineage"})["data"]
    mesh = data["meshes"]["Cube"]
    assert mesh["remapped_at"] == [2], "the decimate is the remapping op"
    assert "remap" in data["method"]


def test_c10_scene_graph_lineage_prompt_to_mesh(kiln):
    kiln.op({"op": "new"})
    compiled = _compile(kiln, "a red cube next to a blue sphere")
    _run_plan(kiln, compiled)
    data = kiln.op({"op": "prov_scene_graph_lineage"})["data"]
    assert data["has_prompt"] is True
    ids = {n["id"] for n in data["nodes"]}
    assert "prompt" in ids
    assert "node:Cube" in ids
    assert "mesh:Cube" in ids
    assert "node:Sphere" in ids
    assert "mesh:Sphere" in ids
    edges = {(e["from"], e["to"], e["kind"]) for e in data["edges"]}
    assert ("prompt", "plan:0", "compiles") in edges
    assert any(to == "node:Cube" and kind == "creates" for _, to, kind in edges)
    assert ("node:Cube", "mesh:Cube", "holds") in edges


def test_c14_lineage_through_edit(kiln):
    _cube(kiln)
    kiln.op({"op": "translate", "target": "Cube", "delta": [1, 0, 0]})
    kiln.op({"op": "color", "target": "Cube", "albedo": [0.8, 0.2, 0.1]})
    data = kiln.op({"op": "prov_lineage_through_edit", "mesh": "Cube"})["data"]
    assert data["origin_op"]["kind"] == "create"
    assert data["origin_op"]["index"] == 1
    assert [e["kind"] for e in data["edits"]] == ["create", "translate", "color"]
    with pytest.raises(OpFailed, match="no mesh named"):
        kiln.op({"op": "prov_lineage_through_edit", "mesh": "Missing"})


# ---------------------------------------------------------------------------
# C11 change journal, C12 rebuild verify, C13 tamper detect.
# ---------------------------------------------------------------------------


def test_c11_change_journal_annotate(kiln):
    _cube(kiln)
    data = kiln.op({"op": "prov_change_journal"})["data"]
    assert data["count"] == 2
    assert data["entries"][1]["op"]["op"] == "create"
    assert data["entries"][1]["actor"] == "agent"
    assert data["entries"][1]["actor_source"] == "default"
    ann = kiln.op({"op": "prov_change_journal", "annotate": {
        "journal_index": 1, "actor": "human", "reason": "client asked for a cube",
    }})["data"]["annotation"]
    assert ann["actor"] == "human"
    data = kiln.op({"op": "prov_change_journal"})["data"]
    assert data["entries"][1]["annotations"][0]["reason"] == "client asked for a cube"
    with pytest.raises(OpFailed, match="out of range"):
        kiln.op({"op": "prov_change_journal", "annotate": {
            "journal_index": 99, "actor": "human", "reason": "x",
        }})


def test_c11_change_journal_explicit_actor(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box",
             "actor": "human", "reason": "modelled by hand"})
    data = kiln.op({"op": "prov_change_journal"})["data"]
    assert data["entries"][1]["actor"] == "human"
    assert data["entries"][1]["actor_source"] == "explicit"
    assert data["entries"][1]["reason"] == "modelled by hand"


def test_c12_rebuild_verify_against_live_export(kiln):
    _cube(kiln)
    kiln.op({"op": "color", "albedo": [0.8, 0.2, 0.1]})
    data = kiln.op({"op": "prov_rebuild_verify"})["data"]
    assert data["identical"] is True
    assert data["reference"] == "live export"


def test_c12_rebuild_verify_against_reference_file(kiln, tmp_path):
    _cube(kiln)
    ref = tmp_path / "ref.glb"
    kiln.export(str(ref))
    data = kiln.op({"op": "prov_rebuild_verify", "path": str(ref)})["data"]
    assert data["identical"] is True
    assert data["reference"] == "file"
    kiln.op({"op": "decimate", "ratio": 0.5})
    data = kiln.op({"op": "prov_rebuild_verify", "path": str(ref)})["data"]
    assert data["identical"] is False
    assert isinstance(data["first_diff"], int)


def test_c13_tamper_detect_clean_then_changed(kiln):
    _cube(kiln)
    stored = kiln.op({"op": "prov_tamper_detect", "store": True})["data"]
    assert stored["stored"] is True
    data = kiln.op({"op": "prov_tamper_detect"})["data"]
    assert data["tampered"] is False
    assert data["changed"] == []
    kiln.op({"op": "decimate", "ratio": 0.5})
    data = kiln.op({"op": "prov_tamper_detect"})["data"]
    assert data["tampered"] is True
    assert any(c["mesh"] == "Cube" and c["field"] == "geometry_hash" for c in data["changed"])


def test_c13_tamper_detect_needs_baseline(kiln):
    _cube(kiln)
    with pytest.raises(OpFailed, match="no stored manifest"):
        kiln.op({"op": "prov_tamper_detect"})


# ---------------------------------------------------------------------------
# C15 semantic diff, C16 intent diff.
# ---------------------------------------------------------------------------


def test_c15_semantic_diff_added_then_changed(kiln):
    # Every prov op journals itself, so the diffs are read after all
    # the build ops ran: the indices below are stable only because no
    # op runs between the setup and the two reads.
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Cube"})
    kiln.op({"op": "decimate", "ratio": 0.5})
    data = kiln.op({"op": "prov_semantic_diff", "from": 1, "to": 2})["data"]
    assert data["changed_count"] == 1
    assert data["meshes"][0]["meaning"] == "added"
    assert data["meshes"][0]["faces"] == 12
    data = kiln.op({"op": "prov_semantic_diff", "from": 2, "to": 3})["data"]
    assert data["changed_count"] == 1
    assert data["meshes"][0]["meaning"] == "geometry changed"
    assert data["meshes"][0]["faces_before"] == 12
    assert data["meshes"][0]["faces_after"] == 6
    assert {"kind": "decimate", "count": 1} in data["ops_between"]


def test_c16_intent_diff_human_vs_agent(kiln):
    kiln.op({"op": "new"})
    compiled = _compile(kiln, "a red cube next to a blue sphere")
    _run_plan(kiln, compiled)
    kiln.op({"op": "create", "primitive": "cube", "name": "HumanBox",
             "actor": "human", "reason": "client added one"})
    data = kiln.op({"op": "prov_intent_diff"})["data"]
    assert data["has_prompt"] is True
    assert len(data["human"]) == 1
    assert data["human"][0]["kind"] == "create"
    assert data["human"][0]["source"] == "explicit actor"
    agent_kinds = [e["kind"] for e in data["agent"]]
    assert "create" in agent_kinds
    assert any(e["source"].startswith("intent plan step") for e in data["agent"])


# ---------------------------------------------------------------------------
# C17 braid commit + Python submission, C18 portable, C19 minimize,
# C20 honest origin.
# ---------------------------------------------------------------------------


def test_c17_braid_commit_chain_and_verify(kiln):
    _cube(kiln)
    first = kiln.op({"op": "prov_braid_commit"})["data"]
    assert first["submitted"] is False
    assert first["braid_payload"]["feature"] == "kilnz-lineage"
    assert first["braid_payload"]["content_hash"].startswith("fnv1a:")
    assert first["braid_payload"]["parent"] == ""
    assert first["commit"]["content"]["meshes"][0]["name"] == "Cube"
    second = kiln.op({"op": "prov_braid_commit"})["data"]
    assert second["braid_payload"]["parent"] == first["braid_payload"]["content_hash"]
    verified = kiln.op({"op": "prov_braid_commit", "verify": True})["data"]
    assert verified["verified"] is True
    assert verified["commits"] == 2
    assert verified["broken"] == []


def test_c17_python_submit_reports_honestly_when_braid_unbuilt(kiln):
    _cube(kiln)
    payload = kiln.op({"op": "prov_braid_commit"})["data"]["braid_payload"]
    assert braid_available() is False, "the braid extension is not built here"
    result = submit_lineage_commit(payload)
    assert result["submitted"] is False
    assert "not built" in result["reason"]
    assert "cid" not in result, "no CID is ever fabricated"


def test_c18_recipe_portable_plain_build(kiln):
    _cube(kiln)
    kiln.op({"op": "prov_seed", "seed": 3})
    data = kiln.op({"op": "prov_recipe_portable"})["data"]
    assert data["portable"] is True
    assert all(c["pass"] for c in data["checks"])
    assert data["file_ops"] == []


def test_c18_recipe_portable_flags_file_ops(kiln, tmp_path):
    _cube(kiln)
    kiln.op({"op": "export_obj", "path": str(tmp_path / "cube.obj")})
    data = kiln.op({"op": "prov_recipe_portable"})["data"]
    assert data["portable"] is False
    assert data["file_ops"][0]["op"] == "export_obj"
    assert any(c["name"] == "no_unportable_file_ops" and not c["pass"]
               for c in data["checks"])


def test_c19_recipe_minimize_keeps_only_the_create(kiln):
    _cube(kiln)
    kiln.op({"op": "translate", "delta": [1, 0, 0]})
    kiln.op({"op": "color", "albedo": [0.8, 0.2, 0.1]})
    data = kiln.op({"op": "prov_recipe_minimize"})["data"]
    assert data["original_count"] == 4
    assert data["minimal_count"] == 1
    assert data["kept"] == [1]
    assert data["kept_ops"][0]["op"] == "create"
    assert data["verified"] is True


def test_c20_honest_origin_generated_authored_imported(kiln):
    # The mesh takes its primitive's name (a cube node holds a mesh
    # called "Cube"), so a human cube next to the plan's cube would
    # share the mesh name "Cube" and the origins object could not
    # tell them apart. The test uses a sphere for the human mesh, so
    # the mesh names stay distinct; the derivation matches the
    # holding node's name ("HumanBall"), not the mesh name ("Sphere").
    kiln.op({"op": "new"})
    compiled = _compile(kiln, "a red cube")
    _run_plan(kiln, compiled)
    kiln.op({"op": "create", "primitive": "sphere", "name": "HumanBall",
             "actor": "human"})
    data = kiln.op({"op": "prov_honest_origin"})["data"]
    assert data["origins"]["Cube"] == "generated"
    assert data["origins"]["Sphere"] == "authored"


def test_c20_honest_origin_override(kiln):
    _cube(kiln)
    data = kiln.op({"op": "prov_honest_origin", "override": {
        "mesh": "Cube", "origin": "authored",
        "actor": "human", "reason": "modelled by hand",
    }})["data"]
    assert data["origin"] == "authored"
    origins = kiln.op({"op": "prov_honest_origin"})["data"]["origins"]
    assert origins["Cube"] == "authored", "the override wins over the derivation"
    with pytest.raises(OpFailed, match="must be generated, authored or imported"):
        kiln.op({"op": "prov_honest_origin", "override": {
            "mesh": "Cube", "origin": "stolen", "actor": "human", "reason": "x",
        }})


# ---------------------------------------------------------------------------
# Read-only prov ops push no undo step; storing prov ops push one.
# ---------------------------------------------------------------------------


def test_c_read_only_prov_ops_push_no_undo(kiln):
    _cube(kiln)
    kiln.op({"op": "prov_environment"})
    kiln.op({"op": "prov_recipe"})
    kiln.op({"op": "prov_vertex_lineage"})
    # Undo still reaches the create: no no-op undo steps were pushed.
    assert kiln.op({"op": "undo"})["message"] == "undo"
    assert "Cube" not in kiln.op({"op": "describe"})["message"]


def test_c_storing_prov_op_pushes_undo(kiln):
    _cube(kiln)
    kiln.op({"op": "prov_seed", "seed": 42})
    assert kiln.op({"op": "undo"})["message"] == "undo"
    assert kiln.op({"op": "prov_seed"})["data"]["has_seed"] is False


# ---------------------------------------------------------------------------
# Family A wart fix (slice 3): suite generated AFTER the plan runs.
# ---------------------------------------------------------------------------


def test_c_wart_suite_after_plan_scores_full(kiln):
    # Before this slice, generating the suite after the plan ran
    # rebuilt the plan against the live meshes, named Cube_2/Sphere_2
    # and scored 2/10. intent_to_tests now reuses the stored plan,
    # so the post-plan suite names the plan's meshes and scores 10/10.
    kiln.op({"op": "new"})
    compiled = _compile(kiln, "a red cube next to a blue sphere")
    _run_plan(kiln, compiled)
    kiln.op({"op": "intent_to_tests"})
    data = kiln.op({"op": "verify_spec_oracle_run"})["data"]
    assert data["passed"] == 10
    assert data["total"] == 10
    assert data["overall"] == pytest.approx(1.0)
