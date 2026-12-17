# mem20rigginganimationandmotionpipelinez — Rigging / Animation / Motion Pipeline

Real rigging pipeline: build rigs, set poses, animate, blend motions,
and report rig health, with a pipeline report that probes six peer
subsystems.

Absorbed into the Creative Corps (`mem20ccorpz`) in Wave 2, Dec 2 2026.
The original at `mem20ccorpz/mem20ccorpz/members/mem20rigginganimationandmotionpipelinez/`
was removed; this directory is the one copy.

## What it does

- **Domain (`domain.py`).** `create_rig(bones)` (a rig with the given
  bones, zeroed poses, empty constraints), `set_pose(rig, bone,
  rotation)` (sets one bone's rotation), `animate(rig, frames)`
  (per-frame pose dicts), `motion_blend(a, b, alpha)`
  (alpha-weighted interpolation of pose dicts), `rig_health(rig)`
  (bone count + posed count), `rig_report()` (builds a sample rig,
  animates it, plus the six peer signals).
- **Peers (`ecosystem.py`, 6).** Device compile
  (`mem20computeinfrastructurez`), data locality
  (`mem20distributeddataplanez`), animation events
  (`mem20eventstreamsuperhighwayz`), pipeline containment
  (`mem20faultcontainmentcellsz`), capability routing
  (`mem20capabilitymarketplacez`), config validation
  (`mem20configvalidationz`). Each peer is wrapped so an upstream
  failure reports `ok: false` with the real error instead of crashing.
- **Runtime (`runtime.py`).** The estate template runtime: SQLite WAL
  store, Engine with validation/quota/policy guards, SDK, and an HTTP
  cockpit (`/api/status`, `/api/doctor`, `/api/simulate`,
  `/api/events`, `/api/health`, `/`). Serve default port 8819. The
  default state path is the member's own
  `~/.mem20/mem20rigginganimationandmotionpipelinez/state.sqlite3`
  (it used to share the host's single `AGS pipelinez` state file with
  the other pipes).

## CLI

```bash
python -m mem20ccorpz.members.mem20rigginganimationandmotionpipelinez status
python -m mem20ccorpz.members.mem20rigginganimationandmotionpipelinez doctor
python -m mem20ccorpz.members.mem20rigginganimationandmotionpipelinez simulate
python -m mem20ccorpz.members.mem20rigginganimationandmotionpipelinez serve --port 8819
```

## Domain functions (`domain.py`)

- `create_rig(bones)`, `set_pose(rig, bone, rotation)`,
  `animate(rig, frames)`, `motion_blend(a, b, alpha)`,
  `rig_health(rig)` — the rigging operations (see above).
- `rig_report()` — the full report: a sample rig's bones/frames
  plus the six peer results. Takes no argument.
- `probe()` — report + estate context; `ok` is True when all six
  peers answer.
- `estate_context(store_path=None)` — the peer report in the
  standard shape (`engine_status_checked`, `peer_count`, `peers_ok`,
  `checks`).

## MCP tools

`mcp/tools/mem20rigginganimationandmotionpipelinez_tools.py`:
`rigginganimationandmotionpipelinez_status` (the six peer signals),
`rigginganimationandmotionpipelinez_doctor` (health + peer summary).

## Tests

`tests/test_mem20rigginganimationandmotionpipelinez_domain.py` — 12
tests over the domain, the ecosystem peers, and the report/probe,
run under the CI-style invocation (venv python, `PYTHONPATH` incl.
`toolchest/src` + `mem20core` + project root,
`--import-mode=prepend`, `-m "not integration"`).

## Wave 2 fixes (what changed in the move)

- **A real crash bug, fixed.** `ecosystem.py` had `except
  CircuitOpen:` around the pipeline-containment adapter, but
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
  (`mem20ccorpz.members.mem20rigginganimationandmotionpipelinez.domain`).
  Before the move they imported the host `mem20muse.ags.pipelinez.domain`, which
  never existed — the member's domain was never tested directly. It
  is now.
