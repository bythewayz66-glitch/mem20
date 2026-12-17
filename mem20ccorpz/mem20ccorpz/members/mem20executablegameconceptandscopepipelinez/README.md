# mem20executablegameconceptandscopepipelinez — Executable Game Concept & Scope Pipeline

Pipeline 1. Turns a game concept brief into a scored concept, a scoped
plan, a feasibility verdict, and a controlled GDD — and catches the brief
arguing with itself before production starts.

Homeless no more: absorbed into the Creative Corps (`mem20ccorpz`) in
Wave 1, Dec 2 2026. The original at
`mem20ccorpz/mem20ccorpz/members/mem20executablegameconceptandscopepipelinez/`
was removed; this directory is the one copy.

## What it does

Two layers, both real:

- **Concept layer (`concept.py`, stdlib only).** A structured brief
  (title, pitch, audience, platforms, core loop, features, risks,
  milestones, success criteria) plus detection of contradictions
  (pitch/loop mismatch, incomplete core loop, orphan must-haves,
  unmitigated critical risks, milestone cycles, platform scope clashes),
  scope control (committed effort vs budget, fat optional features,
  peripheral dominance, unrealistic plans), and a controlled GDD render
  with a BLOCKED / READY FOR REVIEW verdict.
- **Domain layer (`domain.py`).** Quick scoring over a plain concept
  dict: `concept_score`, `scope_estimate`, `feasibility_check`,
  `risk_assessment`, `pipeline_stage` (greenlit / prototype / concept).
- **Runtime (`runtime.py`).** The estate template runtime: SQLite WAL
  store, Engine with validation/quota/policy guards, SDK, and an HTTP
  cockpit (`/execute`, `/health`, `/metrics`, `/doctor`, `/`). With
  `operation_kind: graph` (see `CAPABILITY.json`), an `execute` payload
  carrying a `concept` also runs the domain layer plus the six peer
  signals in `ecosystem.py` (production control, studio ops, growth
  feasibility, software foundry, game studio, microsaas foundry) — each
  wrapped so a missing peer reports `ok: false` instead of crashing.

## CLI

```bash
# Concept CLI (brief JSON in, verdict/GDD out; exit 1 on BLOCKED)
python -m mem20ccorpz.members.mem20executablegameconceptandscopepipelinez.cli analyse brief.json --budget-days 30
python -m mem20ccorpz.members.mem20executablegameconceptandscopepipelinez.cli gdd brief.json --budget-days 30 -o out.md
python -m mem20ccorpz.members.mem20executablegameconceptandscopepipelinez.cli schema

# Runtime CLI (needs this directory's CAPABILITY.json; --config overrides)
python -m mem20ccorpz.members.mem20executablegameconceptandscopepipelinez execute '{"concept":{"name":"demo","innovation":7,"market_fit":6,"feasibility":6,"features":["core","ui"],"complexity":"medium"},"budget_weeks":24}'
python -m mem20ccorpz.members.mem20executablegameconceptandscopepipelinez simulate
python -m mem20ccorpz.members.mem20executablegameconceptandscopepipelinez benchmark
python -m mem20ccorpz.members.mem20executablegameconceptandscopepipelinez metrics
python -m mem20ccorpz.members.mem20executablegameconceptandscopepipelinez serve --port 0
```

## Domain functions (`domain.py`)

- `concept_score(concept)` — 0..1 from innovation + market_fit + feasibility.
- `scope_estimate(concept)` — weeks + feature count at the complexity multiplier.
- `feasibility_check(concept, budget_weeks=24)` — feasible / needed / budget.
- `risk_assessment(concept)` — high complexity, low market fit, small team.
- `pipeline_stage(concept)` — `greenlit` (>= 0.8), `prototype` (>= 0.5), else `concept`.

Concept layer (`concept.py`): `build_brief`, `analyse`, `render_gdd`,
`detect_contradictions`, `assess_scope`, `missing_success_criteria`,
`core_loop_support`, plus the `Brief`/`CoreLoop`/`Feature`/`Risk`/
`Milestone`/`SuccessCriterion`/`Contradiction`/`ScopeFinding` models.

## MCP tools

`mcp/tools/mem20executablegameconceptandscopepipelinez_tools.py`:
`gameconcept_analyse` (brief + budget_days), `gameconcept_score`
(concept dict), `gameconcept_status` (the six peer signals).

## Tests

`tests/test_domain.py` — 5 tests over the domain layer, run under the
CI-style invocation (venv python, `PYTHONPATH` incl. `toolchest/src` +
`mem20core` + project root, `--import-mode=prepend`, `-m "not
integration"`).

## Wave 1 fixes (what changed in the move)

- `CAPABILITY.json` added in this directory. The old runtime default
  pointed at the host's `pipes/` directory, which never had one, so
  `python -m <member>` always failed with `FileNotFoundError`. The
  runtime default now points at the member's own `CAPABILITY.json`.
- `cli.py` direct-script fallback fixed: it imported
  `AGS pipelinez.concept` from the host, which never existed, so `python
  cli.py` always failed. It now imports the member's own `concept.py`.
  The docstring invocation is corrected to the real module path.
- The `log_message` no-op in `runtime.py` is removed, not justified:
  the stdlib default logs each request to stderr, which is the real
  access log for a live service.
