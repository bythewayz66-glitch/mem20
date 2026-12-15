"""Family L: the generative pipeline layer (P13 slice 12).

Every test measures something real: the provider registry starts
empty and only holds caller-supplied entries, the preflight measures
this host, the licence gate refuses what it does not know, cost
estimates follow the documented formula to the cent, weight checks
are SHA-256 over real files, the pipeline graph runs Kilnz-native
stages for real and records neural stages as external (never
executed, never reported as generated), the latent is Kilnz's own
deterministic geometric latent (not a neural VAE), videos are real
MJPEG AVIs, hulls are carved from rendered silhouettes and measured
against the source by point-in-mesh, and hostile wrong-typed input
fails cleanly instead of terminating the engine.

Result shapes in this file are the shapes the engine actually
returns (established by dumping live op outputs), not the shapes
first guessed when the tests were written.

There is no neural model, no VAE and no GPU on this host, and no
test here asserts a generation happened: a neural job stays
``assigned`` or ``waiting_for_worker``, never ``done``.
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


def _register(kiln, name="acme", model="acme-3d", rate=0.5):
    """Register a provider with a mesh/text-to-3d model."""
    return kiln.op({"op": "gen_provider_registry", "action": "register",
                    "name": name, "licence": "apache-2.0", "vram_gb": 8,
                    "formats": ["glb"], "rate_usd_per_gpu_s": rate,
                    "models": [{"name": model, "vram_gb": 8,
                                "licence": "apache-2.0", "formats": ["glb"],
                                "rate_usd_per_gpu_s": rate,
                                "modalities": ["mesh", "text-to-3d"]}]})["data"]


def _red_cube(kiln):
    """A red cube built for real through the Family A plan."""
    plan = kiln.op({"op": "intent_compile", "brief": "a red cube"})["data"]["plan"]
    kiln.ops(plan["steps"])


def _cube(kiln, name="Cube"):
    kiln.op({"op": "create", "primitive": "cube", "name": name})
    return name


def _node_names(kiln):
    # describe returns its payload as a JSON string in "message";
    # the client's describe() parses it.
    return [n.get("name") for n in kiln.describe().get("nodes", [])]


# ---------------------------------------------------------------------------
# Registry.
# ---------------------------------------------------------------------------


def test_l_registry_family_l_built(kiln):
    status = kiln.op({"op": "p13_status"})["data"]
    assert status["novel"] == {"total": 255, "built": 255}
    assert status["built"] == 255
    assert status["families"]["H"] == {"total": 18, "built": 18, "novel": True}
    assert status["families"]["K"] == {"total": 10, "built": 10, "novel": True}
    assert status["families"]["L"] == {"total": 43, "built": 43, "novel": True}
    fam_l = kiln.op({"op": "p13_list", "family": "L"})["data"]
    assert fam_l["count"] == 43
    assert fam_l["built"] == 43
    assert [f["id"] for f in fam_l["features"]] == [
        "L%02d" % i for i in range(1, 44)
    ]


def test_l_op_surface_502(kiln):
    assert kiln.ping()["ops"] == 1192
    assert len(kiln.op_names()) == 1192
    names = kiln.op_names()
    for i in range(1, 44):
        assert ("gen_" + _L_OPS[i - 1]) in names


_L_OPS = [
    "provider_registry", "hardware_preflight", "licence_gate",
    "checkout_provenance", "revision_pin", "worker_dispatch",
    "capability_route", "cost_estimate", "weight_prefetch",
    "pipeline_graph", "stage_lineage", "cross_modal_verify",
    "degradation_report", "fallback_chain", "plan_dryrun",
    "gpu_budget", "batch_shard", "quarantine_class",
    "cross_host_replay", "weight_verify", "latent_roundtrip",
    "seed_derive", "negative_report", "multiview_consistency",
    "camera_path", "gp_buffer", "novelview_video",
    "interp_validate", "video_to_4d", "unified_raster",
    "keyframe_sheet", "video_gate", "av_sync_verify",
    "temporal_score", "flicker_detect", "geometry_video_roundtrip",
    "prompt_route", "auto_escalate", "confidence_propagate",
    "prompt_cache", "review_report", "stage_contract",
    "repro_bundle",
]


# ---------------------------------------------------------------------------
# L01 provider registry.
# ---------------------------------------------------------------------------


def test_l01_registry_starts_empty_and_holds_caller_facts(kiln):
    assert kiln.op({"op": "gen_provider_registry", "action": "list"})["data"] == {
        "providers": [], "count": 0}
    reg = _register(kiln)
    assert reg["count"] == 1
    assert reg["provider"]["name"] == "acme"
    assert reg["provider"]["models"][0]["name"] == "acme-3d"
    assert reg["provider"]["models"][0]["modalities"] == ["mesh", "text-to-3d"]
    got = kiln.op({"op": "gen_provider_registry", "action": "get",
                   "name": "acme"})["data"]
    assert got["provider"]["licence"] == "apache-2.0"
    kiln.op({"op": "gen_provider_registry", "action": "remove", "name": "acme"})
    assert kiln.op({"op": "gen_provider_registry", "action": "list"})["data"]["count"] == 0
    with pytest.raises(OpFailed):
        kiln.op({"op": "gen_provider_registry", "action": "get", "name": "acme"})


def test_l01_registry_refuses_malformed_models(kiln):
    with pytest.raises(OpFailed, match="string 'name'"):
        kiln.op({"op": "gen_provider_registry", "action": "register",
                  "name": "bad", "models": [{"name": 123}]})
    with pytest.raises(OpFailed, match="array"):
        kiln.op({"op": "gen_provider_registry", "action": "register",
                  "name": "bad", "models": "nope"})


# ---------------------------------------------------------------------------
# L02 hardware preflight.
# ---------------------------------------------------------------------------


def test_l02_preflight_measures_this_host(kiln):
    ok = kiln.op({"op": "gen_hardware_preflight", "min_cores": 1,
                  "min_ram_gb": 0.1})["data"]
    assert ok["pass"] is True
    assert ok["host"]["cpus"] >= 1
    assert ok["host"]["ram_gb"] > 0
    assert ok["host"]["gpu"] is False  # this host has no GPU
    assert ok["missing"] == []
    fail = kiln.op({"op": "gen_hardware_preflight",
                    "min_vram_gb": 9999})["data"]
    assert fail["pass"] is False
    assert len(fail["missing"]) == 1
    assert "no GPU" in fail["missing"][0]
    assert "9999" in fail["missing"][0]


# ---------------------------------------------------------------------------
# L03 licence gate.
# ---------------------------------------------------------------------------


def test_l03_licence_gate(kiln):
    allow = kiln.op({"op": "gen_licence_gate", "licence": "apache-2.0"})["data"]
    assert allow["verdict"] == "allow"
    assert allow["commercial"] is False
    refuse = kiln.op({"op": "gen_licence_gate", "licence": "cc-by-nc",
                      "commercial": True})["data"]
    assert refuse["verdict"] == "refuse"
    assert "non-commercial only" in refuse["reason"]
    unknown = kiln.op({"op": "gen_licence_gate", "licence": "weird-9.9"})["data"]
    assert unknown["verdict"] == "refuse"
    assert "never assumed permissive" in unknown["reason"]


# ---------------------------------------------------------------------------
# L04 checkout provenance.
# ---------------------------------------------------------------------------


def test_l04_checkout_provenance(kiln):
    rec = kiln.op({"op": "gen_checkout_provenance", "action": "record",
                   "artifact": "ckpt-1", "checkpoint": "acme-3d",
                   "revision": "r1", "licence": "apache-2.0",
                   "runtime": "cuda"})["data"]
    assert rec["provenance"]["artifact"] == "ckpt-1"
    assert rec["provenance"]["revision"] == "r1"
    assert rec["provenance"]["runtime"] == "cuda"
    got = kiln.op({"op": "gen_checkout_provenance", "action": "get",
                   "artifact": "ckpt-1"})["data"]
    assert got["provenance"]["licence"] == "apache-2.0"
    lst = kiln.op({"op": "gen_checkout_provenance", "action": "list"})["data"]
    assert lst["count"] == 1
    with pytest.raises(OpFailed):
        kiln.op({"op": "gen_checkout_provenance", "action": "get",
                  "artifact": "nope"})


# ---------------------------------------------------------------------------
# L05 revision pin.
# ---------------------------------------------------------------------------


def test_l05_revision_pin(kiln):
    pin = kiln.op({"op": "gen_revision_pin", "action": "pin",
                   "model": "acme-3d", "revision": "r1",
                   "checkpoint": "acme-3d", "licence": "apache-2.0"})["data"]
    assert pin["pin"]["revision"] == "r1"
    match = kiln.op({"op": "gen_revision_pin", "action": "check",
                     "model": "acme-3d", "revision": "r1"})["data"]
    assert match["match"] is True
    assert match["pinned"] == "r1"
    drift = kiln.op({"op": "gen_revision_pin", "action": "check",
                     "model": "acme-3d", "revision": "r2"})["data"]
    assert drift["match"] is False
    assert drift["current"] == "r2"
    with pytest.raises(OpFailed):
        kiln.op({"op": "gen_revision_pin", "action": "check", "model": "ghost"})


# ---------------------------------------------------------------------------
# L06 worker dispatch.
# ---------------------------------------------------------------------------


def test_l06_worker_dispatch_native_runs_and_neural_waits(kiln):
    _register(kiln)
    kiln.op({"op": "gen_worker_dispatch", "action": "register_worker",
             "name": "w1", "vram_gb": 16, "backends": ["acme"]})
    before = _node_names(kiln)
    kiln.op({"op": "gen_worker_dispatch", "action": "submit",
             "id": "j1", "stage": "build_brief", "prompt": "a red cube"})
    done = kiln.op({"op": "gen_worker_dispatch", "action": "dispatch",
                    "id": "j1", "backend": "acme"})["data"]["job"]
    assert done["status"] == "done"
    assert done["worker"] == "w1"
    assert done["reason"] == "built 1 steps from the brief"
    assert len(_node_names(kiln)) == len(before) + 1
    kiln.op({"op": "gen_worker_dispatch", "action": "submit",
             "id": "j2", "stage": "text_to_3d", "provider": "acme",
             "model": "acme-3d", "prompt": "a red cube"})
    assigned = kiln.op({"op": "gen_worker_dispatch", "action": "dispatch",
                        "id": "j2", "backend": "acme"})["data"]["job"]
    assert assigned["status"] == "assigned"
    assert assigned["worker"] == "w1"
    assert "not in this engine" in assigned["reason"]
    waiting = kiln.op({"op": "gen_worker_dispatch", "action": "dispatch",
                       "id": "j2", "backend": "ghost-backend"})["data"]["job"]
    assert waiting["status"] == "waiting_for_worker"
    assert "ghost-backend" in waiting["reason"]
    with pytest.raises(OpFailed):
        kiln.op({"op": "gen_worker_dispatch", "action": "dispatch",
                  "id": "nope", "backend": "acme"})


# ---------------------------------------------------------------------------
# L07 capability route.
# ---------------------------------------------------------------------------


def test_l07_capability_route_picks_cheapest(kiln):
    _register(kiln, "acme", "acme-3d", rate=0.5)
    _register(kiln, "beta", "beta-3d", rate=2.0)
    route = kiln.op({"op": "gen_capability_route",
                     "modality": "text-to-3d"})["data"]["route"]
    assert route["provider"] == "acme"
    assert route["model"] == "acme-3d"
    assert route["rate_usd_per_gpu_s"] == 0.5
    with pytest.raises(OpFailed):
        kiln.op({"op": "gen_capability_route", "modality": "text-to-3d",
                  "min_vram_gb": 9999})
    with pytest.raises(OpFailed):
        kiln.op({"op": "gen_capability_route", "modality": "video"})


# ---------------------------------------------------------------------------
# L08 cost estimate.
# ---------------------------------------------------------------------------


def test_l08_cost_estimate_formula(kiln):
    _register(kiln)
    est = kiln.op({"op": "gen_cost_estimate", "provider": "acme",
                   "model": "acme-3d", "triangles": 12000,
                   "frames": 10})["data"]
    # gpu_seconds = 12000/1000*0.6 + 10*0.25 = 7.2 + 2.5 = 9.7; $ = 9.7*0.5
    assert est["gpu_seconds"] == pytest.approx(9.7, abs=1e-9)
    assert est["cost_usd"] == pytest.approx(4.85, abs=1e-9)
    assert est["triangles"] == 12000
    assert est["frames"] == 10
    assert "not a live price feed" in est["note"]
    with pytest.raises(OpFailed):
        kiln.op({"op": "gen_cost_estimate", "provider": "ghost",
                  "model": "ghost-3d"})


# ---------------------------------------------------------------------------
# L09 weight prefetch / L20 weight verify.
# ---------------------------------------------------------------------------


def test_l09_weight_prefetch_and_l20_verify(kiln, tmp_path):
    data = b"kiln-weight-bytes"
    wpath = tmp_path / "w.bin"
    wpath.write_bytes(data)
    sha = hashlib.sha256(data).hexdigest()
    cached = kiln.op({"op": "gen_weight_prefetch", "name": "w1",
                      "path": str(wpath), "sha256": sha})["data"]["weight"]
    assert cached["status"] == "cached"
    assert cached["sha256"] == sha
    assert cached["bytes"] == len(data)
    missing = kiln.op({"op": "gen_weight_prefetch", "name": "w2",
                       "path": str(tmp_path / "nope.bin"),
                       "sha256": sha})["data"]["weight"]
    assert missing["status"] == "missing"
    assert "no download transport" in missing["reason"]
    mismatch = kiln.op({"op": "gen_weight_prefetch", "name": "w3",
                        "path": str(wpath), "sha256": "1" * 64})["data"]["weight"]
    assert mismatch["status"] == "mismatch"
    assert mismatch["sha256"] == sha
    ok = kiln.op({"op": "gen_weight_verify", "path": str(wpath),
                  "sha256": sha})["data"]
    assert ok["match"] is True
    assert ok["bytes"] == len(data)
    bad = kiln.op({"op": "gen_weight_verify", "path": str(wpath),
                   "sha256": "0" * 64})["data"]
    assert bad["match"] is False


# ---------------------------------------------------------------------------
# L10 pipeline graph.
# ---------------------------------------------------------------------------


def test_l10_pipeline_graph_native_runs_neural_is_external(kiln):
    _register(kiln)
    stages = [{"name": "build", "kind": "build_brief", "brief": "a red cube",
               "outputs": ["mesh"]},
              {"name": "turn", "kind": "render_turntable", "inputs": ["mesh"],
               "outputs": ["video"]},
              {"name": "gen", "kind": "text_to_3d", "inputs": ["mesh"],
               "outputs": ["asset"]}]
    declared = kiln.op({"op": "gen_pipeline_graph", "action": "declare",
                        "name": "g1", "stages": stages})["data"]
    assert declared["stages"] == 3
    run = kiln.op({"op": "gen_pipeline_graph", "action": "run",
                   "name": "g1"})["data"]["run"]
    assert run["ok"] is True
    assert [s["status"] for s in run["stages"]] == ["done", "done", "external"]
    assert "not in this engine" in run["stages"][2]["note"]
    assert "Cube" in _node_names(kiln)
    got = kiln.op({"op": "gen_pipeline_graph", "action": "get",
                   "name": "g1"})["data"]["graph"]
    assert len(got["runs"]) == 1


def test_l10_pipeline_graph_rejects_broken_dag(kiln):
    with pytest.raises(OpFailed, match="not produced by an earlier stage"):
        kiln.op({"op": "gen_pipeline_graph", "action": "declare", "name": "bad",
                  "stages": [{"name": "x", "kind": "build_brief",
                              "inputs": ["never-made"], "outputs": ["mesh"]}]})
    with pytest.raises(OpFailed, match="'kind' must be a string"):
        kiln.op({"op": "gen_pipeline_graph", "action": "declare", "name": "bad",
                  "stages": [{"name": "x", "kind": 7, "outputs": ["mesh"]}]})


# ---------------------------------------------------------------------------
# L11 stage lineage.
# ---------------------------------------------------------------------------


def test_l11_stage_lineage(kiln):
    kiln.op({"op": "gen_stage_lineage", "action": "record",
             "artifact": "mesh-1", "stage": "build", "parent": ""})
    kiln.op({"op": "gen_stage_lineage", "action": "record",
             "artifact": "mesh-2", "stage": "turn", "parent": "mesh-1"})
    trace = kiln.op({"op": "gen_stage_lineage", "action": "trace",
                     "artifact": "mesh-2"})["data"]
    assert trace["hops"] == 2
    assert [c["artifact"] for c in trace["chain"]] == ["mesh-1", "mesh-2"]
    assert [c["stage"] for c in trace["chain"]] == ["build", "turn"]
    # Tracing an unknown artifact is an empty chain, not a failure.
    empty = kiln.op({"op": "gen_stage_lineage", "action": "trace",
                     "artifact": "nope"})["data"]
    assert empty == {"artifact": "nope", "chain": [], "hops": 0}


# ---------------------------------------------------------------------------
# L12 cross-modal verify.
# ---------------------------------------------------------------------------


def test_l12_cross_modal_verify_prompt(kiln):
    _red_cube(kiln)
    good = kiln.op({"op": "gen_cross_modal_verify",
                    "prompt": "a red cube"})["data"]
    assert good["prompt_check"]["score"] == 1.0
    assert good["prompt_check"]["matched"] == 2
    assert good["prompt_check"]["missing"] == []
    assert good["combined_score"] == 1.0
    assert good["image_check"]["measurable"] is False
    bad = kiln.op({"op": "gen_cross_modal_verify",
                   "prompt": "a blue sphere"})["data"]
    assert bad["prompt_check"]["score"] == 0.0
    assert bad["prompt_check"]["missing"] == ["colour 'blue'", "shape 'sphere'"]
    assert bad["combined_score"] == 0.0


def test_l12_cross_modal_verify_image_leg(kiln, tmp_path):
    _red_cube(kiln)
    sheet = tmp_path / "sheet.png"
    kiln.op({"op": "gen_keyframe_sheet", "path": str(sheet), "frames": 4})
    assert sheet.exists()
    out = kiln.op({"op": "gen_cross_modal_verify", "prompt": "a red cube",
                   "image_path": str(sheet)})["data"]
    assert out["image_check"]["measurable"] is True
    assert 0.0 <= out["image_check"]["score"] <= 1.0
    assert "colour_distance" in out["image_check"]
    assert "silhouette_iou" in out["image_check"]
    # A real JPEG is refused softly, not with a crash: the engine has
    # no JPEG decoder, so the image leg reports unmeasurable.
    jpg = tmp_path / "real.jpg"
    jpg.write_bytes(bytes.fromhex(
        "ffd8ffe000104a46494600010101006000600000ffd9"))
    refused = kiln.op({"op": "gen_cross_modal_verify", "prompt": "a red cube",
                       "image_path": str(jpg)})["data"]
    assert refused["image_check"]["measurable"] is False
    assert "not a PNG file" in refused["image_check"]["reason"]
    # An unreadable image path is the same soft refusal.
    missing = kiln.op({"op": "gen_cross_modal_verify", "prompt": "a red cube",
                       "image_path": str(tmp_path / "nope.jpg")})["data"]
    assert missing["image_check"]["measurable"] is False
    assert "cannot read image file" in missing["image_check"]["reason"]


# ---------------------------------------------------------------------------
# L13 degradation report.
# ---------------------------------------------------------------------------


def test_l13_degradation_report(kiln):
    kiln.op({"op": "intent_compile",
             "brief": "a red cube next to a blue sphere"})
    empty = kiln.op({"op": "gen_degradation_report"})["data"]
    assert empty["dropped_count"] == 4
    assert empty["kept"] == []
    assert "shape 'cube'" in empty["dropped"][0]
    plan = kiln.op({"op": "intent_compile",
                    "brief": "a red cube next to a blue sphere"})["data"]["plan"]
    # Anchor-first ordering builds the sphere before the cube.
    assert plan["steps"][0]["name"] == "Sphere"
    kiln.ops(plan["steps"][:1])  # build the sphere only, not the cube
    partial = kiln.op({"op": "gen_degradation_report"})["data"]
    assert partial["dropped_count"] == 2
    assert partial["kept"] == ["shape 'sphere'", "colour 'blue'"]
    assert any("cube" in d for d in partial["dropped"])
    assert any("red" in d for d in partial["dropped"])


def test_l13_degradation_needs_a_spec(kiln):
    with pytest.raises(OpFailed, match="compile a brief first"):
        kiln.op({"op": "gen_degradation_report"})


# ---------------------------------------------------------------------------
# L14 fallback chain.
# ---------------------------------------------------------------------------


def test_l14_fallback_chain(kiln):
    _register(kiln, "acme", "acme-3d")
    _register(kiln, "beta", "beta-3d")
    out = kiln.op({"op": "gen_fallback_chain",
                   "chain": ["ghost", "beta"]})["data"]
    assert out["chosen"]["provider"] == "beta"
    assert out["chosen"]["available"] is True
    assert out["hops"][0] == {"provider": "ghost", "available": False,
                              "reason": "not registered"}
    assert out["hops"][1]["available"] is True
    # An all-ghost chain resolves to no provider, not a failure.
    none = kiln.op({"op": "gen_fallback_chain", "chain": ["ghost"]})["data"]
    assert none["chosen"] is None
    assert none["hops"][0]["available"] is False


# ---------------------------------------------------------------------------
# L15 plan dry-run.
# ---------------------------------------------------------------------------


def test_l15_plan_dryrun_applies_nothing(kiln):
    _register(kiln)
    _red_cube(kiln)
    before = _node_names(kiln)
    dry = kiln.op({"op": "gen_plan_dryrun", "brief": "a red cube",
                   "provider": "acme", "model": "acme-3d"})["data"]
    assert dry["applied"] is False
    assert dry["step_count"] == 1
    assert dry["model_registered"] is True
    # one 12-triangle cube live: 12/1000*0.6 = 0.0072 GPU-s at $0.50
    assert dry["gpu_seconds"] == pytest.approx(0.0072, abs=1e-9)
    assert dry["cost_usd"] == pytest.approx(0.0036, abs=1e-9)
    assert _node_names(kiln) == before


# ---------------------------------------------------------------------------
# L16 GPU budget.
# ---------------------------------------------------------------------------


def test_l16_gpu_budget(kiln):
    kiln.op({"op": "gen_gpu_budget", "action": "set", "scope": "team",
             "max_gpu_seconds": 10})
    assert kiln.op({"op": "gen_gpu_budget", "action": "check", "scope": "team",
                    "gpu_seconds": 3})["data"]["allowed"] is True
    kiln.op({"op": "gen_gpu_budget", "action": "consume", "scope": "team",
             "gpu_seconds": 4})
    got = kiln.op({"op": "gen_gpu_budget", "action": "get",
                   "scope": "team"})["data"]["budget"]
    assert got["used_gpu_seconds"] == 4.0
    assert got["max_gpu_seconds"] == 10.0
    with pytest.raises(OpFailed, match="exceeded"):
        kiln.op({"op": "gen_gpu_budget", "action": "consume", "scope": "team",
                 "gpu_seconds": 7})
    with pytest.raises(OpFailed):
        kiln.op({"op": "gen_gpu_budget", "action": "check", "scope": "ghost",
                  "gpu_seconds": 1})


# ---------------------------------------------------------------------------
# L17 batch shard.
# ---------------------------------------------------------------------------


def test_l17_batch_shard(kiln):
    kiln.op({"op": "gen_worker_dispatch", "action": "register_worker",
             "name": "w1", "vram_gb": 16, "backends": ["acme"]})
    kiln.op({"op": "gen_worker_dispatch", "action": "register_worker",
             "name": "w2", "vram_gb": 16, "backends": ["acme"]})
    out = kiln.op({"op": "gen_batch_shard",
                   "batch": ["a", "b", "c", "d", "e"]})["data"]
    assert out["count"] == 5
    assert out["workers"] == ["w1", "w2"]
    assert [s["worker"] for s in out["shards"]] == ["w1", "w2", "w1", "w2", "w1"]
    assert [s["item"] for s in out["shards"]] == ["a", "b", "c", "d", "e"]


def test_l17_batch_shard_needs_workers(kiln):
    with pytest.raises(OpFailed, match="no idle workers"):
        kiln.op({"op": "gen_batch_shard", "batch": ["a"]})


# ---------------------------------------------------------------------------
# L18 quarantine class.
# ---------------------------------------------------------------------------


def test_l18_quarantine_class(kiln):
    rec = kiln.op({"op": "gen_quarantine_class", "action": "add",
                   "artifact": "job-9", "class": "E_VALIDATION",
                   "reason": "bad mesh"})["data"]["quarantine"]
    assert rec["id"] == "q-1"
    assert rec["class"] == "E_VALIDATION"
    assert rec["artifact"] == "job-9"
    lst = kiln.op({"op": "gen_quarantine_class", "action": "list"})["data"]
    assert lst["count"] == 1
    assert lst["quarantine"][0]["id"] == "q-1"
    with pytest.raises(OpFailed, match="Family D taxonomy"):
        kiln.op({"op": "gen_quarantine_class", "action": "add",
                  "artifact": "job-9", "class": "NOT_A_CLASS",
                  "reason": "bad mesh"})


# ---------------------------------------------------------------------------
# L19 cross-host replay.
# ---------------------------------------------------------------------------


def test_l19_cross_host_replay(kiln):
    rec = kiln.op({"op": "gen_cross_host_replay", "action": "record", "id": "r1",
                   "origin_host": "other-host",
                   "ops": [{"op": "create", "primitive": "cube",
                            "name": "ReplayCube"}]})["data"]["replay"]
    assert rec["origin_host"] == "other-host"
    assert rec["result_hash"].startswith("fnv1a:")
    cmp = kiln.op({"op": "gen_cross_host_replay", "action": "compare",
                   "id": "r1"})["data"]
    assert cmp["match"] is True
    assert cmp["replay_hash"] == rec["result_hash"]
    assert cmp["recorded_hash"] == rec["result_hash"]
    assert "ReplayCube" not in _node_names(kiln)  # replay ran on scratch
    with pytest.raises(OpFailed):
        kiln.op({"op": "gen_cross_host_replay", "action": "compare", "id": "nope"})


# ---------------------------------------------------------------------------
# L21 latent round-trip.
# ---------------------------------------------------------------------------


def test_l21_latent_roundtrip_unit_cube(kiln):
    _cube(kiln)
    out = kiln.op({"op": "gen_latent_roundtrip", "target": "Cube"})["data"]
    assert out["latent_dims"] == 11
    assert len(out["latent_code"]) == 11
    assert all(0 <= q <= 255 for q in out["latent_code"])
    assert out["source_volume"] == pytest.approx(1.0, abs=1e-9)
    assert out["source_area"] == pytest.approx(6.0, abs=1e-9)
    assert out["clamped"] is False
    assert out["volume_error"] < 0.1
    assert out["centroid_error"] < 0.1
    assert "no neural VAE" in out["note"]
    with pytest.raises(OpFailed):
        kiln.op({"op": "gen_latent_roundtrip", "target": "Ghost"})


def test_l21_latent_measures_the_target_not_the_scene(kiln):
    _red_cube(kiln)
    plan = kiln.op({"op": "intent_compile", "brief": "a red cube"})["data"]["plan"]
    kiln.ops(plan["steps"])  # a second identical cube in the same scene
    out = kiln.op({"op": "gen_latent_roundtrip", "target": "Cube"})["data"]
    assert out["source_volume"] == pytest.approx(1.0, abs=1e-9)
    assert out["source_area"] == pytest.approx(6.0, abs=1e-9)


def test_l21_latent_is_deterministic(kiln):
    _cube(kiln)
    a = kiln.op({"op": "gen_latent_roundtrip", "target": "Cube"})["data"]
    b = kiln.op({"op": "gen_latent_roundtrip", "target": "Cube"})["data"]
    assert a["latent_code"] == b["latent_code"]
    assert a["source_volume"] == b["source_volume"]


# ---------------------------------------------------------------------------
# L22 seed derive.
# ---------------------------------------------------------------------------


def test_l22_seed_derive(kiln):
    a = kiln.op({"op": "gen_seed_derive", "prompt": "a red cube"})["data"]
    b = kiln.op({"op": "gen_seed_derive", "prompt": "a red cube"})["data"]
    assert a["seed"] == b["seed"]
    assert a["seed_hex"] == "%016x" % a["seed"]
    assert "FNV-1a" in a["method"]
    c = kiln.op({"op": "gen_seed_derive", "prompt": "a blue sphere"})["data"]
    assert c["seed"] != a["seed"]
    with pytest.raises(OpFailed):
        kiln.op({"op": "gen_seed_derive", "prompt": ""})


# ---------------------------------------------------------------------------
# L23 negative report.
# ---------------------------------------------------------------------------


def test_l23_negative_report(kiln):
    _red_cube(kiln)
    ok = kiln.op({"op": "gen_negative_report",
                  "negatives": ["no cylinder"]})["data"]
    assert ok["honoured"] is True
    assert ok["negatives"][0]["measurable"] is True
    assert ok["negatives"][0]["checks"] == [
        {"word": "cylinder", "kind": "shape", "present": False}]
    bad = kiln.op({"op": "gen_negative_report",
                   "negatives": ["no cube"]})["data"]
    assert bad["honoured"] is False
    assert bad["negatives"][0]["present"] is True
    colour = kiln.op({"op": "gen_negative_report",
                      "negatives": ["no red"]})["data"]
    assert colour["honoured"] is False
    assert colour["negatives"][0]["checks"][0]["kind"] == "colour"
    both = kiln.op({"op": "gen_negative_report",
                    "negatives": ["no red cubes"]})["data"]
    assert both["honoured"] is False
    assert len(both["negatives"][0]["checks"]) == 2
    vague = kiln.op({"op": "gen_negative_report",
                     "negatives": ["no elephants"]})["data"]
    assert vague["negatives"][0]["measurable"] is False
    assert vague["negatives"][0]["honoured"] is None
    assert "no measurable form" in vague["negatives"][0]["reason"]
    with pytest.raises(OpFailed):
        kiln.op({"op": "gen_negative_report", "negatives": []})


# ---------------------------------------------------------------------------
# L24 multiview consistency.
# ---------------------------------------------------------------------------


def test_l24_multiview_consistency(kiln):
    _cube(kiln)
    out = kiln.op({"op": "gen_multiview_consistency"})["data"]
    assert out["views"] == 8
    assert out["mean_silhouette_iou"] > 0.5
    assert 0.0 < out["consistency_score"] <= 1.0
    assert out["mean_colour_distance"] >= 0.0


# ---------------------------------------------------------------------------
# L25 camera path.
# ---------------------------------------------------------------------------


def test_l25_camera_path(kiln):
    _cube(kiln)
    created = kiln.op({"op": "gen_camera_path", "action": "create", "name": "p1",
                       "keyframes": [{"t": 0, "eye": [2, 1, 2],
                                      "target": [0, 0.5, 0]},
                                     {"t": 1, "eye": [-2, 1, 2],
                                      "target": [0, 0.5, 0]}]})["data"]
    assert created["keyframes"] == 2
    mid = kiln.op({"op": "gen_camera_path", "action": "sample", "name": "p1",
                   "t": 0.5})["data"]
    assert mid["eye"] == [0.0, 1.0, 2.0]
    assert mid["target"] == [0.0, 0.5, 0.0]
    assert mid["t"] == 0.5
    assert mid["fov"] == 50.0
    orbit = kiln.op({"op": "gen_camera_path", "action": "orbit", "name": "orb1",
                     "target": "Cube", "frames": 4})["data"]
    # An orbit is always 12 keyframes (30-degree steps); "frames" sets
    # the duration, not the keyframe count.
    assert orbit["keyframes"] == 12
    with pytest.raises(OpFailed):
        kiln.op({"op": "gen_camera_path", "action": "sample", "name": "ghost",
                  "t": 0.5})
    with pytest.raises(OpFailed, match="\\[x, y, z\\] numbers"):
        kiln.op({"op": "gen_camera_path", "action": "create", "name": "bad",
                  "keyframes": [{"t": 0, "eye": "left", "target": [0, 0, 0]}]})


# ---------------------------------------------------------------------------
# L26 GP buffer.
# ---------------------------------------------------------------------------


def test_l26_gp_buffer(kiln, tmp_path):
    _cube(kiln)
    out = kiln.op({"op": "gen_gp_buffer"})["data"]
    assert out["channels"] == ["colour", "depth", "normals", "opacity"]
    assert out["covered_pixels"] > 0
    assert 0.0 < out["coverage"] < 1.0
    assert out["mean_depth"] > 0
    path = tmp_path / "buf.gpb"
    filed = kiln.op({"op": "gen_gp_buffer", "path": str(path)})["data"]
    assert path.exists()
    assert path.read_bytes()[:4] == b"GPB1"
    assert filed["bytes"] == path.stat().st_size
    assert filed["bytes"] > 0


# ---------------------------------------------------------------------------
# L27 novel-view video.
# ---------------------------------------------------------------------------


def test_l27_novelview_video_is_a_real_avi(kiln, tmp_path):
    _cube(kiln)
    kiln.op({"op": "gen_camera_path", "action": "orbit", "name": "orb",
             "target": "Cube", "frames": 4})
    path = tmp_path / "turn.avi"
    out = kiln.op({"op": "gen_novelview_video", "camera_path": "orb",
                   "path": str(path), "frames": 4})["data"]
    assert out["frames"] == 4
    assert out["fps"] == 12
    assert out["covered_frames"] == 4
    assert out["codec"] == "MJPG in AVI"
    assert out["bytes"] == path.stat().st_size
    assert out["sha256"] == _sha256(path)
    raw = path.read_bytes()
    assert raw[:4] == b"RIFF"
    assert b"AVI " in raw[:12]
    assert b"MJPG" in raw or b"mjpg" in raw.lower()


# ---------------------------------------------------------------------------
# L28 interpolation validation.
# ---------------------------------------------------------------------------


def test_l28_interp_validate(kiln):
    _cube(kiln)
    out = kiln.op({"op": "gen_interp_validate"})["data"]
    assert out["flow_samples"] > 0
    assert out["mean_flow_px"] > 0
    assert out["mean_abs_diff"] < 0.1
    assert out["psnr_db"] > 0
    assert out["angles_deg"] == [0, 15, 30]


# ---------------------------------------------------------------------------
# L29 video to 4D.
# ---------------------------------------------------------------------------


def test_l29_video_to_4d(kiln):
    _cube(kiln)
    out = kiln.op({"op": "gen_video_to_4d", "id": "hull1"})["data"]
    assert out["mesh"] == "Hull_hull1"
    assert out["id"] == "hull1"
    assert out["triangles"] > 1000
    assert out["volume"] > 0
    assert out["source_volume"] == pytest.approx(1.0, abs=0.15)
    assert out["silhouette_iou"] > 0.5
    assert len(out["frames"]) == 8
    assert all(f["coverage"] > 0 for f in out["frames"])
    assert "Hull_hull1" in _node_names(kiln)


def test_l29_video_to_4d_overlapping_cubes_still_voxelize(kiln):
    # Regression: point-in-mesh parity over a flat triangle list
    # classified a voxel inside two overlapping cubes as outside
    # (two crossings is even), so the source voxelized to zero.
    _red_cube(kiln)
    plan = kiln.op({"op": "intent_compile", "brief": "a red cube"})["data"]["plan"]
    kiln.ops(plan["steps"])
    out = kiln.op({"op": "gen_video_to_4d", "id": "h2"})["data"]
    assert out["source_volume"] > 0.5
    assert out["silhouette_iou"] > 0.5


# ---------------------------------------------------------------------------
# L30 unified raster.
# ---------------------------------------------------------------------------


def test_l30_unified_raster(kiln, tmp_path):
    _cube(kiln)
    path = tmp_path / "uni.png"
    out = kiln.op({"op": "gen_unified_raster", "path": str(path)})["data"]
    assert path.exists()
    assert out["bytes"] == path.stat().st_size
    assert out["covered_pixels"] > 0
    assert out["splats"] > 0  # one per mesh vertex by default
    splat = kiln.op({"op": "gen_unified_raster",
                     "splats": [{"pos": [0, 0.5, 0], "color": [1, 0, 0],
                                 "opacity": 0.9, "radius": 0.5}]})["data"]
    assert splat["splats"] == 1
    assert splat["splat_pixels"] > 0  # a big splat in front is visible


# ---------------------------------------------------------------------------
# L31 keyframe sheet.
# ---------------------------------------------------------------------------


def test_l31_keyframe_sheet(kiln, tmp_path):
    _cube(kiln)
    path = tmp_path / "sheet.png"
    out = kiln.op({"op": "gen_keyframe_sheet", "path": str(path),
                   "frames": 4})["data"]
    assert path.exists()
    assert out["bytes"] == path.stat().st_size
    assert out["views"] == 8
    assert out["cols"] == 3
    assert out["rows"] == 3
    assert out["width"] == 480
    assert out["height"] == 270


# ---------------------------------------------------------------------------
# L32 video gate.
# ---------------------------------------------------------------------------


def test_l32_video_gate(kiln):
    spec = {"codec": "mjpeg", "duration_s": 10, "fps": 24,
            "width": 640, "height": 480}
    ok = kiln.op({"op": "gen_video_gate", **spec})["data"]
    assert ok["pass"] is True
    assert ok["violations"] == []
    assert ok["spec"]["codec"] == "mjpeg"
    over = kiln.op({"op": "gen_video_gate", "max_duration_s": 5,
                    **spec})["data"]
    assert over["pass"] is False
    assert len(over["violations"]) == 1
    assert "duration" in over["violations"][0]
    codec = kiln.op({"op": "gen_video_gate", "allowed_codecs": ["mjpeg"],
                     "codec": "h265", "duration_s": 10, "fps": 24,
                     "width": 640, "height": 480})["data"]
    assert codec["pass"] is False
    assert "h265" in codec["violations"][0]


# ---------------------------------------------------------------------------
# L33 AV sync verify.
# ---------------------------------------------------------------------------


def test_l33_av_sync_verify(kiln):
    ok = kiln.op({"op": "gen_av_sync_verify",
                  "audio_events": [0.0, 0.5, 1.0],
                  "video_frames": [0.0, 0.51, 1.02]})["data"]
    assert ok["in_sync"] is True
    assert ok["median_offset_s"] == pytest.approx(-0.01, abs=1e-9)
    assert ok["max_abs_offset_s"] == pytest.approx(0.02, abs=1e-9)
    assert ok["threshold_s"] == 0.04
    bad = kiln.op({"op": "gen_av_sync_verify",
                   "audio_events": [0.0, 1.0],
                   "video_frames": [0.5, 1.5]})["data"]
    assert bad["in_sync"] is False
    assert bad["median_offset_s"] == pytest.approx(0.5, abs=1e-9)
    with pytest.raises(OpFailed):
        kiln.op({"op": "gen_av_sync_verify", "audio_events": [],
                  "video_frames": [0.0]})


# ---------------------------------------------------------------------------
# L34 temporal score / L35 flicker detect.
# ---------------------------------------------------------------------------


def test_l34_temporal_score(kiln):
    _cube(kiln)
    out = kiln.op({"op": "gen_temporal_score"})["data"]
    assert out["frames"] == 8
    assert len(out["diffs"]) == 7
    assert 0.0 < out["temporal_score"] <= 1.0
    assert out["mean_frame_diff"] > 0
    assert out["worst_frame_diff"] >= out["mean_frame_diff"]


def test_l35_flicker_detect(kiln):
    _cube(kiln)
    out = kiln.op({"op": "gen_flicker_detect"})["data"]
    assert out["frames"] == 8
    assert out["threshold"] == 0.15
    assert out["flicker_pixels"] >= 0
    assert out["worst_variance"] >= 0
    if out["flicker_pixels"] > 0:
        box = out["bounding_box"]
        assert box["x0"] <= box["x1"] and box["y0"] <= box["y1"]


# ---------------------------------------------------------------------------
# L36 geometry-video round-trip.
# ---------------------------------------------------------------------------


def test_l36_geometry_video_roundtrip(kiln):
    _cube(kiln)
    out = kiln.op({"op": "gen_geometry_video_roundtrip"})["data"]
    assert out["source_volume"] == pytest.approx(1.0, abs=1e-9)
    assert out["hull_volume"] > 0
    assert out["silhouette_iou"] > 0.5
    assert out["volume_error"] < 0.6
    assert out["hull_triangles"] > 1000


def test_l36_roundtrip_overlapping_cubes(kiln):
    # Same parity regression as L29: overlapping duplicates must
    # voxelize as source, or the round-trip IoU reads 0.
    _red_cube(kiln)
    plan = kiln.op({"op": "intent_compile", "brief": "a red cube"})["data"]["plan"]
    kiln.ops(plan["steps"])
    out = kiln.op({"op": "gen_geometry_video_roundtrip"})["data"]
    assert out["source_volume"] == pytest.approx(2.0, abs=1e-9)
    assert out["silhouette_iou"] > 0.5


# ---------------------------------------------------------------------------
# L37 prompt route.
# ---------------------------------------------------------------------------


def test_l37_prompt_route(kiln):
    _register(kiln)
    out = kiln.op({"op": "gen_prompt_route", "prompt": "a red cube"})["data"]
    assert out["modality"] == "mesh"
    assert out["words"] == 3
    assert out["detail"] == "simple"
    assert out["route"]["model"] == "acme-3d"
    assert out["route"]["provider"] == "acme"


def test_l37_prompt_route_video_needs_a_video_backend(kiln):
    _register(kiln)
    with pytest.raises(OpFailed, match="no registered backend"):
        kiln.op({"op": "gen_prompt_route", "prompt": "a video of a red cube"})


# ---------------------------------------------------------------------------
# L38 auto-escalate.
# ---------------------------------------------------------------------------


def test_l38_auto_escalate(kiln):
    _register(kiln, "acme", "acme-3d")
    _register(kiln, "beta", "beta-3d")
    out = kiln.op({"op": "gen_auto_escalate", "from": "acme",
                   "chain": ["acme", "beta"], "reason": "gate failed"})["data"]
    assert out["escalation"]["from"] == "acme"
    assert out["escalation"]["to"] == "beta"
    assert out["escalation"]["reason"] == "gate failed"
    with pytest.raises(OpFailed, match="no stronger provider"):
        kiln.op({"op": "gen_auto_escalate", "from": "beta",
                  "chain": ["acme", "beta"], "reason": "gate failed"})


# ---------------------------------------------------------------------------
# L39 confidence propagate.
# ---------------------------------------------------------------------------


def test_l39_confidence_propagate(kiln):
    rec = kiln.op({"op": "gen_confidence_propagate", "action": "record",
                   "id": "c1",
                   "modalities": {"geometry": 0.9, "texture": 0.8}})["data"]
    assert rec["confidence"]["overall"] == pytest.approx(0.85, abs=1e-9)
    prop = kiln.op({"op": "gen_confidence_propagate", "action": "propagate",
                    "from": "c1", "to": "c2",
                    "stage_confidence": {"geometry": 0.9}})["data"]
    # geometry carries downstream multiplied per stage: 0.9 * 0.9
    assert prop["confidence"]["modalities"]["geometry"] == pytest.approx(0.81, abs=1e-9)
    assert prop["confidence"]["modalities"]["texture"] == 0.8
    assert prop["confidence"]["id"] == "c2"
    assert prop["confidence"]["from"] == "c1"
    got = kiln.op({"op": "gen_confidence_propagate", "action": "get",
                   "id": "c2"})["data"]
    assert got["confidence"]["overall"] == pytest.approx(0.805, abs=1e-9)
    with pytest.raises(OpFailed, match="out of range"):
        kiln.op({"op": "gen_confidence_propagate", "action": "record",
                  "id": "cx", "modalities": {"geometry": 1.5}})


# ---------------------------------------------------------------------------
# L40 prompt cache.
# ---------------------------------------------------------------------------


def test_l40_prompt_cache(kiln):
    put = kiln.op({"op": "gen_prompt_cache", "action": "put",
                   "prompt": "a red cube", "result": {"mesh": "Cube"}})["data"]
    assert put["cache"]["uses"] == 0
    assert put["cache"]["key"] == "f114f20ff02f9d44"
    first = kiln.op({"op": "gen_prompt_cache", "action": "get",
                     "prompt": "a red cube"})["data"]
    assert first["hit"] is True
    assert first["cache"]["uses"] == 1
    assert first["cache"]["result"] == {"mesh": "Cube"}
    second = kiln.op({"op": "gen_prompt_cache", "action": "get",
                      "prompt": "a red cube"})["data"]
    assert second["cache"]["uses"] == 2
    miss = kiln.op({"op": "gen_prompt_cache", "action": "get",
                    "prompt": "a green torus"})["data"]
    assert miss["hit"] is False


# ---------------------------------------------------------------------------
# L41 review report.
# ---------------------------------------------------------------------------


def test_l41_review_report(kiln, tmp_path):
    rep = kiln.op({"op": "gen_review_report", "action": "create", "id": "rev1",
                   "artifact": "ckpt-1", "prompt": "a red cube",
                   "provider": "acme", "model": "acme-3d"})["data"]["report"]
    assert rep["prompt"] == "a red cube"
    assert rep["provider"] == "acme"
    assert rep["model"] == "acme-3d"
    assert rep["artifact"] == "ckpt-1"
    got = kiln.op({"op": "gen_review_report", "action": "get",
                   "id": "rev1"})["data"]["report"]
    assert got["id"] == "rev1"
    path = tmp_path / "rev1.json"
    kiln.op({"op": "gen_review_report", "action": "export", "id": "rev1",
             "path": str(path)})
    saved = json.loads(path.read_text())
    assert saved["prompt"] == "a red cube"
    assert saved["provider"] == "acme"
    with pytest.raises(OpFailed):
        kiln.op({"op": "gen_review_report", "action": "get", "id": "ghost"})


# ---------------------------------------------------------------------------
# L42 stage contract.
# ---------------------------------------------------------------------------


def test_l42_stage_contract(kiln):
    kiln.op({"op": "gen_pipeline_graph", "action": "declare", "name": "g1",
             "stages": [{"name": "build", "kind": "build_brief",
                         "brief": "a red cube", "outputs": ["mesh"]},
                        {"name": "turn", "kind": "render_turntable",
                         "inputs": ["mesh"], "outputs": ["video"]}]})
    kiln.op({"op": "gen_stage_contract", "action": "declare", "stage": "build",
             "inputs": ["source"], "outputs": [{"name": "mesh", "type": "mesh"}]})
    kiln.op({"op": "gen_stage_contract", "action": "declare", "stage": "turn",
             "inputs": [{"name": "mesh", "type": "mesh"}],
             "outputs": [{"name": "video", "type": "video"}]})
    ok = kiln.op({"op": "gen_stage_contract", "action": "check",
                  "graph": "g1"})["data"]
    assert ok["pass"] is True
    assert ok["violations"] == []
    kiln.op({"op": "gen_stage_contract", "action": "declare", "stage": "gen",
             "inputs": [{"name": "never-made", "type": "mesh"}],
             "outputs": [{"name": "asset", "type": "mesh"}]})
    kiln.op({"op": "gen_pipeline_graph", "action": "declare", "name": "g2",
             "stages": [{"name": "build", "kind": "build_brief",
                         "brief": "a red cube", "outputs": ["mesh"]},
                        {"name": "gen", "kind": "text_to_3d",
                         "inputs": ["mesh"], "outputs": ["asset"]}]})
    bad = kiln.op({"op": "gen_stage_contract", "action": "check",
                   "graph": "g2"})["data"]
    assert bad["pass"] is False
    assert bad["violations"] == [
        "stage 'gen' input 'never-made' is not produced by an earlier stage"]


# ---------------------------------------------------------------------------
# L43 reproducible bundle.
# ---------------------------------------------------------------------------


def test_l43_repro_bundle(kiln, tmp_path):
    made = kiln.op({"op": "gen_repro_bundle", "action": "create", "id": "b1",
                    "prompts": ["a red cube"], "seeds": [123],
                    "revisions": {"acme-3d": "r1"},
                    "outputs": ["mesh"]})["data"]["bundle"]
    assert made["items"]["prompts"] == ["a red cube"]
    assert made["items"]["seeds"] == [123]
    assert made["items"]["revisions"] == {"acme-3d": "r1"}
    assert made["manifest_hash"].startswith("fnv1a:")
    verify = kiln.op({"op": "gen_repro_bundle", "action": "verify",
                      "id": "b1"})["data"]
    assert verify["match"] is True
    assert verify["manifest_hash"] == made["manifest_hash"]
    assert verify["recomputed_hash"] == made["manifest_hash"]
    got = kiln.op({"op": "gen_repro_bundle", "action": "get",
                   "id": "b1"})["data"]["bundle"]
    assert got["id"] == "b1"
    path = tmp_path / "b1.json"
    kiln.op({"op": "gen_repro_bundle", "action": "create", "id": "b2",
             "prompts": ["a blue sphere"], "seeds": [7], "path": str(path)})
    assert path.exists()
    assert json.loads(path.read_text())["id"] == "b2"


# ---------------------------------------------------------------------------
# Whole-family properties.
# ---------------------------------------------------------------------------


def test_l_genpipe_state_survives_save_and_reload(kiln, tmp_path):
    _register(kiln)
    kiln.op({"op": "gen_revision_pin", "action": "pin",
             "model": "acme-3d", "revision": "r1"})
    kiln.op({"op": "gen_gpu_budget", "action": "set", "scope": "team",
             "max_gpu_seconds": 10})
    scene = tmp_path / "scene.json"
    kiln.save(str(scene))
    saved = json.loads(scene.read_text())
    assert "acme" in saved["genpipe"]["providers"]
    assert saved["genpipe"]["pins"]["acme-3d"]["revision"] == "r1"
    assert saved["genpipe"]["budgets"]["team"]["max_gpu_seconds"] == 10.0
    kiln.op({"op": "new"})
    kiln.open(str(scene))
    got = kiln.op({"op": "gen_provider_registry", "action": "get",
                   "name": "acme"})["data"]
    assert got["provider"]["models"][0]["name"] == "acme-3d"
    check = kiln.op({"op": "gen_revision_pin", "action": "check",
                     "model": "acme-3d", "revision": "r1"})["data"]
    assert check["match"] is True


def test_l_determinism_export_three_times(kiln, tmp_path):
    _red_cube(kiln)
    kiln.op({"op": "gen_provider_registry", "action": "register",
             "name": "acme", "licence": "apache-2.0", "vram_gb": 8,
             "formats": ["glb"], "rate_usd_per_gpu_s": 0.5,
             "models": [{"name": "acme-3d", "vram_gb": 8,
                         "licence": "apache-2.0", "formats": ["glb"],
                         "rate_usd_per_gpu_s": 0.5,
                         "modalities": ["mesh"]}]})
    hashes = []
    for i in range(3):
        path = tmp_path / ("l%d.glb" % i)
        kiln.export(str(path))
        hashes.append(_sha256(path))
    assert len(set(hashes)) == 1


def test_l_hostile_inputs_fail_cleanly_and_the_engine_survives(kiln):
    # Wrong-typed caller JSON used to terminate the engine (nlohmann
    # type_error.302 escaping the dispatcher). Every case below must
    # come back as a clean OpFailed or a defaulted read — and the
    # engine must still answer ping afterwards.
    _register(kiln)
    hostile = [
        {"op": "gen_provider_registry", "action": "register",
         "name": "bad", "models": [{"name": 123}]},
        {"op": "gen_pipeline_graph", "action": "declare", "name": "g",
         "stages": [{"name": "s", "kind": 7, "outputs": ["m"]}]},
        {"op": "gen_camera_path", "action": "create", "name": "p",
         "keyframes": [{"t": 0, "eye": "left", "target": [0, 0, 0]}]},
        {"op": "gen_cost_estimate", "provider": "acme", "model": "acme-3d",
         "triangles": "many"},
        {"op": "gen_video_gate", "codec": "mjpeg", "duration_s": 10,
         "max_duration_s": "short"},
        {"op": "gen_unified_raster", "eye": "left"},
        {"op": "gen_seed_derive", "prompt": ["a"]},
        {"op": "gen_hardware_preflight", "min_cores": "four"},
    ]
    for op in hostile:
        try:
            kiln.op(op)
        except OpFailed:
            pass  # a clean refusal is the correct outcome
    assert kiln.ping()["ops"] == 1192


def test_l_no_neural_stage_is_ever_reported_done(kiln):
    # The family routes, gates and verifies neural work; it never
    # runs it. A neural job dispatched to a worker is "assigned",
    # a neural pipeline stage is "external", and nothing here
    # claims a generation happened.
    _register(kiln)
    kiln.op({"op": "gen_worker_dispatch", "action": "register_worker",
             "name": "w1", "vram_gb": 16, "backends": ["acme"]})
    kiln.op({"op": "gen_worker_dispatch", "action": "submit",
             "id": "j1", "stage": "text_to_3d", "provider": "acme",
             "model": "acme-3d", "prompt": "a red cube"})
    job = kiln.op({"op": "gen_worker_dispatch", "action": "dispatch",
                   "id": "j1", "backend": "acme"})["data"]["job"]
    assert job["status"] != "done"
    kiln.op({"op": "gen_pipeline_graph", "action": "declare", "name": "g",
             "stages": [{"name": "gen", "kind": "text_to_3d",
                         "inputs": ["source"], "outputs": ["asset"]}]})
    run = kiln.op({"op": "gen_pipeline_graph", "action": "run",
                   "name": "g"})["data"]["run"]
    assert run["stages"][0]["status"] == "external"
