"""Patricia's repair-to-100%.

Patricia never blocks execution: she repairs the candidate until it
satisfies every gate, records what she changed, and only then hands it
forward. Repairs here are mechanical and recorded one by one:

  normalize     -- flatten legacy nested phase shapes, expand string phases
  default-status-- a phase with no status becomes ``planned``
  default-label -- a phase with no provenance label becomes ``ai``, with the
                   assumption recorded: the pipeline is AI-authored, and a
                   human-authored phase must be relabeled by a human
  tail-gates  -- human-gate phases move to the tail of the map (stable order)
  demote      -- a phase marked completed with no evidence or implemented
                 files is demoted to ``in_progress``; evidence is never
                 invented, the claim is lowered instead
  stamp-created -- a missing created timestamp is stamped with now (UTC)

What repair cannot fix is recorded as a gap, not papered over: a missing
description needs human words, duplicate phase names need a human to say
which phase is which, and an unresolved dependency needs a real target.
Genuine HUMAN GATE actions remain real and cannot be bypassed.
"""

from __future__ import annotations

import json
from dataclasses import asdict, dataclass, field
from datetime import datetime, timezone
from pathlib import Path

from mem20judyz.model import load_candidate, normalize_candidate, phase_name

from .gates import gate_a

MAX_PASSES = 5


@dataclass
class Repair:
    """One recorded repair step."""
    kind: str
    phase: str | None
    before: str | None
    after: str | None
    note: str

    def as_dict(self) -> dict:
        return asdict(self)


@dataclass
class RepairReport:
    """Outcome of a repair-to-100% run."""
    passed: bool
    repairs: list = field(default_factory=list)
    gaps: list = field(default_factory=list)
    gate_a_before: dict | None = None
    gate_a_after: dict | None = None
    passes: int = 0

    def as_dict(self) -> dict:
        return {"passed": self.passed,
                "repairs": [r.as_dict() if isinstance(r, Repair) else r
                            for r in self.repairs],
                "gaps": self.gaps,
                "gate_a_before": self.gate_a_before,
                "gate_a_after": self.gate_a_after,
                "passes": self.passes}


def _repair_pass(data: dict, repo_root: Path,
                 repairs: list[Repair], gaps: list[str]) -> dict:
    """One repair pass over the normalized candidate. Returns the new data."""
    normalized, notes = normalize_candidate(data)
    for note in notes:
        repairs.append(Repair("normalize", None, None, None, note))
    if data.get("created") in (None, ""):
        stamp = datetime.now(timezone.utc).isoformat()
        normalized["created"] = stamp
        repairs.append(Repair("stamp-created", None, None, stamp,
                              "missing created timestamp stamped"))
    phases = normalized.get("phases") or []
    for phase in phases:
        name = phase_name(phase) or "unnamed"
        if not phase.get("status"):
            phase["status"] = "planned"
            repairs.append(Repair("default-status", name, None, "planned",
                                  "phase had no status"))
        if not phase.get("provenance"):
            phase["provenance"] = "ai"
            repairs.append(Repair(
                "default-label", name, None, "ai",
                "phase had no ai/human label; defaulted to ai because the "
                "candidate was authored by the AI pipeline — a human-authored "
                "phase must be relabeled by a human"))
        if phase.get("status") == "completed":
            evidence = phase.get("evidence") or {}
            files = evidence.get("files") if isinstance(evidence, dict) else None
            implemented = phase.get("implemented_files") or []
            if not files and not implemented:
                phase["status"] = "in_progress"
                repairs.append(Repair(
                    "demote", name, "completed", "in_progress",
                    "completion claimed with no evidence and no implemented "
                    "files; demoted instead of inventing evidence"))
            else:
                for rel in (files or []) + implemented:
                    if not (repo_root / str(rel)).is_file():
                        gaps.append(
                            f"{name}: recorded file does not exist: {rel}")
    gated = [p for p in phases if p.get("human_gate")]
    if gated:
        head = [p for p in phases if not p.get("human_gate")]
        if head and phases[len(head):] != gated:
            normalized["phases"] = head + gated
            repairs.append(Repair(
                "tail-gates", None, None, None,
                f"moved {len(gated)} human gate(s) to the tail of the map"))
    if not isinstance(normalized.get("description"), str) \
            or not normalized["description"].strip():
        gaps.append("missing description: needs human words, cannot be repaired")
    names = [phase_name(p) for p in phases if phase_name(p)]
    for dupe in sorted({n for n in names if names.count(n) > 1}):
        gaps.append(f"duplicate phase name {dupe!r}: needs a human to disambiguate")
    for phase in phases:
        known = {phase_name(p) for p in phases if phase_name(p)}
        for dep in phase.get("dependencies") or []:
            if dep not in known and not (repo_root / str(dep)).exists():
                gaps.append(
                    f"{phase_name(phase)}: unresolved dependency {dep!r}")
    return normalized


def repair_to_gate_a(candidate_path: str | Path, repo_root: str | Path,
                     out_path: str | Path) -> RepairReport:
    """Repair a candidate toward Gate A and write the repaired candidate.

    Re-runs Gate A after each pass (up to MAX_PASSES) until it passes or no
    further repair is possible. Returns the full record of repairs and gaps.
    """
    root = Path(repo_root)
    out = Path(out_path)
    data = load_candidate(candidate_path)
    gate_before = gate_a(candidate_path, root)
    repairs: list[Repair] = []
    gaps: list[str] = []
    current = data
    passes = 0
    gate_after = gate_before
    for passes in range(1, MAX_PASSES + 1):
        before_count = len(repairs)
        current = _repair_pass(current, root, repairs, gaps)
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_text(json.dumps(current, indent=2), encoding="utf-8")
        gate_after = gate_a(out, root)
        if gate_after.passed:
            break
        if len(repairs) == before_count:
            break
    gaps = sorted(set(gaps))
    return RepairReport(passed=gate_after.passed, repairs=repairs, gaps=gaps,
                        gate_a_before=gate_before.as_dict(),
                        gate_a_after=gate_after.as_dict(), passes=passes)
