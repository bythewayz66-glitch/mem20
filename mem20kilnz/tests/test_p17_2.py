"""P17 slice 2: per-request placement, factory retry, game-test feedback
into kilnz_ground, multi-request batch runs, and video-engine shots.

Every test measures something real: a queue of single-object briefs
all ships because each run is laid out on the next free grid cell
(and a repeated name is sanitized so the gate's naming convention
passes); a quarantined request can be retried and the retry count is
capped at 3; a game-test result (pass/fail as reported, plus measured
triangles and a fresh gate run) feeds kilnz_ground the same
deterministic way fidelity does, so a shape word that keeps failing
in the game raises the next build's candidate count to 12; a batch
runs every queued request and a failure in one never aborts the
others; and a shipped, filmed asset packages as a mem20videoz shot
whose plan validates against the video engine's real schema and
whose status is `ready_for_video_engine` — never a claim the engine
ran it.

Result shapes in this file are the shapes the engine actually
returns (established by dumping live op outputs), not the shapes
first guessed when the tests were written.
"""
from __future__ import annotations

import hashlib
import json
import sys
from pathlib import Path

import pytest

from mem20kilnz.errors import OpFailed

ROOT = Path(__file__).resolve().parent.parent
REPO = ROOT.parent
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))


def _sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def _submit(kiln, brief="a red cube", **kw):
    op = {"op": "factory_submit", "brief": brief}
    op.update(kw)
    return kiln.op(op)["data"]


def _run(kiln, rid=None):
    op = {"op": "factory_run"}
    if rid is not None:
        op["id"] = rid
    return kiln.op(op)["data"]


def _status(kiln, rid):
    return kiln.op({"op": "factory_status", "id": rid})["data"]["request"]


def _stages(req):
    return [s["stage"] for s in req["stages"]]


def _translations(kiln):
    desc = kiln.describe()
    if isinstance(desc, str):
        desc = json.loads(desc)
    return {n["name"]: n["t"] for n in desc["nodes"] if n["type"] == "mesh"}


# Per-request placement.
# ---------------------------------------------------------------------------


def test_placement_queue_of_three_ships(kiln):
    ids = [
        _submit(kiln, "a red cube", constraints={"max_tris": 5000})["id"],
        _submit(kiln, "a blue sphere", constraints={"max_tris": 5000})["id"],
        _submit(kiln, "a green cube", constraints={"max_tris": 5000})["id"],
    ]
    reqs = [_run(kiln, rid)["request"] for rid in ids]
    assert [r["status"] for r in reqs] == ["shipped", "shipped", "shipped"]
    # The engine uniquifies repeated names (Cube.001); the factory
    # sanitizes them before the gate, so all three pass naming.
    assert reqs[0]["verdicts"]["generate"]["asset"] == "Cube"
    assert reqs[1]["verdicts"]["generate"]["asset"] == "Sphere"
    assert reqs[2]["verdicts"]["generate"]["asset"] == "Cube001"
    assert reqs[2]["placement"]["renamed"] == {"Cube.001": "Cube001"}
    # Row-major grid cells, offsets strictly increasing in x, flat.
    assert [r["placement"]["cell"] for r in reqs] == [[0, 0], [1, 0], [2, 0]]
    offs = [r["placement"]["offset"] for r in reqs]
    assert offs[0] == [0, 0, 0]
    assert offs[0][0] < offs[1][0] < offs[2][0]
    assert all(o[1] == 0 and o[2] == 0 for o in offs)
    # The nodes really moved: describe reports each node's
    # translation, and the differences between nodes equal the
    # differences between the placement offsets exactly — the
    # plan's own base translation (same for every object, about
    # [0.42, 0.51, 0.06]) cancels out in the difference.
    trans = _translations(kiln)
    assets = [req["verdicts"]["generate"]["asset"] for req in reqs]
    base = trans[assets[0]]
    for asset, off in zip(assets, offs):
        t = trans[asset]
        assert abs((t[0] - base[0]) - (off[0] - offs[0][0])) < 1e-6
        assert abs((t[1] - base[1]) - (off[1] - offs[0][1])) < 1e-6
        assert abs((t[2] - base[2]) - (off[2] - offs[0][2])) < 1e-6
    # No interpenetration anywhere, in any gate verdict.
    for req in reqs:
        gate = req["verdicts"]["gate"]
        assert gate["verdict"] == "pass"
        assert not any(f["code"] == "interpenetration" for f in gate["findings"])
        assert not any(f["code"] == "naming_violation" for f in gate["findings"])
    assert "placement" in _stages(reqs[0])
    ground = kiln.op({"op": "factory_ground"})["data"]
    assert ground["builds"] == 3


def test_placement_multi_object_brief_moves_as_one_group(kiln):
    first = _submit(kiln, "a red cube", constraints={"max_tris": 5000})
    _run(kiln, first["id"])
    second = _submit(kiln, "a blue cube next to a green sphere",
                     constraints={"max_tris": 5000})
    out = _run(kiln, second["id"])
    req = out["request"]
    assert req["status"] == "shipped"
    # Both objects of the brief moved together: the placement
    # record names both nodes, both sit right of the first cube,
    # and they are not on top of each other.
    nodes = req["placement"]["nodes"]
    assert len(nodes) == 2
    trans = _translations(kiln)
    xs = sorted(trans[n][0] for n in nodes)
    assert xs[0] > 1.0
    assert xs[1] - xs[0] > 0.5
    assert req["verdicts"]["gate"]["verdict"] == "pass"


# Factory retry.
# ---------------------------------------------------------------------------


def test_retry_quarantined_then_cap(kiln):
    data = _submit(kiln, "a red sphere", constraints={"max_tris": 10})
    rid = data["id"]
    out = _run(kiln, rid)
    assert out["request"]["status"] == "quarantined"
    assert out["request"]["retries"] == 0
    assert out["request"]["attempts"] == 1
    # Three retries, each a fresh full run that quarantines again
    # (the budget is on the request, so the outcome cannot change
    # without new information); the fourth is refused by the cap.
    for expected_retry in (1, 2, 3):
        out = kiln.op({"op": "factory_retry", "id": rid})["data"]
        req = out["request"]
        assert req["status"] == "quarantined"
        assert req["retries"] == expected_retry
        assert req["attempts"] == expected_retry + 1
        assert "retry" in _stages(req)
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "factory_retry", "id": rid})
    assert "3 times" in str(exc.value)
    req = _status(kiln, rid)
    assert req["status"] == "quarantined"
    assert req["retries"] == 3


def test_retry_refuses_other_states(kiln):
    shipped = _submit(kiln, "a red cube", constraints={"max_tris": 5000})
    _run(kiln, shipped["id"])
    with pytest.raises(OpFailed):
        kiln.op({"op": "factory_retry", "id": shipped["id"]})
    queued = _submit(kiln, "a blue cube")
    with pytest.raises(OpFailed):
        kiln.op({"op": "factory_retry", "id": queued["id"]})
    with pytest.raises(OpFailed):
        kiln.op({"op": "factory_retry", "id": "fac-99"})


# Game-test feedback into kilnz_ground.
# ---------------------------------------------------------------------------


def test_gametest_feeds_ground(kiln):
    first = _submit(kiln, "a red cube", constraints={"max_tris": 5000})
    _run(kiln, first["id"])
    gt = kiln.op({"op": "factory_gametest", "id": first["id"],
                  "result": "pass", "load": "loaded_in_godot",
                  "triangles": 12})["data"]["game_test"]
    assert gt["passed"] is True
    assert gt["triangles_measured"] == 12
    assert gt["triangles_reported"] == 12
    assert gt["triangle_mismatch"] is False
    assert gt["gate_verdict"] == "pass"
    assert gt["load"] == "loaded_in_godot"
    assert "gametest" in _stages(_status(kiln, first["id"]))
    ground = kiln.op({"op": "factory_ground"})["data"]
    assert ground["game_tests"] == 1
    assert ground["game_pass_rate"] == 1.0
    assert ground["by_shape"]["cube"]["game_tests"] == 1
    # Two failing game tests on the same shape word drop its pass
    # rate below 0.5, so the next build of that word tries more
    # candidates — the same deterministic rule fidelity uses.
    for brief in ("a blue cube", "a green cube"):
        data = _submit(kiln, brief, constraints={"max_tris": 5000})
        _run(kiln, data["id"])
        kiln.op({"op": "factory_gametest", "id": data["id"],
                 "result": "fail", "load": "loaded_in_godot",
                 "notes": "feet clip through the floor in play"})
    ground = kiln.op({"op": "factory_ground"})["data"]
    assert ground["game_tests"] == 3
    assert ground["game_pass_rate"] == pytest.approx(1 / 3)
    assert ground["by_shape"]["cube"]["game_pass_rate"] == pytest.approx(1 / 3)
    fourth = _submit(kiln, "a yellow cube", constraints={"max_tris": 5000})
    out = _run(kiln, fourth["id"])
    assert out["request"]["status"] == "shipped"
    applied = out["request"]["ground_applied"]
    assert applied["candidate_count"] == 12
    assert any("game-test" in r for r in applied["reasons"])
    # A caller-reported triangle count that disagrees with the
    # live mesh is recorded as a mismatch, not trusted over the
    # measurement.
    gt = kiln.op({"op": "factory_gametest", "id": fourth["id"],
                  "result": "pass", "triangles": 999})["data"]["game_test"]
    assert gt["triangles_measured"] == 12
    assert gt["triangles_reported"] == 999
    assert gt["triangle_mismatch"] is True


def test_gametest_refuses_unshipped_and_bad_result(kiln):
    queued = _submit(kiln, "a red cube")
    with pytest.raises(OpFailed):
        kiln.op({"op": "factory_gametest", "id": queued["id"], "result": "pass"})
    shipped = _submit(kiln, "a blue cube", constraints={"max_tris": 5000})
    _run(kiln, shipped["id"])
    with pytest.raises(OpFailed):
        kiln.op({"op": "factory_gametest", "id": shipped["id"], "result": "maybe"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "factory_gametest", "id": shipped["id"],
                 "result": "pass", "triangles": -1})
    with pytest.raises(OpFailed):
        kiln.op({"op": "factory_gametest", "id": "fac-99", "result": "pass"})


# Multi-request batch runs.
# ---------------------------------------------------------------------------


def test_batch_runs_all_and_survives_failure(kiln):
    good1 = _submit(kiln, "a red cube", constraints={"max_tris": 5000})
    bad = _submit(kiln, "a red sphere", constraints={"max_tris": 10})
    good2 = _submit(kiln, "a blue cube", constraints={"max_tris": 5000})
    batch = kiln.op({"op": "factory_batch"})["data"]
    summary = batch["summary"]
    assert summary == {"total": 3, "shipped": 2, "quarantined": 1,
                       "failed": 0, "skipped": 0}
    by_id = {r["id"]: r for r in batch["results"]}
    assert by_id[good1["id"]]["status"] == "shipped"
    assert by_id[bad["id"]]["status"] == "quarantined"
    # The failure in the middle never aborted the batch: the third
    # request still shipped.
    assert by_id[good2["id"]]["status"] == "shipped"
    assert _status(kiln, good2["id"])["status"] == "shipped"
    # Nothing left queued.
    with pytest.raises(OpFailed):
        kiln.op({"op": "factory_batch"})


def test_batch_with_explicit_ids_and_unknown(kiln):
    one = _submit(kiln, "a red cube", constraints={"max_tris": 5000})
    two = _submit(kiln, "a blue sphere", constraints={"max_tris": 5000})
    batch = kiln.op({"op": "factory_batch",
                     "ids": [two["id"], "fac-99", one["id"]]})["data"]
    assert batch["summary"] == {"total": 3, "shipped": 2, "quarantined": 0,
                                "failed": 0, "skipped": 1}
    by_id = {r["id"]: r for r in batch["results"]}
    assert by_id["fac-99"]["status"] == "unknown"
    assert by_id["fac-99"]["ok"] is False
    # Explicit ids run in the order given, not submission order.
    assert [r["id"] for r in batch["results"]] == [two["id"], "fac-99", one["id"]]


# Video-engine shots.
# ---------------------------------------------------------------------------


def test_shot_packages_video_engine_shot(kiln, tmp_path):
    from mem20videoz.mem20videoz.domain import validate_plan

    data = _submit(kiln, "a red cube", constraints={"max_tris": 5000})
    rid = data["id"]
    _run(kiln, rid)
    avi = tmp_path / "shot.avi"
    kiln.op({"op": "factory_video", "id": rid,
             "path": str(avi), "frames": 8, "fps": 8})
    plan_path = tmp_path / "shot.json"
    shot = kiln.op({"op": "factory_shot", "id": rid,
                    "path": str(plan_path)})["data"]["shot"]
    assert shot["status"] == "ready_for_video_engine"
    assert shot["engine"] == "mem20videoz"
    assert shot["asset"] == "Cube"
    assert shot["bundle_id"] == "bundle-" + rid
    assert shot["camera_path"] == "fac-video-" + rid
    assert shot["video"]["path"] == str(avi)
    assert shot["video"]["sha256"] == _sha256(avi)
    gpb = shot["gp_buffer"]
    assert gpb["path"] == str(plan_path) + ".gpbuffer"
    assert Path(gpb["path"]).exists()
    assert gpb["bytes"] > 0
    assert gpb["covered_pixels"] > 0
    # The plan file is real mem20videoz input: it validates
    # against the video engine's own schema.
    plan = json.loads(plan_path.read_text())
    validated = validate_plan(plan)
    assert validated["title"] == shot["plan"]["title"]
    assert validated["width"] == shot["plan"]["width"]
    assert validated["height"] == shot["plan"]["height"]
    assert validated["fps"] == shot["plan"]["fps"]
    assert validated["scenes"][0]["duration_s"] == shot["plan"]["duration_s"]
    assert validated["scenes"][0]["name"] == "Cube"
    req = _status(kiln, rid)
    assert req["shot"]["path"] == str(plan_path)
    assert "shot" in _stages(req)
    lineage = kiln.op({"op": "gen_stage_lineage", "action": "trace",
                       "artifact": str(plan_path)})["data"]
    assert lineage["hops"] == 1
    assert lineage["chain"][0]["stage"] == "factory_shot"
    assert lineage["chain"][0]["parent"] == "bundle-" + rid


def test_shot_refuses_unfilmed_and_unshipped(kiln, tmp_path):
    shipped = _submit(kiln, "a red cube", constraints={"max_tris": 5000})
    _run(kiln, shipped["id"])
    with pytest.raises(OpFailed):
        kiln.op({"op": "factory_shot", "id": shipped["id"],
                 "path": str(tmp_path / "shot.json")})
    queued = _submit(kiln, "a blue cube")
    with pytest.raises(OpFailed):
        kiln.op({"op": "factory_shot", "id": queued["id"],
                 "path": str(tmp_path / "shot.json")})
    with pytest.raises(OpFailed):
        kiln.op({"op": "factory_shot", "id": "fac-99",
                 "path": str(tmp_path / "shot.json")})


# Batch determinism.
# ---------------------------------------------------------------------------


def test_batch_export_deterministic(kiln, tmp_path):
    _submit(kiln, "a red cube", constraints={"max_tris": 5000})
    _submit(kiln, "a blue cube", constraints={"max_tris": 5000})
    batch = kiln.op({"op": "factory_batch"})["data"]
    assert batch["summary"]["shipped"] == 2
    hashes = set()
    for i in range(3):
        path = tmp_path / f"batch_{i}.glb"
        kiln.export(str(path))
        hashes.add(_sha256(path))
    assert len(hashes) == 1
