"""P17 slice 1: the brief-to-catalogue factory loop.

Every test measures something real: the inbox validates the brief
by compiling it (never by guessing), a run drives the real Family
A/B/E/F/J/L ops through the real dispatcher and records every
stage's verdict on the request, a failed gate quarantines instead
of shipping, the ground record is built from measured outcomes and
the next build demonstrably starts from the last build's best
seed, a neural stage stays assigned/waiting_for_worker (never
done) on this no-GPU host, pricing is caller-supplied plus a
registry-measured cost, and the video is a real MJPEG AVI filmed
from the shipped asset.

Result shapes in this file are the shapes the engine actually
returns (established by dumping live op outputs), not the shapes
first guessed when the tests were written.
"""
from __future__ import annotations

import hashlib
from pathlib import Path

import pytest

from mem20kilnz.errors import OpFailed

ROOT = Path(__file__).resolve().parent.parent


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


def _register(kiln, name="acme", model="acme-3d", vram=0, rate=0.5):
    """Register a provider with a mesh/text-to-3d model."""
    return kiln.op({"op": "gen_provider_registry", "action": "register",
                    "name": name, "licence": "apache-2.0", "vram_gb": vram,
                    "formats": ["glb"], "rate_usd_per_gpu_s": rate,
                    "models": [{"name": model, "vram_gb": vram,
                                "licence": "apache-2.0", "formats": ["glb"],
                                "rate_usd_per_gpu_s": rate,
                                "modalities": ["mesh", "text-to-3d"]}]})["data"]


# Submit validation.
# ---------------------------------------------------------------------------


def test_submit_validates_brief(kiln):
    with pytest.raises(OpFailed):
        kiln.op({"op": "factory_submit", "brief": ""})
    with pytest.raises(OpFailed):
        kiln.op({"op": "factory_submit", "brief": "hello there"})
    data = _submit(kiln, "a red cube")
    assert data["id"] == "fac-1"
    req = data["request"]
    assert req["status"] == "queued"
    assert req["target_engine"] == "generic"
    assert req["brief"] == "a red cube"


def test_submit_validates_engine_and_provider(kiln):
    with pytest.raises(OpFailed):
        _submit(kiln, "a red cube", target_engine="maya")
    with pytest.raises(OpFailed):
        _submit(kiln, "a red cube", provider="acme", model="acme-3d")
    with pytest.raises(OpFailed):
        _submit(kiln, "a red cube", constraints={"max_tris": -1})
    with pytest.raises(OpFailed):
        _submit(kiln, "a red cube", price_usd=-5)
    data = _submit(kiln, "a red cube", target_engine="godot", price_usd=12.5)
    assert data["request"]["target_engine"] == "godot"
    assert data["request"]["price_usd"] == 12.5


# Inbox lifecycle.
# ---------------------------------------------------------------------------


def test_queue_order_and_cancel(kiln):
    _submit(kiln, "a red cube")
    _submit(kiln, "a blue sphere")
    q = kiln.op({"op": "factory_queue"})["data"]
    assert [r["id"] for r in q["requests"]] == ["fac-1", "fac-2"]
    assert q["next"] == "fac-1"
    cancelled = kiln.op({"op": "factory_cancel", "id": "fac-1"})["data"]
    assert cancelled["request"]["status"] == "cancelled"
    q = kiln.op({"op": "factory_queue"})["data"]
    assert q["next"] == "fac-2"
    with pytest.raises(OpFailed):
        kiln.op({"op": "factory_cancel", "id": "fac-1"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "factory_status", "id": "fac-99"})


# The full pipeline: ship.
# ---------------------------------------------------------------------------


def test_run_ships_red_cube(kiln):
    data = _submit(kiln, "a red cube", source="zcorpse",
                   constraints={"max_tris": 5000}, price_usd=12.5)
    rid = data["id"]
    out = _run(kiln, rid)
    req = out["request"]
    assert req["status"] == "shipped"
    assert _stages(req) == ["quota", "neural", "intent", "generate", "placement",
                            "verify", "gate", "catalogue", "bundle", "ground"]
    assert req["verdicts"]["neural"]["status"] == "skipped"
    gen = req["verdicts"]["generate"]
    assert gen["asset"] == "Cube"
    assert gen["asset_triangles"] == 12
    assert 0.0 < gen["best_fitness"] <= 1.0
    ver = req["verdicts"]["verify"]
    assert 0.0 < ver["fidelity"] <= 1.0
    assert ver["divergence"] == 0.0
    assert req["verdicts"]["gate"]["verdict"] == "pass"
    assert req["bundle_id"] == "bundle-" + rid
    assert req["price_usd"] == 12.5
    # No provider named, so there is no cost basis — null, not a
    # made-up number.
    assert req["cost_usd"] is None
    # The asset is catalogued and the bundle verifies against the
    # live scene.
    cat = kiln.op({"op": "mem_catalog", "action": "get", "name": rid})["data"]
    assert cat["target"] == "Cube"
    assert cat["triangles"] == 12
    bundle = kiln.op({"op": "mem_release_bundle", "action": "verify",
                      "id": "bundle-" + rid})["data"]
    assert bundle["verified"] is True
    # The ground learned from the measured build.
    ground = kiln.op({"op": "factory_ground"})["data"]
    assert ground["builds"] == 1
    assert ground["mean_fidelity"] == ver["fidelity"]
    assert ground["mean_divergence"] == 0.0
    assert ground["gate_pass_rate"] == 1.0


def test_run_without_id_runs_next_queued(kiln):
    _submit(kiln, "a red cube")
    out = _run(kiln)
    assert out["request"]["status"] == "shipped"
    with pytest.raises(OpFailed):
        _run(kiln)


# Ground feeds the next build.
# ---------------------------------------------------------------------------


def test_ground_feeds_next_build(kiln):
    first = _submit(kiln, "a red cube")
    out1 = _run(kiln, first["id"])
    best_seed = out1["request"]["verdicts"]["generate"]["best_seed"]
    second = _submit(kiln, "a blue cube")
    out2 = _run(kiln, second["id"])
    # Slice 2 placement: the second cube is laid out on the next
    # grid cell instead of landing on the first one's origin, and
    # its engine-uniquified `Cube.001` name is sanitized to
    # `Cube001` so the gate's naming convention passes. Both ship.
    assert out2["request"]["status"] == "shipped"
    assert out2["request"]["verdicts"]["generate"]["asset"] == "Cube001"
    # Cell (1, 0): the step is the cube's jittered width + 1 m, so
    # the offset is ~2 m in x, exactly 0 in y/z.
    assert out2["request"]["placement"]["cell"] == [1, 0]
    off = out2["request"]["placement"]["offset"]
    assert 1.9 < off[0] < 2.1 and off[1] == 0 and off[2] == 0
    assert out2["request"]["placement"]["renamed"] == {"Cube.001": "Cube001"}
    gate = out2["request"]["verdicts"]["gate"]
    assert gate["verdict"] == "pass"
    assert not any(f["code"] == "interpenetration" for f in gate["findings"])
    assert not any(f["code"] == "naming_violation" for f in gate["findings"])
    # The ground still learned from both builds, and the second
    # build demonstrably started from the first build's best seed.
    applied = out2["request"]["ground_applied"]
    assert applied["seeds"][0] == best_seed
    assert applied["candidate_count"] in (8, 12)
    ground = kiln.op({"op": "factory_ground"})["data"]
    assert ground["builds"] == 2
    assert "cube" in ground["by_shape"]
    assert ground["by_shape"]["cube"]["builds"] == 2
    assert ground["by_shape"]["cube"]["last_best_seed"] == \
        out2["request"]["verdicts"]["generate"]["best_seed"]


# The full pipeline: quarantine.
# ---------------------------------------------------------------------------


def test_run_quarantines_over_budget(kiln):
    data = _submit(kiln, "a red sphere", constraints={"max_tris": 10})
    rid = data["id"]
    out = _run(kiln, rid)
    req = out["request"]
    assert req["status"] == "quarantined"
    assert req["verdicts"]["gate"]["verdict"] == "fail"
    assert req["verdicts"]["gate"]["counts"]["fail"] >= 1
    assert req["bundle_id"] is None
    # Nothing shipped: no catalogue entry, no bundle.
    with pytest.raises(OpFailed):
        kiln.op({"op": "mem_catalog", "action": "get", "name": rid})
    # The failure is quarantined in Family L with its class, and the
    # ground still learned from the build.
    quar = kiln.op({"op": "gen_quarantine_class", "action": "list"})["data"]
    assert quar["count"] >= 1
    assert quar["quarantine"][-1]["class"] == "E_VALIDATION"
    ground = kiln.op({"op": "factory_ground"})["data"]
    assert ground["builds"] == 1
    assert ground["gate_pass_rate"] == 0.0


def test_run_refuses_over_quota(kiln):
    kiln.op({"op": "mem_quota", "action": "set", "agent": "zcorpse",
             "max_assets": 0, "max_triangles": 5})
    data = _submit(kiln, "a red cube", source="zcorpse",
                   constraints={"max_tris": 5000})
    with pytest.raises(OpFailed):
        _run(kiln, data["id"])
    # Refused before any work: the request stays queued, retryable,
    # and nothing was built.
    assert _status(kiln, data["id"])["status"] == "queued"
    assert kiln.node_names() == []


# Neural stays gated, never faked.
# ---------------------------------------------------------------------------


def test_neural_waits_for_worker(kiln):
    _register(kiln, vram=0)
    data = _submit(kiln, "a red cube", provider="acme", model="acme-3d")
    rid = data["id"]
    neural = kiln.op({"op": "factory_neural", "id": rid})["data"]["neural"]
    assert neural["status"] == "waiting_for_worker"
    assert neural["status"] != "done"
    assert neural["job_id"]
    out = _run(kiln, rid)
    assert out["request"]["status"] == "shipped"
    assert out["request"]["verdicts"]["neural"]["status"] == "waiting_for_worker"


def test_neural_preflight_refuses_gpu(kiln):
    _register(kiln, vram=8)
    data = _submit(kiln, "a red cube", provider="acme", model="acme-3d")
    neural = kiln.op({"op": "factory_neural", "id": data["id"]})["data"]["neural"]
    assert neural["status"] == "waiting_for_worker"
    assert "GPU" in neural["reason"]


# Pricing.
# ---------------------------------------------------------------------------


def test_factory_cost_from_registry(kiln):
    _register(kiln, rate=0.5)
    data = _submit(kiln, "a red cube", provider="acme", model="acme-3d",
                   constraints={"max_tris": 2000})
    cost = kiln.op({"op": "factory_cost", "id": data["id"]})["data"]
    # gpu_seconds = 2000/1000*0.6 = 1.2; cost = 1.2 * 0.5 = 0.6.
    assert cost["cost_usd"] == pytest.approx(0.6)
    assert cost["gpu_seconds"] == pytest.approx(1.2)
    plain = _submit(kiln, "a blue sphere")
    nocost = kiln.op({"op": "factory_cost", "id": plain["id"]})["data"]
    assert nocost["cost_usd"] is None


def test_run_records_measured_cost(kiln):
    _register(kiln, rate=0.5)
    data = _submit(kiln, "a red cube", provider="acme", model="acme-3d",
                   constraints={"max_tris": 5000}, price_usd=3.0)
    out = _run(kiln, data["id"])
    req = out["request"]
    assert req["status"] == "shipped"
    # 12 triangles: 12/1000*0.6 = 0.0072 GPU-s; * 0.5 = 0.0036 USD.
    assert req["cost_usd"] == pytest.approx(0.0036)
    assert req["price_usd"] == 3.0


# 3D-to-video.
# ---------------------------------------------------------------------------


def test_factory_video_films_shipped_asset(kiln, tmp_path):
    data = _submit(kiln, "a red cube", constraints={"max_tris": 5000})
    _run(kiln, data["id"])
    avi = tmp_path / "shot.avi"
    video = kiln.op({"op": "factory_video", "id": data["id"],
                     "path": str(avi), "frames": 8, "fps": 8})["data"]["video"]
    assert avi.exists()
    assert video["bytes"] == avi.stat().st_size
    assert video["bytes"] > 0
    assert video["frames"] == 8
    assert video["codec"] == "MJPG in AVI"
    assert video["sha256"] == _sha256(avi)
    assert video["covered_frames"] == 8
    req = _status(kiln, data["id"])
    assert req["video"]["path"] == str(avi)
    assert "video" in _stages(req)
    lineage = kiln.op({"op": "gen_stage_lineage", "action": "trace",
                       "artifact": str(avi)})["data"]
    assert lineage["hops"] == 1
    assert lineage["chain"][0]["stage"] == "factory_video"
    assert lineage["chain"][0]["parent"] == "bundle-" + data["id"]


def test_factory_video_refuses_unshipped(kiln, tmp_path):
    data = _submit(kiln, "a red cube")
    with pytest.raises(OpFailed):
        kiln.op({"op": "factory_video", "id": data["id"],
                 "path": str(tmp_path / "shot.avi")})


# Report, determinism, persistence.
# ---------------------------------------------------------------------------


def test_factory_report(kiln):
    shipped = _submit(kiln, "a red cube", constraints={"max_tris": 5000},
                      price_usd=12.5)
    _run(kiln, shipped["id"])
    over = _submit(kiln, "a red sphere", constraints={"max_tris": 10})
    _run(kiln, over["id"])
    cancelled = _submit(kiln, "a blue cube")
    kiln.op({"op": "factory_cancel", "id": cancelled["id"]})
    report = kiln.op({"op": "factory_report"})["data"]
    assert report["counts"]["shipped"] == 1
    assert report["counts"]["quarantined"] == 1
    assert report["counts"]["cancelled"] == 1
    assert report["total_price_usd"] == 12.5
    assert len(report["shipped"]) == 1
    assert report["shipped"][0]["bundle_id"] == "bundle-" + shipped["id"]
    assert report["ground"]["builds"] == 2


def test_factory_run_export_deterministic(kiln, tmp_path):
    data = _submit(kiln, "a red cube", constraints={"max_tris": 5000})
    _run(kiln, data["id"])
    hashes = set()
    for i in range(3):
        path = tmp_path / f"asset_{i}.glb"
        kiln.export(str(path))
        hashes.add(_sha256(path))
    assert len(hashes) == 1


def test_factory_state_round_trips_save_load(kiln, tmp_path):
    data = _submit(kiln, "a red cube", constraints={"max_tris": 5000},
                   price_usd=7.0)
    _run(kiln, data["id"])
    scene = tmp_path / "factory.kiln.json"
    kiln.save(str(scene))
    kiln.reset()
    assert kiln.op({"op": "factory_queue"})["data"]["count"] == 0
    kiln.open(str(scene))
    req = _status(kiln, data["id"])
    assert req["status"] == "shipped"
    assert req["price_usd"] == 7.0
    ground = kiln.op({"op": "factory_ground"})["data"]
    assert ground["builds"] == 1
