# mem20patriciaz — Patricia / RCR

Patricia is mem20's roadmap QA, repair, and certification authority, and
the **sole registry authority** for `roadmaps/`. She is a dual agent:

1. **Patricia QA/Repair/Certification** — Gate A, Gate B, repair-to-100%.
2. **Patricia/RCR Roadmap Governance Operator** — the only authority allowed
   to add, update, freeze, deregister, or otherwise mutate roadmaps in the
   registry. Judy approves; Patricia alone registers. Neither can bypass
   the other.

**Provenance — read this first.** This is a fresh mem20-native
implementation written from the governance *rules* in Jesse's ChatGPT export
(FreeStack, Jul–Aug 2026). There is no Patricia source code in that export —
only rules text, the Gate A/B definitions, and the live-tool evidence
(`mem20_patricia_status` returning identity Patricia, roadmap `RCR-1.0`,
state `complete-governed-roadmap-operator`, failures `0`). Nothing here was
harvested from code. See `~/workspace/your_files/freestack-inventory-28-runtimes.md`
§7 and `~/workspace/your_files/patricia-port-teamz-spec.md` §§2–3, 6.

## Rules she enforces

- **Repair-to-100%**: she never blocks execution. A failing candidate is
  repaired until it satisfies every gate, each change recorded, and only
  then handed forward. Genuine `HUMAN GATE` actions remain real and cannot
  be bypassed.
- **Gate A**: normalized, execution-ready roadmap at **100% QA/accounting
  coverage** — canonical shape, every phase with status + ai/human label,
  dependencies resolved, human gates at the tail, metadata complete, every
  completed phase with evidence files that exist.
- **Gate B**: planned-vs-implemented reconciliation against live evidence —
  implemented files must exist, be tracked *and committed* in git, listed
  tests must actually run and pass, evidence files must exist. A deployed
  artifact must match its exact deployed checksum. **Passing Gate A never
  substitutes for Gate B.**
- **Human gates at the tail** of every map; **AI work clearly labeled**.
- **Reviewer separation**: the builder never certifies its own work.
  Certification re-runs both gates itself and never trusts caller-supplied
  gate results. Patricia must not self-review her own code.

## What repair can and cannot do

Repair fixes mechanically: normalize legacy phase shapes, default a missing
status to `planned`, default a missing provenance label to `ai` (recorded,
with the note that a human-authored phase must be relabeled by a human),
move human gates to the tail, demote a completion claimed with no evidence
to `in_progress` (evidence is never invented — the claim is lowered), stamp
a missing `created` time. What it cannot fix is recorded as a **gap**, not
papered over: a missing description needs human words, duplicate phase
names need a human to disambiguate, an unresolved dependency needs a real
target.

## The registry

`roadmaps/` is written only through `Registry` (`mem20patriciaz/registry.py`).
Every mutation requires a Judy attestation bound to the exact candidate
bytes, requires Gate A at 100%, consumes the attestation (it can never
authorize a second mutation), and is written to the audit log
(`.governance/patricia/registry-audit.jsonl`) and the manifest
(`.governance/patricia/registry-manifest.json`). Direct writes are refused
by detection: `registry-verify` compares every file in `roadmaps/` against
the manifest and reports unregistered (legacy, pre-Patricia) or drifted
(changed without Patricia) files. Certification records
(`.governance/patricia/certifications/PAT-*.json`) carry both the Judy
attestation ID and the Patricia certification ID.

For deployed work, `revalidate-deployed` performs Judy re-attestation +
Patricia revalidation against the exact deployed checksum. If either fails,
the stage **reopens** (completed phases demoted to `in_progress` through a
freshly attested registry update) instead of staying falsely complete.

## CLI

```bash
PYTHONPATH=<repo> python -m mem20patriciaz gate-a <candidate.json>
PYTHONPATH=<repo> python -m mem20patriciaz gate-b <roadmap.json> [--deployed-path P --deployed-sha256 H]
PYTHONPATH=<repo> python -m mem20patriciaz repair <candidate.json> --out <repaired.json>
PYTHONPATH=<repo> python -m mem20patriciaz register <candidate.json> --attestation-id JUDY-...
PYTHONPATH=<repo> python -m mem20patriciaz update <name> <candidate.json> --attestation-id JUDY-...
PYTHONPATH=<repo> python -m mem20patriciaz freeze|unfreeze|deregister <name>
PYTHONPATH=<repo> python -m mem20patriciaz certify <name> --attestation-id JUDY-... [--deployed-path P --deployed-sha256 H]
PYTHONPATH=<repo> python -m mem20patriciaz registry-verify
PYTHONPATH=<repo> python -m mem20patriciaz revalidate-deployed <name> --deployed-path P --deployed-sha256 H
PYTHONPATH=<repo> python -m mem20patriciaz status
```

Exit codes: 0 pass, 1 findings/refused, 2 error. `--json` gives
machine-readable output. `status` recreates the export's
`mem20_patricia_status` tool: identity Patricia, roadmap `RCR-1.0`, state,
failures count — all read from the real registry state, not hardcoded
(the state is `complete-governed-roadmap-operator` while the audit log
holds zero failures).

## MCP tools

- `judy_attest`, `judy_verify_attestation`, `judy_status`
  (`mcp/tools/judyz_tools.py`)
- `mem20_patricia_status`, `patricia_gate_a`, `patricia_gate_b`,
  `patricia_repair`, `patricia_register`, `patricia_certify`,
  `patricia_registry_verify`, `patricia_revalidate_deployed`
  (`mcp/tools/patriciaz_tools.py`)

## Layout

- `mem20patriciaz/gates.py` — Gate A and Gate B (real git/file/pytest evidence)
- `mem20patriciaz/repair.py` — repair-to-100% with a recorded change log
- `mem20patriciaz/registry.py` — sole registry authority, certification,
  deployed revalidation, reopen
- `mem20patriciaz/cli.py` — the full CLI above

## Tests

```bash
cd <repo> && <venv>/bin/python -m pytest mem20patriciaz/tests -q
```

## Out of scope (later phases, per the port order)

The 13 missing autonomous pieces from the export — continuous loop,
observatory, ARE dispatch, runtime health, dependency fulfillment,
self-recovery — are not built here. This port is the governance chain,
the gates, the registry authority, and the repair records.
