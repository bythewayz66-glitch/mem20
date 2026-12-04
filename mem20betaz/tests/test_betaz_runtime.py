"""Tests for the mem20betaz runtime: store, service, CLI, HTTP API.

The service is exercised with a FakeTransport and FakeAccountBackend, so
no live calls happen here. Peer checks in status/doctor call the real
peer modules; those are failure-tolerant by design, so the tests assert
structure, not peer health.
"""

from __future__ import annotations

import json
import threading

import pytest

from mem20betaz import domain
from mem20betaz.domain import FakeAccountBackend, FakeSigner, FakeTransport, json_response
from mem20betaz.runtime import FindingsStore, Service, make_server


@pytest.fixture()
def store_path(tmp_path):
    return tmp_path / "betaz.sqlite3"


@pytest.fixture()
def service(store_path):
    return Service(store_path, transport=FakeTransport(),
                   accounts=FakeAccountBackend(), signer=FakeSigner())


def _passing_shop_transport(accounts=None):
    transport = FakeTransport()
    transport.add("GET", "/api/health", json_response(200, {"status": "ok"}))
    transport.add("GET", "/api/readiness", json_response(200, {"catalog": {}, "events": {}}))
    transport.add("GET", "/api/catalog", json_response(200, {
        "currency": "USD",
        "groups": [{"id": "g", "title": "G", "blurb": "",
                    "skus": [{"id": "photo-memory", "group": "g", "name": "Photo",
                              "kind": "one_time", "price_id": "price_1", "amount_cents": 1499}],
                    "count": 1, "configured_count": 1}],
        "summary": {}, "mode": "live"}))
    def checkout(method, path, headers, body):
        if headers.get("Authorization") == "Bearer betaz-invalid-token":
            return json_response(401, {"detail": "invalid or expired session"})
        return json_response(409, {"detail": "no such SKU"})

    transport.add("POST", "/api/checkout", checkout)
    seen: list[str] = []

    def webhook(method, path, headers, body):
        # Mirror the real server: verify first, parse second.
        sig = headers.get("stripe-signature")
        if not sig:
            return json_response(400, {"ok": False, "error": "no Stripe-Signature header"})
        if sig == "t=1700000000,v1=deadbeef":
            return json_response(400, {"ok": False, "error": "signature verification failed"})
        event = json.loads(body)
        if event.get("type") != "checkout.session.completed":
            return json_response(200, {"ok": True, "event_id": event.get("id"), "action": "ignored"})
        if event["id"] in seen:
            return json_response(200, {"ok": True, "event_id": event["id"],
                                       "action": "duplicate-refused", "provisioned": False})
        seen.append(event["id"])
        if accounts is not None:
            username = event["data"]["object"]["metadata"]["mem20_account"]
            accounts.grant(username, event["data"]["object"]["metadata"]["sku_id"])
        return json_response(200, {"ok": True, "event_id": event["id"],
                                   "action": "provisioned", "provisioned": True})

    transport.add("POST", "/api/webhooks/stripe", webhook)
    return transport


class TestFindingsStore:
    def test_record_and_read_round_trip(self, store_path):
        store = FindingsStore(store_path)
        results = [domain.run_probe("shop_health", domain.ProbeContext(
            transport=_passing_shop_transport(), accounts=FakeAccountBackend(),
            signer=FakeSigner(),
            bases={n: i["base"] for n, i in domain.SURFACES.items()}))]
        run_id = store.record_run("shop", results)
        assert run_id == 1
        run = store.get_run(run_id)
        assert run["total"] == 1 and run["passed"] == 1
        findings = store.findings(run_id)
        assert len(findings) == 1
        assert findings[0]["probe_id"] == "shop_health"
        assert findings[0]["status"] == "pass"
        assert isinstance(findings[0]["evidence"], dict)
        counts = store.counts()
        assert counts == {"runs": 1, "findings": 1, "failing": 0}

    def test_failing_lists_failures_only(self, store_path):
        store = FindingsStore(store_path)
        transport = FakeTransport()
        transport.add("GET", "/api/health", json_response(500, {"detail": "boom"}))
        ctx = domain.ProbeContext(transport=transport, accounts=FakeAccountBackend(),
                                  signer=FakeSigner(),
                                  bases={n: i["base"] for n, i in domain.SURFACES.items()})
        results = [domain.run_probe("shop_health", ctx)]
        store.record_run("shop", results)
        assert store.counts()["failing"] == 1
        assert [f["probe_id"] for f in store.failing()] == ["shop_health"]


class TestService:
    def test_status_shape(self, service):
        status = service.status()
        assert status["subsystem"] == "mem20betaz"
        assert "peers" in status and "stored" in status
        assert status["probes"] == 33
        assert set(status["peers"]) == {
            "shop_catalog", "account_entitlements", "control_dreams",
            "docs_pages", "sitemap_policy", "toolchest_inventory"}

    def test_doctor_shape(self, service):
        doctor = service.doctor()
        assert doctor["transport"] == "FakeTransport"
        assert doctor["accounts_available"] is True
        assert doctor["signer_available"] is True
        assert set(doctor["bases"]) == set(domain.SURFACES)

    def test_probe_records_run_and_report(self, service):
        service._transport = _passing_shop_transport(service._accounts)
        outcome = service.probe("shop")
        assert outcome["total"] == 12
        assert outcome["run_id"] == 1
        report = service.report(outcome["run_id"])
        assert report["run"]["id"] == 1
        assert len(report["findings"]) == 12
        assert report["ok"] is True

    def test_probe_single_probe_id(self, service):
        service._transport = _passing_shop_transport(service._accounts)
        outcome = service.probe("shop_health")
        assert outcome["total"] == 1
        assert outcome["counts"]["pass"] == 1

    def test_report_empty_store(self, service):
        report = service.report()
        assert report["run"] is None
        assert report["findings"] == []


class TestCli:
    def test_version_flag(self):
        from mem20betaz import cli

        assert cli.main(["--version"]) == 0

    def test_status_doctor_report_commands(self, tmp_path):
        from mem20betaz import cli

        store = str(tmp_path / "cli.sqlite3")
        assert cli.main(["--store", store, "status"]) == 0
        assert cli.main(["--store", store, "doctor"]) == 0
        assert cli.main(["--store", store, "report"]) == 0

    def test_help(self):
        from mem20betaz import cli

        assert cli.main([]) == 0


class TestHttpApi:
    def test_health_and_status_endpoints(self, tmp_path):
        server = make_server("127.0.0.1", 0, tmp_path / "http.sqlite3")
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            import urllib.request

            base = f"http://127.0.0.1:{server.server_port}"
            with urllib.request.urlopen(f"{base}/api/health", timeout=5) as resp:
                assert json.loads(resp.read()) == {"ok": True}
            with urllib.request.urlopen(f"{base}/", timeout=5) as resp:
                assert resp.status == 200
                assert b"Betaz" in resp.read()
            with urllib.request.urlopen(f"{base}/api/report", timeout=5) as resp:
                assert json.loads(resp.read())["run"] is None
        finally:
            server.shutdown()
            server.server_close()
