"""Behavioural tests for mem20patriciaz.

Patricia must prove her gates against live state — real files, real git,
real pytest runs — and must refuse every registry mutation that does not
arrive through her with a fresh, valid Judy attestation.
"""

from __future__ import annotations

import json
import subprocess
from pathlib import Path

import pytest

from mem20judyz import attest as judy
from mem20patriciaz import cli, gates, registry
from mem20patriciaz.repair import repair_to_gate_a

README = """# Roadmaps Registry

## Roadmap Index

| Roadmap | File | Status | Phases | Docs |
|---------|------|--------|--------|------|
| **existing** | `existing.json` | planned | 0/1 | N/A |

---
"""


def _write(path: Path, data: dict) -> Path:
    path.write_text(json.dumps(data, indent=2), encoding="utf-8")
    return path


def _good_candidate(name="gov-test"):
    return {"name": name,
            "description": "A test roadmap for Patricia.",
            "created": "2026-12-04T00:00:00+00:00",
            "phases": [
                {"name": "design", "status": "planned", "provenance": "ai",
                 "human_gate": False, "dependencies": []},
                {"name": "owner sign-off", "status": "planned",
                 "provenance": "human", "human_gate": True,
                 "dependencies": ["design"]},
            ]}


@pytest.fixture
def root(tmp_path):
    (tmp_path / "roadmaps").mkdir()
    (tmp_path / "roadmaps" / "README.md").write_text(README, encoding="utf-8")
    subprocess.run(["git", "init", "-q", str(tmp_path)], check=True)
    subprocess.run(["git", "-C", str(tmp_path), "config", "user.email",
                    "test@mem20.local"], check=True)
    subprocess.run(["git", "-C", str(tmp_path), "config", "user.name",
                    "Test"], check=True)
    (tmp_path / "impl.py").write_text("VALUE = 1\n", encoding="utf-8")
    (tmp_path / "test_impl.py").write_text(
        "from impl import VALUE\n\ndef test_value():\n    assert VALUE == 1\n",
        encoding="utf-8")
    subprocess.run(["git", "-C", str(tmp_path), "add", "-A"], check=True)
    subprocess.run(["git", "-C", str(tmp_path), "commit", "-qm", "seed"],
                   check=True)
    return tmp_path


def _attest_ok(root, candidate: Path):
    record = judy.attest_candidate(candidate, root)
    assert record.verdict == "pass", [c.detail for c in record.checks
                                      if not c.passed]
    return record.id


# ---------------------------------------------------------------- Gate A
def test_gate_a_passes_good_candidate(root, tmp_path):
    candidate = _write(tmp_path / "cand.json", _good_candidate())
    result = gates.gate_a(candidate, root)
    assert result.passed
    assert result.coverage == 1.0


def test_gate_a_fails_below_full_coverage(root, tmp_path):
    data = _good_candidate()
    del data["phases"][0]["provenance"]
    candidate = _write(tmp_path / "cand.json", data)
    result = gates.gate_a(candidate, root)
    assert not result.passed
    assert result.coverage < 1.0


def test_gate_a_requires_evidence_for_completed_phases(root, tmp_path):
    data = _good_candidate()
    data["phases"][0]["status"] = "completed"
    candidate = _write(tmp_path / "cand.json", data)
    result = gates.gate_a(candidate, root)
    assert not result.passed
    failed = [c.name for c in result.checks if not c.passed]
    assert "completed-phases-have-evidence" in failed


# ---------------------------------------------------------------- Gate B
def _completed_candidate(root, tmp_path, name="gov-test"):
    data = _good_candidate(name)
    data["phases"][0] = {
        "name": "design", "status": "completed", "provenance": "ai",
        "human_gate": False, "dependencies": [],
        "evidence": {"files": ["test_impl.py"]},
        "implemented_files": ["impl.py"], "tests": ["test_impl.py"]}
    return _write(tmp_path / "cand.json", data)


def test_gate_b_passes_when_implementation_is_real(root, tmp_path):
    candidate = _completed_candidate(root, tmp_path)
    result = gates.gate_b(candidate, root)
    assert result.passed, [c.detail for c in result.checks if not c.passed]


def test_gate_b_fails_when_implemented_file_is_missing(root, tmp_path):
    candidate = _completed_candidate(root, tmp_path)
    data = json.loads(candidate.read_text(encoding="utf-8"))
    data["phases"][0]["implemented_files"] = ["no-such-file.py"]
    candidate = _write(tmp_path / "cand2.json", data)
    result = gates.gate_b(candidate, root)
    assert not result.passed


def test_gate_b_fails_on_uncommitted_implementation(root, tmp_path):
    candidate = _completed_candidate(root, tmp_path)
    (root / "impl.py").write_text("VALUE = 2\n", encoding="utf-8")
    result = gates.gate_b(candidate, root)
    assert not result.passed
    failed = [c.name for c in result.checks if not c.passed]
    assert any("committed" in name for name in failed)


def test_gate_b_fails_when_code_phase_has_no_tests(root, tmp_path):
    candidate = _completed_candidate(root, tmp_path)
    data = json.loads(candidate.read_text(encoding="utf-8"))
    data["phases"][0]["tests"] = []
    candidate = _write(tmp_path / "cand2.json", data)
    result = gates.gate_b(candidate, root)
    assert not result.passed


def test_gate_b_fails_when_listed_tests_fail(root, tmp_path):
    candidate = _completed_candidate(root, tmp_path)
    (root / "test_impl.py").write_text(
        "def test_broken():\n    assert False\n", encoding="utf-8")
    subprocess.run(["git", "-C", str(root), "add", "-A"], check=True)
    subprocess.run(["git", "-C", str(root), "commit", "-qm", "break test"],
                   check=True)
    result = gates.gate_b(candidate, root)
    assert not result.passed


def test_gate_b_deployed_checksum_must_match_exactly(root, tmp_path):
    candidate = _completed_candidate(root, tmp_path)
    artifact = root / "artifact.bin"
    artifact.write_bytes(b"deployed-bytes")
    import hashlib
    digest = hashlib.sha256(b"deployed-bytes").hexdigest()
    assert gates.gate_b(candidate, root, deployed_path=artifact,
                        deployed_sha256=digest).passed
    assert not gates.gate_b(candidate, root, deployed_path=artifact,
                            deployed_sha256="0" * 64).passed


# ---------------------------------------------------------------- repair
def test_repair_brings_broken_candidate_to_gate_a(root, tmp_path):
    data = _good_candidate()
    data["phases"][0] = {"name": "design"}  # no status, no label
    data["phases"].insert(0, {"name": "early gate", "status": "planned",
                              "provenance": "human", "human_gate": True})
    data["phases"].append({"name": "done-no-evidence", "status": "completed",
                           "provenance": "ai"})
    del data["created"]
    candidate = _write(tmp_path / "broken.json", data)
    assert not gates.gate_a(candidate, root).passed
    out = tmp_path / "repaired.json"
    report = repair_to_gate_a(candidate, root, out)
    assert report.passed
    assert out.is_file()
    kinds = {r.kind for r in report.repairs}
    assert {"default-status", "default-label", "tail-gates",
            "demote", "stamp-created"} <= kinds
    assert gates.gate_a(out, root).passed


def test_repair_records_gaps_it_cannot_fix(root, tmp_path):
    data = _good_candidate()
    del data["description"]
    data["phases"].append({"name": "design", "status": "planned",
                           "provenance": "ai"})
    candidate = _write(tmp_path / "broken.json", data)
    report = repair_to_gate_a(candidate, root, tmp_path / "out.json")
    assert not report.passed
    assert any("description" in gap for gap in report.gaps)
    assert any("duplicate" in gap for gap in report.gaps)


# ---------------------------------------------------------------- registry
def test_register_requires_a_valid_judy_attestation(root, tmp_path):
    reg = registry.Registry(root)
    candidate = _write(tmp_path / "cand.json", _good_candidate())
    with pytest.raises(registry.RegistryError):
        reg.register(candidate, "JUDY-NOSUCHID")
    bad = _write(tmp_path / "bad.json", {"name": "x"})
    record = judy.attest_candidate(bad, root)
    assert record.verdict == "fail"
    with pytest.raises(registry.RegistryError):
        reg.register(bad, record.id)


def test_register_update_freeze_deregister_round_trip(root, tmp_path):
    reg = registry.Registry(root)
    candidate = _write(tmp_path / "cand.json", _good_candidate())
    attestation_id = _attest_ok(root, candidate)
    result = reg.register(candidate, attestation_id, builder="test")
    assert result["ok"]
    target = root / "roadmaps" / "gov-test.json"
    assert target.is_file()
    assert "| **gov-test** |" in (root / "roadmaps" / "README.md").read_text()
    assert reg.verify_integrity()["ok"]
    # The attestation is consumed: it cannot authorize a second mutation.
    with pytest.raises(registry.RegistryError):
        reg.register(candidate, attestation_id)
    # Freeze blocks updates; unfreeze restores them.
    assert reg.freeze("gov-test")["status"] == "frozen"
    candidate2 = _write(tmp_path / "cand2.json", _good_candidate())
    fresh = _attest_ok(root, candidate2)
    with pytest.raises(registry.RegistryError):
        reg.update("gov-test", candidate2, fresh)
    assert reg.unfreeze("gov-test")["status"] == "registered"
    assert reg.update("gov-test", candidate2, fresh)["ok"]
    assert reg.deregister("gov-test", reason="test done")["ok"]
    assert not target.is_file()
    assert list((root / ".governance" / "patricia" / "deregistered").glob("*.json"))


def test_direct_write_is_detected_as_drift(root, tmp_path):
    reg = registry.Registry(root)
    candidate = _write(tmp_path / "cand.json", _good_candidate())
    reg.register(candidate, _attest_ok(root, candidate))
    (root / "roadmaps" / "gov-test.json").write_text(
        '{"name": "gov-test", "tampered": true}', encoding="utf-8")
    integrity = reg.verify_integrity()
    assert not integrity["ok"]
    assert len(integrity["drifted"]) == 1
    assert integrity["drifted"][0]["roadmap"] == "gov-test"


def test_legacy_roadmaps_report_unregistered_not_ok(root, tmp_path):
    _write(root / "roadmaps" / "legacy.json", _good_candidate("legacy"))
    reg = registry.Registry(root)
    integrity = reg.verify_integrity()
    assert not integrity["ok"]
    assert "legacy" in integrity["unregistered_legacy"]


# ---------------------------------------------------------------- certify
def test_certify_carries_judy_and_patricia_ids(root, tmp_path):
    reg = registry.Registry(root)
    candidate = _completed_candidate(root, tmp_path)
    reg.register(candidate, _attest_ok(root, candidate))
    cert_attestation = judy.attest_candidate(root / "roadmaps" / "gov-test.json", root)
    assert cert_attestation.verdict == "pass"
    result = reg.certify("gov-test", cert_attestation.id)
    assert result["ok"]
    assert result["certification_id"].startswith("PAT-")
    record = result["record"]
    assert record["judy_attestation_id"] == cert_attestation.id
    assert record["gate_a"]["passed"] and record["gate_b"]["passed"]
    assert (root / ".governance" / "patricia" / "certifications"
            / f"{result['certification_id']}.json").is_file()


def test_certify_refuses_a_failing_gate_b(root, tmp_path):
    reg = registry.Registry(root)
    candidate = _completed_candidate(root, tmp_path)
    reg.register(candidate, _attest_ok(root, candidate))
    (root / "impl.py").write_text("VALUE = 2\n", encoding="utf-8")
    cert_attestation = judy.attest_candidate(root / "roadmaps" / "gov-test.json", root)
    with pytest.raises(registry.RegistryError):
        reg.certify("gov-test", cert_attestation.id)


def test_revalidate_deployed_reopens_on_checksum_mismatch(root, tmp_path):
    reg = registry.Registry(root)
    candidate = _completed_candidate(root, tmp_path)
    reg.register(candidate, _attest_ok(root, candidate))
    artifact = root / "artifact.bin"
    artifact.write_bytes(b"deployed-bytes")
    import hashlib
    digest = hashlib.sha256(b"deployed-bytes").hexdigest()
    ok_result = reg.revalidate_deployed("gov-test", artifact, digest)
    assert ok_result["ok"] and not ok_result["reopened"]
    bad = reg.revalidate_deployed("gov-test", artifact, "0" * 64)
    assert not bad["ok"] and bad["reopened"]
    data = json.loads((root / "roadmaps" / "gov-test.json").read_text())
    assert data["phases"][0]["status"] == "in_progress"
    manifest = json.loads((root / ".governance" / "patricia"
                           / "registry-manifest.json").read_text())
    assert manifest["roadmaps"]["gov-test"]["status"] == "reopened"


def test_patricia_status_shape(root, tmp_path):
    reg = registry.Registry(root)
    status = reg.status()
    assert status["identity"] == "Patricia"
    assert status["roadmap"] == "RCR-1.0"
    assert status["state"] == "complete-governed-roadmap-operator"
    assert status["failures"] == 0
    candidate = _write(tmp_path / "cand.json", _good_candidate())
    reg.register(candidate, _attest_ok(root, candidate))
    assert reg.status()["governed_roadmaps"] == 1


# ---------------------------------------------------------------- CLI
def test_cli_gate_a_repair_status(root, tmp_path):
    candidate = _write(tmp_path / "cand.json", _good_candidate())
    assert cli.main(["--root", str(root), "gate-a", str(candidate)]) == 0
    assert cli.main(["--root", str(root), "status"]) == 0
    assert cli.main(["--version"]) == 0
    broken = _write(tmp_path / "broken.json",
                    {"name": "b", "description": "d",
                     "created": "2026-12-04T00:00:00+00:00",
                     "phases": [{"name": "only"}]})
    out = tmp_path / "fixed.json"
    assert cli.main(["--root", str(root), "repair", str(broken),
                     "--out", str(out)]) == 0
    assert cli.main(["--root", str(root), "registry-verify"]) == 0
    # --json is accepted after the subcommand as well as before it.
    assert cli.main(["--root", str(root), "status", "--json"]) == 0
    assert cli.main(["--root", str(root), "--json", "status"]) == 0
