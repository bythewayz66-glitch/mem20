"""Patricia's Gate A and Gate B.

Gate A — normalized, execution-ready roadmap at 100% QA/accounting
coverage. Every required check must pass; coverage is passed/applicable
and the gate passes only at 100%.

Gate B — planned-vs-implemented reconciliation against live evidence:
for every phase marked completed, the implemented files must exist on
disk, be tracked and committed in git, the listed tests must actually run
and pass, and the recorded evidence files must exist. A deployed artifact
is additionally checked against its exact deployed checksum. Passing
Gate A never substitutes for Gate B: Gate B re-inspects the live repo,
never the candidate's self-report.
"""

from __future__ import annotations

import subprocess
import sys
from dataclasses import dataclass, field
from pathlib import Path

from mem20judyz.attest import CheckResult, run_checks
from mem20judyz.model import (
    load_candidate,
    normalize_candidate,
    phase_name,
    sha256_file,
)


@dataclass
class GateResult:
    """Outcome of one gate run."""
    gate: str
    passed: bool
    coverage: float
    checks: list = field(default_factory=list)

    def as_dict(self) -> dict:
        return {"gate": self.gate, "passed": self.passed,
                "coverage": self.coverage,
                "checks": [c.as_dict() if isinstance(c, CheckResult) else c
                           for c in self.checks]}


def _applicable(checks: list[CheckResult]) -> list[CheckResult]:
    return [c for c in checks if c.evidence.get("applicable", True)]


def _coverage(checks: list[CheckResult]) -> float:
    applicable = _applicable(checks)
    if not applicable:
        return 1.0
    return sum(1 for c in applicable if c.passed) / len(applicable)


def gate_a(candidate_path: str | Path, repo_root: str | Path) -> GateResult:
    """Run Gate A on a roadmap candidate file."""
    root = Path(repo_root)
    data = load_candidate(candidate_path)
    normalized, notes = normalize_candidate(data)
    phases = normalized.get("phases") if isinstance(
        normalized.get("phases"), list) else []
    judy_checks = {c.name: c for c in run_checks(candidate_path, root)}
    checks: list[CheckResult] = [
        CheckResult("structure-normalized", not notes,
                    "candidate needed structural normalization: " + "; ".join(notes)
                    if notes else "candidate is already in canonical shape",
                    {"notes": notes}),
        CheckResult("phases-have-status",
                    all(p.get("status") for p in phases),
                    "every phase has a status" if all(p.get("status") for p in phases)
                    else "phases missing a status: " + ", ".join(
                        phase_name(p) or f"phase {i}" for i, p in enumerate(phases)
                        if not p.get("status")),
                    {}),
        CheckResult("phases-have-provenance",
                    all(p.get("provenance") for p in phases),
                    "every phase carries an ai/human label"
                    if all(p.get("provenance") for p in phases)
                    else "phases missing a provenance label: " + ", ".join(
                        phase_name(p) or f"phase {i}" for i, p in enumerate(phases)
                        if not p.get("provenance")),
                    {}),
        judy_checks["dependencies"],
        judy_checks["human-gates"],
        judy_checks["metadata"],
        judy_checks["unique-names"],
    ]
    evidence_problems = []
    for phase in phases:
        if phase.get("status") != "completed":
            continue
        evidence = phase.get("evidence") or {}
        files = evidence.get("files") if isinstance(evidence, dict) else None
        if not files:
            evidence_problems.append(
                f"{phase_name(phase)}: completed but no evidence files recorded")
            continue
        for rel in files:
            if not (root / str(rel)).is_file():
                evidence_problems.append(
                    f"{phase_name(phase)}: evidence file missing: {rel}")
    checks.append(CheckResult(
        "completed-phases-have-evidence", not evidence_problems,
        "; ".join(evidence_problems) if evidence_problems else
        "every completed phase records evidence files that exist",
        {"problems": evidence_problems}))
    coverage = _coverage(checks)
    return GateResult("A", coverage == 1.0, coverage, checks)


def _git_ok(root: Path, argv: list[str]) -> tuple[bool, str]:
    try:
        proc = subprocess.run(["git", "-C", str(root), *argv],
                              capture_output=True, text=True, timeout=30)
    except (OSError, subprocess.TimeoutExpired) as exc:
        return False, f"git failed to run: {exc}"
    return proc.returncode == 0, proc.stdout.strip()


def _run_tests(root: Path, test_paths: list[str],
               timeout: int) -> tuple[bool, str]:
    try:
        proc = subprocess.run(
            [sys.executable, "-m", "pytest", *test_paths, "-q"],
            cwd=str(root), capture_output=True, text=True, timeout=timeout)
    except (OSError, subprocess.TimeoutExpired) as exc:
        return False, f"pytest failed to run: {exc}"
    tail = "\n".join(proc.stdout.strip().splitlines()[-3:])
    return proc.returncode == 0, tail or "(no pytest output)"


def gate_b(roadmap_path: str | Path, repo_root: str | Path,
           deployed_path: str | Path | None = None,
           deployed_sha256: str | None = None,
           test_timeout: int = 120) -> GateResult:
    """Run Gate B on a roadmap file against the live repo at ``repo_root``."""
    root = Path(repo_root)
    data = load_candidate(roadmap_path)
    normalized, _ = normalize_candidate(data)
    phases = normalized.get("phases") if isinstance(
        normalized.get("phases"), list) else []
    checks: list[CheckResult] = []
    is_git_repo = (root / ".git").exists()
    for phase in phases:
        name = phase_name(phase) or "unnamed"
        if phase.get("status") != "completed":
            checks.append(CheckResult(
                f"implemented:{name}", True,
                f"phase {name!r} is {phase.get('status')}; nothing to reconcile",
                {"applicable": False}))
            continue
        implemented = phase.get("implemented_files") or []
        missing = [rel for rel in implemented
                   if not (root / str(rel)).is_file()]
        checks.append(CheckResult(
            f"implemented-files-exist:{name}", bool(implemented) and not missing,
            f"implemented files missing: {missing}" if missing else
            ("no implemented files recorded" if not implemented else
             f"{len(implemented)} implemented file(s) exist"),
            {"missing": missing}))
        if not is_git_repo:
            checks.append(CheckResult(
                f"implemented-files-tracked:{name}", False,
                f"{root} is not a git repository; cannot prove files are tracked",
                {}))
        else:
            untracked = []
            for rel in implemented:
                ok, _ = _git_ok(root, ["ls-files", "--error-unmatch", "--", str(rel)])
                if not ok:
                    untracked.append(rel)
            checks.append(CheckResult(
                f"implemented-files-tracked:{name}", not untracked,
                f"implemented files not tracked by git: {untracked}" if untracked
                else "all implemented files tracked by git",
                {"untracked": untracked}))
            dirty = []
            for rel in implemented:
                ok, out = _git_ok(root, ["status", "--porcelain", "--", str(rel)])
                if ok and out:
                    dirty.append(rel)
            checks.append(CheckResult(
                f"implemented-files-committed:{name}", not dirty,
                f"uncommitted changes in implemented files: {dirty}" if dirty
                else "implemented files match the committed tree",
                {"dirty": dirty}))
        code_files = [rel for rel in implemented if str(rel).endswith(".py")]
        tests = phase.get("tests") or []
        if not code_files:
            checks.append(CheckResult(
                f"tests-pass:{name}", True,
                "no code files implemented; no test run required",
                {"applicable": False}))
        elif not tests:
            checks.append(CheckResult(
                f"tests-pass:{name}", False,
                "completed code phase records no tests; test evidence required",
                {"tests": []}))
        else:
            missing_tests = [t for t in tests if not (root / str(t)).exists()]
            if missing_tests:
                checks.append(CheckResult(
                    f"tests-pass:{name}", False,
                    f"listed test paths do not exist: {missing_tests}",
                    {"missing_tests": missing_tests}))
            else:
                ok, detail = _run_tests(root, [str(t) for t in tests], test_timeout)
                checks.append(CheckResult(
                    f"tests-pass:{name}", ok,
                    f"pytest {'passed' if ok else 'FAILED'} for {tests}: {detail}",
                    {"tests": tests, "detail": detail}))
        evidence = phase.get("evidence") or {}
        files = evidence.get("files") if isinstance(evidence, dict) else None
        missing_evidence = [rel for rel in (files or [])
                            if not (root / str(rel)).is_file()]
        checks.append(CheckResult(
            f"evidence-exists:{name}", bool(files) and not missing_evidence,
            f"evidence files missing: {missing_evidence}" if missing_evidence else
            ("no evidence files recorded" if not files else
             "recorded evidence files exist"),
            {"missing": missing_evidence}))
    if deployed_path is None and deployed_sha256 is None:
        checks.append(CheckResult(
            "deployed-checksum", True, "nothing deployed; checksum check not applicable",
            {"applicable": False}))
    elif deployed_path is None or deployed_sha256 is None:
        checks.append(CheckResult(
            "deployed-checksum", False,
            "deployed check needs both --deployed-path and --deployed-sha256",
            {}))
    else:
        try:
            actual = sha256_file(deployed_path)
        except OSError as exc:
            checks.append(CheckResult(
                "deployed-checksum", False,
                f"cannot read deployed artifact {deployed_path}: {exc}", {}))
        else:
            checks.append(CheckResult(
                "deployed-checksum", actual == deployed_sha256,
                f"deployed sha256 {actual[:12]} "
                f"{'matches' if actual == deployed_sha256 else '!= recorded ' + deployed_sha256[:12]}",
                {"actual": actual, "recorded": deployed_sha256}))
    coverage = _coverage(checks)
    return GateResult("B", coverage == 1.0, coverage, checks)
