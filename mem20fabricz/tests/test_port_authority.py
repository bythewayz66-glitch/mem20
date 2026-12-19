"""Tests for the James / Port Authority evidence collector.

Grounding: the socket census fixture is a verbatim capture of the LIVE
mem20 host (jnet1) taken 2026-12-04 — ``ss -H -ltnp`` (38 lines) and
``ss -H -lunp`` (17 lines) — plus the captured ``systemctl show`` output
for the 10 required units, all ``ActiveState=active``. The collector is
tested against that real census, not invented data: a clean classification
of the real host must PASS, and a single altered line must BLOCK.

The replay seams (``tcp_text`` / ``udp_text`` / ``systemctl_text_by_unit``)
exist so a captured scan can be re-audited exactly; they are the same seams
the CLI's ``--tcp-file`` / ``--udp-file`` / ``--systemctl-file`` expose.
"""
import hashlib
import json
import sqlite3
import sys
from pathlib import Path

import pytest

from mem20fabricz import port_authority, port_registry
from mem20fabricz.runtime import main as fabric_main

FIXTURES = Path(__file__).parent / "fixtures"
VENDORED_BLOCK47_SHA256 = "14283a2931fda3dc82918f0acdd02f27995e814fe5cd4fd7522ed068fb74ca85"


def _read(name: str) -> str:
    return (FIXTURES / name).read_text(encoding="utf-8")


def _tcp() -> str:
    return _read("jnet1-ss-tcp.txt")


def _udp() -> str:
    return _read("jnet1-ss-udp.txt")


def _units() -> dict:
    return port_authority.parse_systemctl_sections(
        _read("jnet1-systemctl-required.txt")
    )


def _collect(tmp_path, tcp=None, udp=None, units=None, **kw):
    return port_authority.collect(
        evidence_root=tmp_path / "evidence",
        db_path=tmp_path / "evidence.sqlite3",
        tcp_text=_tcp() if tcp is None else tcp,
        udp_text=_udp() if udp is None else udp,
        systemctl_text_by_unit=_units() if units is None else units,
        **kw,
    )


# --------------------------------------------------------------------------
# Harvested primitives: sha + runner (block 47, verbatim)
# --------------------------------------------------------------------------

def test_sha_bytes_known_vectors():
    assert port_authority.sha_bytes(b"") == hashlib.sha256(b"").hexdigest()
    assert port_authority.sha_bytes(b"mem20") == hashlib.sha256(b"mem20").hexdigest()


def test_sha_file_matches_bytes(tmp_path):
    path = tmp_path / "probe.txt"
    path.write_bytes(b"james port authority\n")
    assert port_authority.sha_file(path) == hashlib.sha256(b"james port authority\n").hexdigest()


def test_run_executes_a_real_command():
    out = port_authority.run(sys.executable, "-c", "print('ok')")
    assert out.stdout.strip() == "ok"
    assert out.returncode == 0
    with pytest.raises(Exception):
        port_authority.run(sys.executable, "-c", "raise SystemExit(3)")


def test_vendored_block47_is_byte_identical_to_the_export():
    vendored = Path(port_authority.__file__).parent / "port_authority_source_block47.bash"
    assert port_authority.sha_file(vendored) == VENDORED_BLOCK47_SHA256


# --------------------------------------------------------------------------
# Registry: the canonical map
# --------------------------------------------------------------------------

def test_registry_policy_hash_is_deterministic():
    assert port_registry.allocation_policy_sha256() == port_registry.allocation_policy_sha256()
    assert len(port_registry.allocation_policy_sha256()) == 64


def test_registry_required_is_a_subset_of_canonical():
    canonical = set(port_registry.CANONICAL)
    for protocol, port, service in port_registry.REQUIRED:
        assert (protocol, port) in canonical
        assert port_registry.CANONICAL[(protocol, port)] == service
        assert service in port_registry.REQUIRED_UNITS


def test_registry_report_shape():
    report = port_registry.registry_report()
    assert report["schema"] == "mem20.port-authority.registry.v1"
    assert report["allocation_policy_sha256"] == port_registry.allocation_policy_sha256()
    assert report["canonical"]["tcp/8082"] == "mcp-server"
    assert report["canonical"]["tcp/11434"] == "llama-server"
    assert len(report["required"]) == 10


# --------------------------------------------------------------------------
# Classification against the real live census
# --------------------------------------------------------------------------

def test_classify_live_jnet1_census_is_clean():
    result = port_authority.classify_listeners(_tcp(), _udp())
    assert result["unknown"] == []
    assert result["missing_required"] == []
    assert len(result["listeners"]) == 38 + 17
    by_port = {(e["protocol"], e["port"]): e for e in result["listeners"]}
    assert by_port[("tcp", 8082)]["service_code"] == "mcp-server"
    assert by_port[("tcp", 8080)]["service_code"] == "mcp-server-health"
    assert by_port[("tcp", 8890)]["service_code"] == "mem20controlz"
    assert by_port[("tcp", 8891)]["service_code"] == "mem20shopz"
    assert by_port[("tcp", 8892)]["service_code"] == "scoreboard"
    assert by_port[("tcp", 8893)]["service_code"] == "mem20storez"
    assert by_port[("tcp", 8894)]["service_code"] == "mem20docsz"
    assert by_port[("tcp", 8895)]["service_code"] == "teamz-ui"
    assert by_port[("tcp", 8896)]["service_code"] == "cueliez-web"
    assert by_port[("tcp", 8897)]["service_code"] == "teamz-agent"
    assert by_port[("tcp", 11434)]["service_code"] == "llama-server"
    assert by_port[("tcp", 22)]["service_code"] == "sshd.service"
    assert by_port[("tcp", 4200)]["service_code"] == "ad-hoc-http-server-interstice"
    assert by_port[("tcp", 44961)]["service_code"] == "containerd-runtime"
    assert by_port[("tcp", 44961)]["runtime_managed"] is True
    assert by_port[("tcp", 43503)]["service_code"] == "tailscaled-runtime"
    assert by_port[("udp", 36802)]["service_code"] == "kdeconnectd-runtime"
    assert by_port[("udp", 546)]["service_code"] == "NetworkManager-dhcpv6"
    # internet-reachable binds are reported, not hidden
    assert by_port[("tcp", 8082)]["internet_reachable"] is True
    assert by_port[("tcp", 8890)]["internet_reachable"] is False
    # the ad-hoc listener is surfaced, not silently legitimised
    assert len(result["ad_hoc"]) == 1
    assert result["ad_hoc"][0]["port"] == 4200


def test_classify_unknown_listener_is_unclassified():
    rogue = (
        'LISTEN 0      5                          0.0.0.0:9999 0.0.0.0:* '
        'users:(("mystery",pid=4242,fd=3))\n'
    )
    result = port_authority.classify_listeners(_tcp() + rogue, _udp())
    assert len(result["unknown"]) == 1
    assert result["unknown"][0]["reason"] == "unclassified-listener"
    assert result["unknown"][0]["local"] == "0.0.0.0:9999"


def test_classify_missing_process_attribution():
    stripped = _tcp().replace(' users:(("python",pid=1074,fd=6))', '', 1)
    result = port_authority.classify_listeners(stripped, _udp())
    assert len(result["unknown"]) == 1
    assert result["unknown"][0]["reason"] == "missing-process-attribution"
    assert result["unknown"][0]["local"] == "0.0.0.0:3000"


def test_classify_unparseable_and_bad_address_lines():
    result = port_authority.classify_listeners("garbage line\n", "")
    assert result["unknown"][0]["reason"] == "unparseable"
    result = port_authority.classify_listeners(
        "LISTEN 0 5 not-an-address 0.0.0.0:* users:((\"x\",pid=1,fd=1))\n", ""
    )
    assert result["unknown"][0]["reason"] == "bad-local-address"


def test_classify_missing_required_listener():
    without_mcp = "\n".join(
        line for line in _tcp().splitlines() if ":8082 " not in line
    ) + "\n"
    result = port_authority.classify_listeners(without_mcp, _udp())
    assert result["unknown"] == []
    assert result["missing_required"] == [
        {"protocol": "tcp", "port": 8082, "service": "mcp-server"}
    ]


# --------------------------------------------------------------------------
# systemd unit check (block 47's JMCP gate, retargeted)
# --------------------------------------------------------------------------

def test_parse_systemctl_show():
    props = port_authority.parse_systemctl_show(
        "ActiveState=active\nSubState=running\nResult=success\nNRestarts=0\nExecMainStatus=0\n"
    )
    assert props == {
        "ActiveState": "active",
        "SubState": "running",
        "Result": "success",
        "NRestarts": "0",
        "ExecMainStatus": "0",
    }


def test_check_required_units_replay_all_active():
    check = port_authority.check_required_units(_units())
    assert check["checked"] is True
    assert check["inactive"] == []
    assert check["units"]["mcp-server"]["ActiveState"] == "active"
    assert len(check["units"]) == 10


def test_check_required_units_inactive_is_reported():
    units = _units()
    units["scoreboard"] = units["scoreboard"].replace(
        "ActiveState=active", "ActiveState=failed"
    )
    check = port_authority.check_required_units(units)
    assert check["inactive"] == ["scoreboard"]


def test_check_required_units_skips_without_systemctl(monkeypatch):
    def _boom(*args, **kwargs):
        raise FileNotFoundError("no systemctl here")
    check = port_authority.check_required_units(None, runner=_boom)
    assert check["checked"] is False
    assert "systemctl not available" in check["reason"]


# --------------------------------------------------------------------------
# Full collection: evidence dir + SQLite DB, fail-closed
# --------------------------------------------------------------------------

def test_collect_end_to_end_pass(tmp_path):
    result = _collect(tmp_path)
    assert result["status"] == "PASSED"
    assert result["exit_code"] == 0
    assert result["listener_count"] == 55
    assert result["port_authority_active"] == "RESOLVED"
    assert result["allocation_policy_sha256"] == port_registry.allocation_policy_sha256()
    evidence = Path(result["evidence"])
    assert (evidence / "all-listening-sockets.txt").is_file()
    assert (evidence / "listener-classification.json").is_file()
    assert (evidence / "registry-validation.json").is_file()
    assert (evidence / "required-units.json").is_file()
    assert not (evidence / "UNCLASSIFIED.json").exists()
    # every recorded hash re-derives from the artifact on disk
    assert result["scan_sha256"] == port_authority.sha_file(
        evidence / "all-listening-sockets.txt"
    )
    assert result["exposure_sha256"] == port_authority.sha_file(
        evidence / "listener-classification.json"
    )
    assert result["registry_validation_sha256"] == port_authority.sha_file(
        evidence / "registry-validation.json"
    )
    # the DB holds the census, the listeners, and a RESOLVED receipt
    db = sqlite3.connect(str(tmp_path / "evidence.sqlite3"))
    db.row_factory = sqlite3.Row
    census = db.execute("SELECT * FROM port_census").fetchall()
    assert len(census) == 1
    assert census[0]["status"] == "PASSED"
    assert census[0]["listener_count"] == 55
    assert census[0]["evidence_sha256"] == result["scan_sha256"]
    assert db.execute("SELECT COUNT(*) FROM port_listeners").fetchone()[0] == 55
    receipts = db.execute("SELECT * FROM port_authority_receipts").fetchall()
    assert len(receipts) == 1
    assert receipts[0]["blocker_status"] == "RESOLVED"
    assert receipts[0]["allocation_policy_sha256"] == port_registry.allocation_policy_sha256()
    blockers = db.execute("SELECT * FROM port_blockers").fetchall()
    assert len(blockers) == 1
    assert blockers[0]["status"] == "RESOLVED"
    db.close()


def test_collect_second_run_takes_an_online_backup(tmp_path):
    first = _collect(tmp_path)
    assert first["status"] == "PASSED"
    assert first["backup"] is None  # no DB existed to back up on the first run
    second = _collect(tmp_path)
    assert second["status"] == "PASSED"
    assert second["backup"] is not None
    backup = Path(second["backup"])
    assert backup.is_file()
    assert second["backup_sha256"] == port_authority.sha_file(backup)
    # the backup is a real SQLite DB holding the first census
    db = sqlite3.connect(str(backup))
    assert db.execute("SELECT COUNT(*) FROM port_census").fetchone()[0] == 1
    db.close()


def test_collect_unknown_listener_blocks_and_writes_no_db_rows(tmp_path):
    rogue = (
        'LISTEN 0      5                          0.0.0.0:9999 0.0.0.0:* '
        'users:(("mystery",pid=4242,fd=3))\n'
    )
    result = _collect(tmp_path, tcp=_tcp() + rogue)
    assert result["status"] == "BLOCKED"
    assert result["exit_code"] == 2
    assert "database was NOT changed" in result["reason"]
    assert len(result["unclassified"]) == 1
    evidence = Path(result["evidence"])
    assert (evidence / "UNCLASSIFIED.json").is_file()
    assert json.loads((evidence / "UNCLASSIFIED.json").read_text()) == result["unclassified"]
    # fail-closed: the database was never created, let alone written
    assert not (tmp_path / "evidence.sqlite3").exists()


def test_collect_missing_required_blocks(tmp_path):
    without_mcp = "\n".join(
        line for line in _tcp().splitlines() if ":8082 " not in line
    ) + "\n"
    result = _collect(tmp_path, tcp=without_mcp)
    assert result["status"] == "BLOCKED"
    assert result["exit_code"] == 2
    assert result["missing_required"] == [
        {"protocol": "tcp", "port": 8082, "service": "mcp-server"}
    ]
    assert not (tmp_path / "evidence.sqlite3").exists()


def test_collect_inactive_required_unit_blocks(tmp_path):
    units = _units()
    units["llama-server"] = units["llama-server"].replace(
        "ActiveState=active", "ActiveState=inactive"
    )
    result = _collect(tmp_path, units=units)
    assert result["status"] == "BLOCKED"
    assert result["exit_code"] == 2
    assert result["inactive_units"] == ["llama-server"]
    assert not (tmp_path / "evidence.sqlite3").exists()


def test_collect_second_run_with_same_stamp_takes_a_suffixed_dir(tmp_path, monkeypatch):
    monkeypatch.setattr(port_authority, "stamp_now", lambda: "20261204T000000Z")
    first = _collect(tmp_path)
    assert first["status"] == "PASSED"
    assert Path(first["evidence"]).name == "port-authority-20261204T000000Z"
    # a second run in the same stamp second never overwrites the first
    # run's evidence: it takes the next free suffixed dir instead
    second = _collect(tmp_path)
    assert second["status"] == "PASSED"
    assert Path(second["evidence"]).name == "port-authority-20261204T000000Z-1"
    assert (tmp_path / "evidence" / "port-authority-20261204T000000Z" / "listener-classification.json").is_file()
    assert (tmp_path / "evidence" / "port-authority-20261204T000000Z-1" / "listener-classification.json").is_file()


# --------------------------------------------------------------------------
# Re-audit + integrity verification of an evidence dir
# --------------------------------------------------------------------------

def test_audit_evidence_passes_then_fails_on_tamper(tmp_path):
    result = _collect(tmp_path)
    evidence = Path(result["evidence"])
    audit = port_authority.audit_evidence(evidence)
    assert audit["status"] == "PASSED"
    assert audit["exit_code"] == 0
    assert audit["listener_count"] == 55
    # tamper with the raw scan: drop the mcp-server line
    raw = evidence / "all-listening-sockets.txt"
    tampered = "\n".join(
        line for line in raw.read_text().splitlines() if ":8082 " not in line
    ) + "\n"
    raw.write_text(tampered)
    audit = port_authority.audit_evidence(evidence)
    assert audit["status"] == "BLOCKED"
    assert audit["missing_required"] == [
        {"protocol": "tcp", "port": 8082, "service": "mcp-server"}
    ]
    assert audit["hash_verification"]["ok"] is False


def test_verify_evidence_reports_missing_and_mismatched(tmp_path):
    result = _collect(tmp_path)
    evidence = Path(result["evidence"])
    assert port_authority.verify_evidence(evidence)["ok"] is True
    (evidence / "required-units.json").unlink()
    check = port_authority.verify_evidence(evidence)
    assert check["ok"] is False
    assert "missing artifact: required-units.json" in check["problems"]
    classification = evidence / "listener-classification.json"
    classification.write_text(classification.read_text() + " ")
    check = port_authority.verify_evidence(evidence)
    assert check["ok"] is False
    assert any("exposure hash" in p for p in check["problems"])


def test_audit_evidence_rejects_a_dir_without_a_scan(tmp_path):
    empty = tmp_path / "empty"
    empty.mkdir()
    audit = port_authority.audit_evidence(empty)
    assert audit["status"] == "BLOCKED"
    assert "no all-listening-sockets.txt" in audit["reason"]


# --------------------------------------------------------------------------
# Live scan smoke test: the collector inspects real state on this host.
# The dev host is not the mem20 host, so the honest outcome is BLOCKED with
# a well-formed evidence dir — the test asserts the shape, not a pass.
# --------------------------------------------------------------------------

def test_collect_live_scan_reports_real_state(tmp_path):
    import shutil
    # ss (iproute2) is a declared runtime dependency of the live collector
    # (scan_sockets has no fallback by design) and CI provisions it; a host
    # without it is a broken environment, not a skip.
    assert shutil.which("ss") is not None, (
        "ss not found: install iproute2 (the live port-authority collector "
        "requires it)")
    result = port_authority.collect(
        evidence_root=tmp_path / "evidence",
        db_path=tmp_path / "evidence.sqlite3",
        systemctl_text_by_unit={},  # no units: every required unit unaccounted
    )
    assert result["status"] in ("PASSED", "BLOCKED")
    assert result["exit_code"] in (0, 2)
    evidence = Path(result["evidence"])
    assert (evidence / "all-listening-sockets.txt").is_file()
    assert result["scan_sha256"] == port_authority.sha_file(
        evidence / "all-listening-sockets.txt"
    )


# --------------------------------------------------------------------------
# CLI (python -m mem20fabricz port-authority ...)
# --------------------------------------------------------------------------

def test_cli_registry(tmp_path, capsys):
    assert fabric_main(["port-authority", "registry"]) == 0
    out = json.loads(capsys.readouterr().out)
    assert out["canonical"]["tcp/8082"] == "mcp-server"


def test_cli_collect_replay_passes(tmp_path, capsys):
    tcp_file = tmp_path / "tcp.txt"
    udp_file = tmp_path / "udp.txt"
    ctl_file = tmp_path / "ctl.txt"
    tcp_file.write_text(_tcp())
    udp_file.write_text(_udp())
    ctl_file.write_text(_read("jnet1-systemctl-required.txt"))
    rc = fabric_main([
        "port-authority", "collect",
        "--evidence-root", str(tmp_path / "evidence"),
        "--db", str(tmp_path / "evidence.sqlite3"),
        "--tcp-file", str(tcp_file),
        "--udp-file", str(udp_file),
        "--systemctl-file", str(ctl_file),
    ])
    assert rc == 0
    result = json.loads(capsys.readouterr().out)
    assert result["status"] == "PASSED"
    assert result["listener_count"] == 55


def test_cli_collect_replay_blocks_on_unknown(tmp_path, capsys):
    tcp_file = tmp_path / "tcp.txt"
    tcp_file.write_text(_tcp() + 'LISTEN 0 5 0.0.0.0:9999 0.0.0.0:* users:(("mystery",pid=1,fd=1))\n')
    (tmp_path / "udp.txt").write_text(_udp())
    (tmp_path / "ctl.txt").write_text(_read("jnet1-systemctl-required.txt"))
    rc = fabric_main([
        "port-authority", "collect",
        "--evidence-root", str(tmp_path / "evidence"),
        "--db", str(tmp_path / "evidence.sqlite3"),
        "--tcp-file", str(tcp_file),
        "--udp-file", str(tmp_path / "udp.txt"),
        "--systemctl-file", str(tmp_path / "ctl.txt"),
    ])
    assert rc == 2
    result = json.loads(capsys.readouterr().out)
    assert result["status"] == "BLOCKED"
    assert result["unclassified"][0]["reason"] == "unclassified-listener"


def test_cli_audit_and_verify(tmp_path, capsys):
    collected = _collect(tmp_path)
    evidence = collected["evidence"]
    assert fabric_main(["port-authority", "audit", evidence]) == 0
    audit = json.loads(capsys.readouterr().out)
    assert audit["status"] == "PASSED"
    assert fabric_main(["port-authority", "verify", evidence]) == 0
    verify = json.loads(capsys.readouterr().out)
    assert verify["ok"] is True
