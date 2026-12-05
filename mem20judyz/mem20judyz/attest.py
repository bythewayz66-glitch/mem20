"""Judy / FSMER attestation.

Judy (FreeStack Modular Extraction & Rehabilitation) is the mandatory
pre-Patricia compliance gate. She audits a roadmap candidate against the
governance rules, repairs nothing, and issues a checksum-bound attestation
record. The attestation is per-candidate and never reused: verifying an
attestation recomputes the candidate checksum and fails on any mismatch, and
``attest()`` always mints a fresh ID even for a candidate attested before.

Checks (from the FreeStack export, FSMER roadmaps + Aug 14 governance):
  canon          -- candidate parses, has a name and a non-empty phase list
  phase-shape    -- every phase has a name and a valid status
  unique-names   -- no duplicate phase names
  dependencies   -- every dependency resolves to a phase name or a real file
  human-gates    -- human-gate phases form the tail of the map only, and a
                    completed human gate carries a human approval
  ai-labeling    -- every phase is labeled ai or human (Jesse, Aug 13)
  metadata       -- description and created timestamp present

Judy cannot write to the registry. That authority belongs to Patricia alone.
"""

from __future__ import annotations

import json
import uuid
from dataclasses import asdict, dataclass, field
from datetime import datetime, timezone
from pathlib import Path

from .model import (
    VALID_PROVENANCE,
    VALID_STATUSES,
    load_candidate,
    normalize_candidate,
    phase_name,
    sha256_file,
)

ATTESTOR = "judy/fsmer"


@dataclass
class CheckResult:
    """One FSMER check against a real candidate."""
    name: str
    passed: bool
    detail: str
    evidence: dict = field(default_factory=dict)

    def as_dict(self) -> dict:
        return asdict(self)


@dataclass
class Attestation:
    """A checksum-bound Judy attestation record."""
    id: str
    candidate_sha256: str
    candidate_path: str
    verdict: str  # "pass" | "fail"
    checks: list
    created_at: str
    attestor: str = ATTESTOR

    def as_dict(self) -> dict:
        data = asdict(self)
        data["checks"] = [c.as_dict() if isinstance(c, CheckResult) else c
                          for c in self.checks]
        return data


def attestation_store_dir(root: str | Path) -> Path:
    """Where Judy attestation records live under an estate root."""
    return Path(root) / ".governance" / "judy" / "attestations"


def _check_canon(data: dict) -> CheckResult:
    problems = []
    if not isinstance(data.get("name"), str) or not data["name"].strip():
        problems.append("missing or empty roadmap name")
    phases = data.get("phases")
    if not isinstance(phases, list) or not phases:
        problems.append("phases must be a non-empty list")
    return CheckResult("canon", not problems,
                       "; ".join(problems) if problems else
                       "candidate parses with a name and phases",
                       {"phase_count": len(phases) if isinstance(phases, list) else 0})


def _check_phase_shape(phases: list) -> CheckResult:
    problems = []
    for index, phase in enumerate(phases):
        if phase_name(phase) is None:
            problems.append(f"phase {index} has no name")
        if phase.get("status") not in VALID_STATUSES:
            problems.append(
                f"phase {index} ({phase_name(phase) or 'unnamed'}): status "
                f"{phase.get('status')!r} not in {list(VALID_STATUSES)}")
    return CheckResult("phase-shape", not problems,
                       "; ".join(problems) if problems else
                       f"{len(phases)} phases have names and valid statuses",
                       {"phase_count": len(phases)})


def _check_unique_names(phases: list) -> CheckResult:
    names = [phase_name(p) for p in phases if phase_name(p)]
    dupes = sorted({n for n in names if names.count(n) > 1})
    return CheckResult("unique-names", not dupes,
                       f"duplicate phase names: {dupes}" if dupes else
                       "all phase names unique",
                       {"duplicates": dupes})


def _check_dependencies(phases: list, repo_root: Path) -> CheckResult:
    names = {phase_name(p) for p in phases if phase_name(p)}
    unresolved = []
    for phase in phases:
        for dep in phase.get("dependencies") or []:
            if dep in names:
                continue
            if (repo_root / str(dep)).exists():
                continue
            unresolved.append(f"{phase_name(phase)} -> {dep}")
    return CheckResult("dependencies", not unresolved,
                       f"unresolved dependencies: {unresolved}" if unresolved
                       else "all dependencies resolve to a phase or a file",
                       {"unresolved": unresolved})


def _check_human_gates(phases: list) -> CheckResult:
    problems = []
    first_gate = next((i for i, p in enumerate(phases)
                       if p.get("human_gate")), None)
    if first_gate is not None:
        for index in range(first_gate, len(phases)):
            if not phases[index].get("human_gate"):
                problems.append(
                    f"AI phase {phase_name(phases[index])!r} sits after human "
                    f"gate {phase_name(phases[first_gate])!r}; human gates "
                    f"belong at the tail of the map")
    for phase in phases:
        if (phase.get("human_gate") and phase.get("status") == "completed"
                and not phase.get("human_approval")):
            problems.append(
                f"human gate {phase_name(phase)!r} marked completed with no "
                f"human approval recorded")
    return CheckResult("human-gates", not problems,
                       "; ".join(problems) if problems else
                       "human gates at the tail; completed gates carry approval",
                       {"human_gate_count": sum(1 for p in phases
                                                if p.get("human_gate"))})


def _check_ai_labeling(phases: list) -> CheckResult:
    unlabeled = [phase_name(p) or f"phase {i}" for i, p in enumerate(phases)
                 if p.get("provenance") not in VALID_PROVENANCE]
    return CheckResult("ai-labeling", not unlabeled,
                       f"phases without an ai/human label: {unlabeled}"
                       if unlabeled else
                       "every phase is labeled ai or human",
                       {"unlabeled": unlabeled})


def _check_metadata(data: dict) -> CheckResult:
    problems = []
    if not isinstance(data.get("description"), str) or not data["description"].strip():
        problems.append("missing description")
    if data.get("created") in (None, ""):
        problems.append("missing created timestamp")
    return CheckResult("metadata", not problems,
                       "; ".join(problems) if problems else
                       "description and created timestamp present",
                       {})


def run_checks(candidate_path: str | Path, repo_root: str | Path) -> list[CheckResult]:
    """Run every FSMER check against a real candidate file."""
    repo_root = Path(repo_root)
    data = load_candidate(candidate_path)
    normalized, notes = normalize_candidate(data)
    phases = normalized.get("phases") if isinstance(
        normalized.get("phases"), list) else []
    checks = [_check_canon(data), _check_phase_shape(phases),
              _check_unique_names(phases),
              _check_dependencies(phases, repo_root),
              _check_human_gates(phases), _check_ai_labeling(phases),
              _check_metadata(data)]
    if notes:
        checks.append(CheckResult(
            "normalized-structure", False,
            "candidate needed structural normalization: " + "; ".join(notes),
            {"notes": notes}))
    return checks


def attest_candidate(candidate_path: str | Path, repo_root: str | Path,
           store_dir: str | Path | None = None) -> Attestation:
    """Attest a candidate. Always mints a fresh ID; never reuses one."""
    candidate_path = Path(candidate_path)
    root = Path(repo_root)
    store = Path(store_dir) if store_dir else attestation_store_dir(root)
    store.mkdir(parents=True, exist_ok=True)
    digest = sha256_file(candidate_path)
    checks = run_checks(candidate_path, root)
    verdict = "pass" if all(c.passed for c in checks) else "fail"
    attestation_id = "JUDY-" + uuid.uuid4().hex[:12].upper()
    record = Attestation(
        id=attestation_id,
        candidate_sha256=digest,
        candidate_path=str(candidate_path),
        verdict=verdict,
        checks=checks,
        created_at=datetime.now(timezone.utc).isoformat(),
    )
    (store / f"{attestation_id}.json").write_text(
        json.dumps(record.as_dict(), indent=2), encoding="utf-8")
    return record


def load_attestation(store_dir: str | Path,
                     attestation_id: str) -> Attestation:
    """Load a stored attestation record. Raises FileNotFoundError if absent."""
    path = Path(store_dir) / f"{attestation_id}.json"
    if not path.is_file():
        raise FileNotFoundError(f"no attestation {attestation_id} in {store_dir}")
    data = json.loads(path.read_text(encoding="utf-8"))
    checks = [CheckResult(**c) for c in data.get("checks", [])]
    return Attestation(id=data["id"], candidate_sha256=data["candidate_sha256"],
                       candidate_path=data["candidate_path"],
                       verdict=data["verdict"], checks=checks,
                       created_at=data["created_at"],
                       attestor=data.get("attestor", ATTESTOR))


@dataclass
class Verification:
    """Outcome of verifying an attestation against a live candidate."""
    ok: bool
    reason: str
    attestation: Attestation | None = None

    def as_dict(self) -> dict:
        return {"ok": self.ok, "reason": self.reason,
                "attestation": self.attestation.as_dict()
                if self.attestation else None}


def verify_attestation(store_dir: str | Path, attestation_id: str,
                       candidate_path: str | Path) -> Verification:
    """Verify an attestation against a live candidate.

    Fails when the record is missing, the candidate checksum differs from
    the one the attestation was bound to, or the attestation verdict was fail.
    An attestation is never reused across candidates.
    """
    try:
        record = load_attestation(store_dir, attestation_id)
    except FileNotFoundError as exc:
        return Verification(False, str(exc))
    except (OSError, ValueError, KeyError) as exc:
        return Verification(False, f"attestation {attestation_id} unreadable: {exc}")
    try:
        digest = sha256_file(candidate_path)
    except OSError as exc:
        return Verification(False, f"cannot read candidate {candidate_path}: {exc}")
    if digest != record.candidate_sha256:
        return Verification(
            False,
            f"checksum mismatch: candidate {candidate_path} sha256 {digest[:12]} "
            f"!= attested {record.candidate_sha256[:12]}; attestation "
            f"{attestation_id} cannot be reused for a changed candidate",
            record)
    if record.verdict != "pass":
        return Verification(
            False,
            f"attestation {attestation_id} verdict is {record.verdict!r}, not pass",
            record)
    return Verification(True, "attestation valid for this exact candidate", record)
