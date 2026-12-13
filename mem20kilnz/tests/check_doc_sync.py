#!/usr/bin/env python3
"""Doc-sync gate for mem20kilnz — builders update the .md files.

Jesse, Dec 8, 2026 (TEAM.md rule 9): every change that alters
behaviour, ops, budgets, scope or status must update the `.md`
files it touches in the same PR as the change, not afterwards.
S5 rejects a PR with stale docs.

This script is the mechanical part of that rule. It checks the
things that can be checked by reading files:

  1. The live op count (from apply_op, via check_op_sync.py) is the
     count stated in README.md, TEAM.md and pyproject.toml, and no
     stale count (103, 126) is still presented as current there.
  2. The v1.5 decision records exist: DESIGN-1.5.md, VISION.md and
     SPEC-STAGES-GATES-OBJECTIVES.md, and TODO.md records PR #525
     merged, Pillar 1 done, and the vision gates.
  3. PROPOSAL.md carries the Dec 7-8, 2026 addendum, and TEAM.md
     carries rule 9 and names this script.
  4. The vision-gates script exists.

It does not (and cannot) judge whether a paragraph is well written.
That part stays human / second-seat review. What it does is make
stale docs fail loudly instead of drifting silently.

Usage:  python3 mem20kilnz/tests/check_doc_sync.py
Exit 0 = docs in sync. Exit 1 = list of mismatches.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
KILNZ = ROOT / "mem20kilnz"
ENGINE = KILNZ / "engine"

STALE_COUNTS = ("103 ops", "103-op", "126 ops", "126-op")


def main() -> int:
    failures: list[str] = []
    sys.path.insert(0, str(KILNZ / "tests"))
    import check_op_sync

    disp = check_op_sync.dispatched_ops(str(ENGINE / "src/ops/ops.cpp"))
    count = len(disp)
    print("live op surface: %d dispatched ops" % count)

    for name in ["README.md", "TEAM.md"]:
        path = KILNZ / name
        text = path.read_text(encoding="utf-8")
        if str(count) not in text:
            failures.append(
                "%s does not state the live op count %d" % (name, count))
        for stale in STALE_COUNTS:
            if stale in text:
                failures.append(
                    "%s still presents stale count %r as current" % (name, stale))
    pyproject = (KILNZ / "pyproject.toml").read_text(encoding="utf-8")
    if str(count) not in pyproject:
        failures.append("pyproject.toml does not state the live op count %d" % count)
    print("op count stated in README.md, TEAM.md, pyproject.toml: %d" % count)

    for name in ["DESIGN-1.5.md", "VISION.md",
                 "SPEC-STAGES-GATES-OBJECTIVES.md", "ROADMAP-4.0.md"]:
        if not (KILNZ / name).exists():
            failures.append("missing v1.5 spec file: %s" % name)
    print("v1.5 spec files present: DESIGN-1.5.md, VISION.md, "
          "SPEC-STAGES-GATES-OBJECTIVES.md, ROADMAP-4.0.md")
    roadmap = (KILNZ / "ROADMAP-4.0.md").read_text(encoding="utf-8")
    for needle in ["P0", "P17", "v1.5", "v2.0", "v3.0", "v4.0",
                   "P16"]:
        if needle not in roadmap:
            failures.append("ROADMAP-4.0.md does not mention %r" % needle)

    todo = (KILNZ / "TODO.md").read_text(encoding="utf-8")
    for needle in ["PR #525 merged", "Pillar 1", "Vision gates",
                   "DESIGN-1.5.md"]:
        if needle not in todo:
            failures.append("TODO.md does not record %r" % needle)
    print("TODO.md records PR #525, Pillar 1, vision gates, DESIGN-1.5.md")

    proposal = (KILNZ / "PROPOSAL.md").read_text(encoding="utf-8")
    if "Addendum — decisions Dec 7–8, 2026" not in proposal:
        failures.append("PROPOSAL.md is missing the Dec 7-8, 2026 addendum")
    team = (KILNZ / "TEAM.md").read_text(encoding="utf-8")
    if "Docs update with the change" not in team:
        failures.append("TEAM.md is missing operating rule 9 (docs update)")
    if "check_doc_sync.py" not in team:
        failures.append("TEAM.md does not name check_doc_sync.py")
    print("PROPOSAL.md addendum and TEAM.md rule 9 present")

    if not (KILNZ / "tests/check_vision_gates.py").exists():
        failures.append("missing tests/check_vision_gates.py")
    print("tests/check_vision_gates.py present")

    # Machine-readable docs (Jesse, Dec 12, 2026: docs are for agents
    # only). features.json/docs_index.json are generated; drift fails.
    import subprocess
    gen = subprocess.run(
        [sys.executable, str(KILNZ / "tools/gen_machine_docs.py"), "--check"],
        capture_output=True, text=True)
    if gen.returncode != 0:
        failures.append("machine docs drift: %s" % gen.stdout.strip())
    else:
        print("machine docs (features.json, docs_index.json) in sync")
    for name in ["features.json", "usage.json", "docs_index.json"]:
        if not (KILNZ / name).exists():
            failures.append("missing machine-readable doc: %s" % name)

    if failures:
        print("\nFAIL: docs out of sync (%d):" % len(failures))
        for f in failures:
            print("  - %s" % f)
        return 1
    print("\nOK: docs in sync — op count %d, v1.5 records present, "
          "rule 9 in TEAM.md" % count)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
