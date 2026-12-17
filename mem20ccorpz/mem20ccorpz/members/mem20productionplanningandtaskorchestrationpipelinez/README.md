# mem20productionplanningandtaskorchestrationpipelinez — Production Planning & Task Orchestration Pipeline

Real production-planning pipeline: build plans, orchestrate tasks,
find bottlenecks, and report pipeline health, with an orchestration
report that probes six peer subsystems.

Absorbed into the Creative Corps (`mem20ccorpz`) in Wave 2, Dec 2 2026.
The original at `mem20ccorpz/mem20ccorpz/members/mem20productionplanningandtaskorchestrationpipelinez/`
was removed; this directory is the one copy.

## What it does

- **Domain (`domain.py`).** `create_plan(tasks, capacity=10)`
  (priority-sorted scheduling within capacity),
  `orchestrate(tasks, agents)` (round-robin task-to-agent
  assignments), `bottleneck(tasks)` (the highest-effort task),
  `pipeline_health(tasks)` (total / done / progress),
  `orchestration_report(tasks=None, agents=None)` (plan +
  assignments + bottleneck + health + six peer signals).
- **Peers (`ecosystem.py`, 6).** Workcells
  (`mem20workcellz`), node swarm (`mem20nodeswarmz`), capacity plan
  (`mem20capacityplannerz`), task containment
  (`mem20faultcontainmentcellsz`), orchestration events
  (`mem20eventstreamsuperhighwayz`), capability routing
  (`mem20capabilitymarketplacez`). Each peer is wrapped so an upstream
  failure reports `ok: false` with the real error instead of crashing.
- **Runtime (`runtime.py`).** The estate template runtime: SQLite WAL
  store, Engine with validation/quota/policy guards, SDK, and an HTTP
  cockpit (`/api/status`, `/api/doctor`, `/api/simulate`,
  `/api/events`, `/api/health`, `/`). Serve default port 8807. The
  default state path is the member's own
  `~/.mem20/mem20productionplanningandtaskorchestrationpipelinez/state.sqlite3`
  (it used to share the host's single `AGS pipelinez` state file with
  the other pipes).

## CLI

```bash
python -m mem20ccorpz.members.mem20productionplanningandtaskorchestrationpipelinez status
python -m mem20ccorpz.members.mem20productionplanningandtaskorchestrationpipelinez doctor
python -m mem20ccorpz.members.mem20productionplanningandtaskorchestrationpipelinez simulate
python -m mem20ccorpz.members.mem20productionplanningandtaskorchestrationpipelinez serve --port 8807
```

## Domain functions (`domain.py`)

- `create_plan(tasks, capacity=10)`, `orchestrate(tasks, agents)`,
  `bottleneck(tasks)`, `pipeline_health(tasks)` — the planning
  operations (see above).
- `orchestration_report(tasks=None, agents=None)` — the full report:
  real plan values plus the six peer results.
- `probe()` — report + estate context; `ok` is True when all six
  peers answer.
- `estate_context(store_path=None)` — the peer report in the
  standard shape (`engine_status_checked`, `peer_count`, `peers_ok`,
  `checks`).

## MCP tools

`mcp/tools/mem20productionplanningandtaskorchestrationpipelinez_tools.py`:
`productionplanningandtaskorchestrationpipelinez_status` (the six
peer signals), `productionplanningandtaskorchestrationpipelinez_doctor`
(health + peer summary).

## Tests

`tests/test_mem20productionplanningandtaskorchestrationpipelinez_domain.py` — 11
tests over the domain, the ecosystem peers, and the report/probe,
run under the CI-style invocation (venv python, `PYTHONPATH` incl.
`toolchest/src` + `mem20core` + project root,
`--import-mode=prepend`, `-m "not integration"`).

## Wave 2 fixes (what changed in the move)

- **A real crash bug, fixed.** `ecosystem.py` had `except
  CircuitOpen:` around the task-containment adapter, but
  `CircuitOpen` is only bound when the `from
  mem20faultcontainmentcellsz.domain import CircuitOpen, ...` inside
  the `try` succeeds. When the peer was unimportable (the absorbed
  finder not active), the import raised `ModuleNotFoundError` and the
  `except CircuitOpen:` clause then raised `NameError` — the CLI
  crashed instead of reporting a red peer. The handler is now a
  single `except Exception` that matches the open-breaker case by
  exception name (`type(exc).__name__ == "CircuitOpen"`) and reports
  every other failure honestly. Behaviour is unchanged when the
  import succeeds (open breaker still reports `ok: true`,
  `open: true`).
- The runtime's docstring, `server_version`, and argparse `prog`
  said `AGS pipelinez`; they now say the member name.
- The `log_message` no-op in `runtime.py` is removed, not justified:
  the stdlib default logs each request to stderr, which is the real
  access log for a live service.
- The tests now import the member's own domain
  (`mem20ccorpz.members.mem20productionplanningandtaskorchestrationpipelinez.domain`).
  Before the move they imported the host `mem20muse.ags.pipelinez.domain`, which
  never existed — the member's domain was never tested directly. It
  is now.
