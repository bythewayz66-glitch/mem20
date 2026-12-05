"""Behavioural tests for mem20judyz.

Judy must detect the defects she exists for and never manufacture a pass:
an attestation is bound to the exact candidate bytes and is never reused.
"""

from __future__ import annotations

import json
from pathlib import Path

import pytest

from mem20judyz import attest, cli


def _candidate(path: Path, phases, **extra) -> Path:
    data = {"name": "test-roadmap",
            "description": "A test roadmap for Judy.",
            "created": "2026-12-04T00:00:00+00:00",
            "phases": phases}
    data.update(extra)
    path.write_text(json.dumps(data), encoding="utf-8")
    return path


def _good_phases():
    return [
        {"name": "design", "status": "completed", "provenance": "ai",
         "human_gate": False, "dependencies": [],
         "evidence": {"files": []},
         "implemented_files": [], "tests": []},
        {"name": "build", "status": "in_progress", "provenance": "ai",
         "human_gate": False, "dependencies": ["design"]},
        {"name": "owner sign-off", "status": "planned", "provenance": "human",
         "human_gate": True, "dependencies": ["build"],
         "human_approval": None},
    ]


@pytest.fixture
def root(tmp_path):
    (tmp_path / "roadmaps").mkdir()
    return tmp_path


def test_good_candidate_passes_and_verifies(root, tmp_path):
    candidate = _candidate(tmp_path / "cand.json", _good_phases())
    record = attest.attest_candidate(candidate, root)
    assert record.verdict == "pass"
    assert all(c.passed for c in record.checks)
    assert (attest.attestation_store_dir(root) / f"{record.id}.json").is_file()
    result = attest.verify_attestation(attest.attestation_store_dir(root),
                                      record.id, candidate)
    assert result.ok


def test_attestation_ids_are_always_fresh(root, tmp_path):
    candidate = _candidate(tmp_path / "cand.json", _good_phases())
    first = attest.attest_candidate(candidate, root)
    second = attest.attest_candidate(candidate, root)
    assert first.id != second.id


def test_changed_candidate_invalidates_attestation(root, tmp_path):
    candidate = _candidate(tmp_path / "cand.json", _good_phases())
    record = attest.attest_candidate(candidate, root)
    data = json.loads(candidate.read_text(encoding="utf-8"))
    data["description"] = "Changed after attestation."
    candidate.write_text(json.dumps(data), encoding="utf-8")
    result = attest.verify_attestation(attest.attestation_store_dir(root),
                                      record.id, candidate)
    assert not result.ok
    assert "checksum mismatch" in result.reason


def test_unknown_attestation_id_is_invalid(root, tmp_path):
    candidate = _candidate(tmp_path / "cand.json", _good_phases())
    result = attest.verify_attestation(attest.attestation_store_dir(root),
                                      "JUDY-DOESNOTEXIST", candidate)
    assert not result.ok


def test_failed_attestation_does_not_verify(root, tmp_path):
    phases = _good_phases()
    del phases[0]["provenance"]
    candidate = _candidate(tmp_path / "cand.json", phases)
    record = attest.attest_candidate(candidate, root)
    assert record.verdict == "fail"
    result = attest.verify_attestation(attest.attestation_store_dir(root),
                                      record.id, candidate)
    assert not result.ok
    assert "not pass" in result.reason


def test_missing_ai_label_fails(root, tmp_path):
    phases = _good_phases()
    del phases[1]["provenance"]
    candidate = _candidate(tmp_path / "cand.json", phases)
    checks = {c.name: c for c in attest.run_checks(candidate, root)}
    assert not checks["ai-labeling"].passed
    assert "build" in checks["ai-labeling"].detail


def test_human_gate_before_ai_phase_fails(root, tmp_path):
    phases = [
        {"name": "owner sign-off", "status": "planned", "provenance": "human",
         "human_gate": True},
        {"name": "build", "status": "planned", "provenance": "ai",
         "human_gate": False},
    ]
    candidate = _candidate(tmp_path / "cand.json", phases)
    checks = {c.name: c for c in attest.run_checks(candidate, root)}
    assert not checks["human-gates"].passed


def test_completed_human_gate_without_approval_fails(root, tmp_path):
    phases = _good_phases()
    phases[2]["status"] = "completed"
    candidate = _candidate(tmp_path / "cand.json", phases)
    checks = {c.name: c for c in attest.run_checks(candidate, root)}
    assert not checks["human-gates"].passed


def test_unresolved_dependency_fails_but_file_dependency_passes(root, tmp_path):
    (root / "real-file.txt").write_text("x", encoding="utf-8")
    phases = _good_phases()
    phases[1]["dependencies"] = ["design", "real-file.txt"]
    candidate = _candidate(tmp_path / "cand.json", phases)
    checks = {c.name: c for c in attest.run_checks(candidate, root)}
    assert checks["dependencies"].passed
    phases[1]["dependencies"] = ["no-such-phase"]
    candidate = _candidate(tmp_path / "cand.json", phases)
    checks = {c.name: c for c in attest.run_checks(candidate, root)}
    assert not checks["dependencies"].passed


def test_duplicate_phase_names_fail(root, tmp_path):
    phases = _good_phases()
    phases.append(dict(phases[0]))
    candidate = _candidate(tmp_path / "cand.json", phases)
    checks = {c.name: c for c in attest.run_checks(candidate, root)}
    assert not checks["unique-names"].passed


def test_legacy_nested_shape_is_not_canonical(root, tmp_path):
    phases = [{"name": {"name": "Phase 1: Audit", "status": "planned"},
               "status": "planned"}]
    candidate = _candidate(tmp_path / "cand.json", phases)
    checks = {c.name: c for c in attest.run_checks(candidate, root)}
    assert not checks["normalized-structure"].passed


def test_invalid_json_is_an_error_not_a_pass(root, tmp_path):
    candidate = tmp_path / "bad.json"
    candidate.write_text("{not json", encoding="utf-8")
    with pytest.raises(ValueError):
        attest.run_checks(candidate, root)


def test_cli_attest_exit_codes(root, tmp_path):
    good = _candidate(tmp_path / "good.json", _good_phases())
    assert cli.main(["--root", str(root), "attest", str(good)]) == 0
    phases = _good_phases()
    del phases[0]["provenance"]
    bad = _candidate(tmp_path / "bad.json", phases)
    assert cli.main(["--root", str(root), "attest", str(bad)]) == 1
    assert cli.main(["--version"]) == 0


def test_cli_verify_round_trip(root, tmp_path):
    candidate = _candidate(tmp_path / "cand.json", _good_phases())
    record = attest.attest_candidate(candidate, root)
    assert cli.main(["--root", str(root), "verify", record.id,
                     str(candidate)]) == 0
    assert cli.main(["--root", str(root), "verify", "JUDY-NOSUCHID",
                     str(candidate)]) == 1
    assert cli.main(["--root", str(root), "status"]) == 0
    # --json is accepted after the subcommand as well as before it.
    assert cli.main(["--root", str(root), "status", "--json"]) == 0
    assert cli.main(["--root", str(root), "--json", "status"]) == 0
