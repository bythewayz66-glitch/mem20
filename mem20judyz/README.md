# mem20judyz — Judy / FSMER attestation

Judy is the mandatory pre-Patricia compliance gate in mem20's governance
chain. She audits a roadmap candidate against the FSMER (FreeStack Modular
Extraction & Rehabilitation) governance rules and issues a checksum-bound
attestation. She repairs nothing and she **cannot write to the registry** —
that authority belongs to Patricia alone.

**Provenance — read this first.** This is a fresh mem20-native
implementation written from the governance *rules* in Jesse's ChatGPT export
(FreeStack, Jul–Aug 2026). There is no Judy source code in that export —
only rules text, roadmap IDs, and validator filenames — so nothing here was
harvested from code. See `~/workspace/your_files/freestack-inventory-28-runtimes.md`
§7 and `~/workspace/your_files/patricia-port-teamz-spec.md` §3.

## The chain

```
ARE dispatches build → tests/validation → Judy governance/FSMeR attestation
→ Patricia QA/repair/certification → completion evidence/index
→ mark stage COMPLETED → advance roadmap
```

For anything deployed, final closure also requires Judy re-attestation +
Patricia revalidation against the exact deployed checksum. If either fails,
the stage reopens instead of staying falsely complete.

## Checks

| Check | What it verifies (against the real candidate + repo tree) |
|---|---|
| `canon` | Candidate parses, has a name and a non-empty phase list |
| `phase-shape` | Every phase has a name and a valid status |
| `unique-names` | No duplicate phase names |
| `dependencies` | Every dependency resolves to a phase name or a real file |
| `human-gates` | Human-gate phases form the tail of the map only; a completed human gate carries a human approval |
| `ai-labeling` | Every phase is labeled `ai` or `human` (Jesse, Aug 13) |
| `metadata` | Description and created timestamp present |
| `normalized-structure` | Candidate is already in canonical shape (legacy nested phase names are not) |

## Attestations are never reused

An attestation record (`<root>/.governance/judy/attestations/JUDY-*.json`)
carries the SHA-256 of the exact candidate bytes it was issued for.
`verify` recomputes that checksum and fails on any mismatch, and `attest`
always mints a fresh ID — even for a candidate attested before. A stale
attestation can never authorize a changed candidate.

## CLI

```bash
PYTHONPATH=<repo> python -m mem20judyz attest <candidate.json>
PYTHONPATH=<repo> python -m mem20judyz verify <attestation-id> <candidate.json>
PYTHONPATH=<repo> python -m mem20judyz status
```

Exit codes: 0 pass, 1 findings (attestation failed / invalid), 2 error
(candidate unreadable). `--json` gives machine-readable output; `--root`
points at the estate root (default: walk up to the directory with
`roadmaps/`).

## Layout

- `mem20judyz/model.py` — roadmap candidate model, checksums, normalization
  (including the legacy nested phase shape from `a2a_setup.json`)
- `mem20judyz/attest.py` — the FSMER checks, attestation minting, verification
- `mem20judyz/cli.py` — `attest`, `verify`, `status`

## Tests

```bash
cd <repo> && <venv>/bin/python -m pytest mem20judyz/tests -q
```
