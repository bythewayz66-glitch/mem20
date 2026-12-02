import importlib
import tempfile

MOD="mem20ccorpz.members.mem20audiovoiceandmusicpipelinez"


def _m():
    return importlib.import_module(MOD + ".domain")


def _eco():
    return importlib.import_module(MOD + ".ecosystem")


def test_mix():
    m = _m()
    r = m.mix_tracks([{"id": "a", "samples": [1, 2]}])
    assert "tracks" in r and r["master_gain"] == 1.0


def test_normalize():
    m = _m()
    r = m.normalize([0.5, 1.0], -3)
    assert len(r) == 2 and max(abs(x) for x in r) > 0


def test_sync():
    m = _m()
    r = m.sync_to_beat(10, 120)
    assert r["beats"] > 0 and r["interval_s"] > 0


def test_export():
    m = _m()
    r = m.export_format([1, 2], "wav")
    assert r["format"] == "wav" and r["sample_rate"] == 44100


def test_master():
    m = _m()
    r = m.mastering_chain(["limit"], [1.5, -1.5])
    assert all(abs(x) <= 0.99 for x in r)


def test_ecosystem_asset_intake_real_values():
    # Honest red (Wave 2 audit correction): the adapter imports
    # mem20pipez.domain, a host module that was never written — the host's
    # domain lives in pipes/*/domain.py, not in a host domain.py. The
    # adapter reports the upstream failure instead of crashing.
    eco = _eco()
    r = eco.asset_intake_plan([{"id": "vox.wav", "name": "vox.wav", "type": "audio", "size": 512}])
    assert r["ok"] is False
    assert r["subsystem"] == "mem20pipez"
    assert "mem20pipez.domain" in r["error"]


def test_ecosystem_production_schedule_real_values():
    # Honest red (Wave 2 audit correction): the adapter imports
    # resource_allocation / schedule_projects / studio_health from
    # mem20studioz.domain, but that module only defines studio_report /
    # probe / estate_context. The adapter reports the upstream failure.
    eco = _eco()
    r = eco.production_schedule([{"id": "mix", "effort": 1}, {"id": "master", "effort": 1}], capacity=2)
    assert r["ok"] is False
    assert r["subsystem"] == "mem20studioz"
    assert "resource_allocation" in r["error"]


def test_ecosystem_content_binding_real_values():
    eco = _eco()
    r = eco.content_binding("subtitle bind", [{"text": "voice"}])
    assert r["ok"] is True
    assert r["subsystem"] == "mem20loreragcontentgeneratorz"
    assert r["output_len"] > 0
    assert "quality" in r


def test_ecosystem_model_fusion_real_values():
    eco = _eco()
    r = eco.model_fusion([{"name": "a", "output": 0.7, "confidence": 0.9}, {"name": "b", "output": 0.6, "confidence": 0.8}])
    assert r["ok"] is True
    assert r["subsystem"] == "mem20livemodelfusionz"
    assert "fused" in r and "health" in r


def test_ecosystem_pipeline_optimization_real_values():
    # Honest red (Wave 2 audit correction): same missing mem20pipez.domain
    # as asset_intake — see test_ecosystem_asset_intake_real_values.
    eco = _eco()
    r = eco.pipeline_optimization([{"id": "master", "size": 256}])
    assert r["ok"] is False
    assert r["subsystem"] == "mem20pipez"
    assert "mem20pipez.domain" in r["error"]


def test_ecosystem_publish_events_real_values():
    eco = _eco()
    r = eco.publish_events("avmp-test", [{"type": "ready", "payload": {"ok": True}}])
    assert r["ok"] is True
    assert r["subsystem"] == "mem20eventstreamsuperhighwayz"
    assert r["published"] == 1


def test_pipeline_report_and_probe_real_integrations():
    # Three peers are live (content_binding, model_fusion, publish_events);
    # three are honest reds (asset_intake, production_schedule,
    # pipeline_optimization — see the ecosystem tests above). The report
    # still computes real values and the probe still reports all six.
    m = _m()
    report = m.pipeline_report(tracks=[{"id": "vox", "samples": [0.1, 0.2]}], samples=[0.5, 1.0], prompt="bind")
    assert report["export"]["format"] == "wav"
    peers = report["peers"]
    assert len(peers) == 6
    for ok_name in ("content_binding", "model_fusion", "publish_events"):
        assert peers[ok_name]["ok"] is True, (ok_name, peers[ok_name])
    for red_name in ("asset_intake", "production_schedule", "pipeline_optimization"):
        assert peers[red_name]["ok"] is False, (red_name, peers[red_name])
        assert "error" in peers[red_name]
    assert report["ok"] is False
    probe = m.probe()
    assert probe["ok"] is False
    assert len(probe["checks"]) == 6


def test_estate_context_compat_real_report():
    m = _m()
    ctx = m.estate_context()
    assert ctx["engine_status_checked"] is True
    assert ctx["peer_count"] == 6
