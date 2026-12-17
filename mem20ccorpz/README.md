# mem20ccorpz — Ccorpz (Creative Corps)

Master subsystem for every creative system in the mem20 repo. It orchestrates
the creative hosts and absorbs their members, one at a time, each through the
done gate. First-class mem20 crew runtime with **6 peers**, SQLite WAL
runtime, CLI, JSON HTTP API, served web cockpit, and real MCP tools. Core APIs
preserved (`estate_context` superset, `MEMBERS`/`__version__`, legacy
`--members/--version`).

**Wave 0 (scaffold): the registry was empty on purpose.** It shipped the
registry, the duplicate lint, the surface map, and the absorb checklist —
plus the test-wiring fix every later wave stands on. **Wave 1 (Dec 2
2026): the registry holds its first two members** —
`mem20executablegameconceptandscopepipelinez` (game concept & scope)
and `mem20gamebalancesimulatorz` (game balance simulation), absorbed
whole with their originals removed. Members arrive in Waves 1–5, one at
a time, each through the done gate.

**Wave 2 (Dec 2 2026): six more members** — the audio/voice/music,
rigging/animation/motion, and production-planning pipes, the asset
remix studio, and the dynamic narrative engine + dynamic quest
reward composer (both formerly candy-absorbed). The registry now
holds eight members.

## Members (Waves 1–2)

Homeless no more — each member lives under
`mem20ccorpz/mem20ccorpz/members/<name>/` with its code, CLI, README,
domain, CAPABILITY.json, tests, and web cockpit, and its original host
directory is gone (one copy only, proven by the duplicate lint).

- `mem20executablegameconceptandscopepipelinez` — Pipeline 1: concept
  brief → scored concept, scoped plan, feasibility verdict, controlled
  GDD. Domain: `concept_score`, `scope_estimate`, `feasibility_check`,
  `risk_assessment`, `pipeline_stage`; concept layer: `build_brief`,
  `analyse`, `render_gdd`, `detect_contradictions`, `assess_scope`.
  CLI: `python -m mem20ccorpz.members.…cli analyse brief.json
  --budget-days 30` (also `gdd`, `schema`) and the runtime CLI
  (`execute`, `simulate`, `benchmark`, `metrics`, `serve`). MCP:
  `gameconcept_analyse`, `gameconcept_score`, `gameconcept_status`.
- `mem20gamebalancesimulatorz` — DPS/TTK/economy/difficulty curves
  plus deterministic seeded Monte Carlo balance simulation. Domain:
  `dps`, `ttk`, `economy_balance`, `difficulty_curve`, `balance_check`,
  `win_rate`, `run_scenario`, `monte_carlo_balance`. Runtime CLI:
  `execute`, `simulate`, `benchmark`, `metrics`, `serve`. MCP:
  `gamebalance_simulate`, `gamebalance_stats`, `gamebalance_status`.
- `mem20audiovoiceandmusicpipelinez` — Mix, normalize, beat-sync,
  export, and master audio tracks. Domain: `mix_tracks`, `normalize`,
  `sync_to_beat`, `export_format`, `mastering_chain`,
  `pipeline_report`. Runtime CLI: `status`, `doctor`, `simulate`,
  `mix`, `master`, `serve` (default port 8781). MCP:
  `audiovoiceandmusicpipelinez_status`,
  `audiovoiceandmusicpipelinez_doctor`,
  `audiovoiceandmusicpipelinez_mix`,
  `audiovoiceandmusicpipelinez_master`.
- `mem20rigginganimationandmotionpipelinez` — Build rigs, set poses,
  animate, blend motions, report rig health. Domain: `create_rig`,
  `set_pose`, `animate`, `motion_blend`, `rig_health`, `rig_report`.
  Runtime CLI: `status`, `doctor`, `simulate`, `serve` (default port
  8819). MCP: `rigginganimationandmotionpipelinez_status`,
  `rigginganimationandmotionpipelinez_doctor`.
- `mem20productionplanningandtaskorchestrationpipelinez` — Build
  plans, orchestrate tasks, find bottlenecks, report pipeline health.
  Domain: `create_plan`, `orchestrate`, `bottleneck`,
  `pipeline_health`, `orchestration_report`. Runtime CLI: `status`,
  `doctor`, `simulate`, `serve` (default port 8807). MCP:
  `productionplanningandtaskorchestrationpipelinez_status`,
  `productionplanningandtaskorchestrationpipelinez_doctor`.
- `mem20assetremixstudioz` — Remix assets with transforms, export in
  several formats, blend two assets, generate variants. Domain:
  `remix`, `transform_asset`, `export_formats`, `blend_assets`,
  `remix_variants`. No runtime CLI (thin `__main__` only) and no
  peers. MCP: `assetremixstudioz_status`.
- `mem20dynamicnarrativeenginez` — Dynamic narrative engine (story
  graph, branching choices, state tracking). Domain: `create_story`,
  `add_node`, `choose`, `current_text`, `narrative_state`,
  `narrative_report`. Runtime CLI: `status`, `doctor`, `simulate`,
  `serve` (default port 8802). MCP:
  `dynamicnarrativeenginez_status`, `dynamicnarrativeenginez_doctor`.
- `mem20dynamicquestrewardcomposerz` — Dynamic quest and reward
  composition (quest generation, reward scaling, balancing, quest
  chains, completion rate). Domain: `generate_quest`,
  `reward_for_quest`, `balance_quests`, `quest_chain`,
  `completion_rate`, `quest_report`. Runtime CLI: `status`, `doctor`,
  `simulate`, `serve` (default port 8803). MCP:
  `dynamicquestrewardcomposerz_status`,
  `dynamicquestrewardcomposerz_doctor`.

Wave 2 fixes worth knowing: the audio member's three red peers are
honest, not fake — its adapters import `mem20muse.ags.pipelinez.domain` (a host
module that was never written) and `resource_allocation` et al. from
`mem20studioz.domain` (which defines none of them), so the report and
probe say `ok: false` with the real import errors; the three working
peers stay green. The rigging and planning members had a real crash
bug — `except CircuitOpen:` raised `NameError` when the peer import
failed, because `CircuitOpen` is only bound when that import
succeeds; the handler now matches the open-breaker case by exception
name. The asset remix studio's dead `core.py` mem20core re-export is
deleted (nothing imported it). The two absorbed members' candy
installer files (`capability.py`, `installer.py`, `pyproject.toml`)
are removed; their real entry files moved with them, and
`.mem20-absorbed-map.json` now points both plain names at the Corps
homes so the finder keeps resolving them. The three pipe runtimes'
host naming (`AGS pipelinez` docstring / server_version / prog) now says
the member name, and rigging + planning no longer share the host's
single state file. All six members' tests now import their own domain
from the Corps home; the `log_message` no-op stub is removed from all
five runtimes that had one.

Wave 1 fixes worth knowing: neither member's `python -m` entry point
ever ran before the move (the runtime default pointed at a host
`CAPABILITY.json` that never existed); each member now carries its own
`CAPABILITY.json` and the runtime default points at it. The sim
member's tests used to import the host `mem20simz` domain (which only
re-exported the member's functions); they now import the member's
domain directly. The `log_message` no-op stub is removed from both
members' runtimes — the stdlib default logs requests to stderr.
(The Corps' own runtime still carries the same override; that is a
separate cleanup, not this wave.)

## Standing decisions (Jesse, Dec 2 2026)

- **Orchestrate + absorb.** The master owns the Corps domain and calls each
  system's real API; a system's implementation moves into the master and its
  original is removed. One copy only, never two.
- **Absorb = code + CLI + README + domain**, all of it.
- **No shims, full domain, full integration — with proof of all three.**
- **The entire surface is mapped** through the toolbox (MCP) and the sitemap.
- **1000% production ready.** mem20 is live and selling services; a master
  subsystem has to work end to end or it does not ship.
- **Done gate:** QA + critique + completeness audit + the normal requirements
  (tests green, pushed, deployed, verified live). None of them alone is done.
- **The 24 shim names are kept** and implemented for real inside the Corps
  (a later wave, not this one). No shim is deleted; no shim rides in as a
  stub.

## Peers (6)
`mem20studioz`, `mem20simz`, `AGS pipelinez`, `mem20labz`, `mem20enginez`, `mem20dreamz` (dreamz as an invention source, not a member).

## Python API (runnable)
```python
from mem20ccorpz.domain import corps_report, probe, estate_context, lint_duplicates, surface_map, absorb_checklist
r = corps_report(); print(r["ok"], len(r["peers"]))  # 6 peers; ok is False while studioz/pipez peers are red upstream
print(probe()["ok"])
print(lint_duplicates()["ok"])  # False while the estate still carries duplicate copies
print(surface_map("mem20simz")["gateway_registered"])  # True
print(absorb_checklist("mem20dynamicnarrativeenginez")["items"]["single_copy"])  # True
```

## CLI (runnable)
```bash
cd /opt/mem20
PYTHONPATH=/opt/mem20 /root/.venv/bin/python -m mem20ccorpz --members
PYTHONPATH=/opt/mem20 /root/.venv/bin/python -m mem20ccorpz status
PYTHONPATH=/opt/mem20 /root/.venv/bin/python -m mem20ccorpz doctor
PYTHONPATH=/opt/mem20 /root/.venv/bin/python -m mem20ccorpz members
PYTHONPATH=/opt/mem20 /root/.venv/bin/python -m mem20ccorpz lint
PYTHONPATH=/opt/mem20 /root/.venv/bin/python -m mem20ccorpz surface mem20simz
PYTHONPATH=/opt/mem20 /root/.venv/bin/python -m mem20ccorpz checklist mem20dynamicnarrativeenginez
PYTHONPATH=/opt/mem20 /root/.venv/bin/python -m mem20ccorpz serve --port 8841
```

## HTTP API & web
`GET/POST /api/status`, `/api/doctor`, `POST /api/simulate`, `GET /api/members|lint|surface|events|health`, `POST /api/checklist`. Cockpit `/`.

## MCP & registration
`CcorpzToolsMixin` in `mcp/tools/mem20ccorpz_tools.py` (`ccorpz_status`,
`ccorpz_members`, `ccorpz_lint`); gateway `SUBSYSTEMS`; toolchest inventory;
sitemap. Registration lines are applied by the parent (shared files).

## The test-wiring fix (Wave 0)
Every member suite failed on wiring, not logic: the absorbed finder was not
active under plain pytest, the outer project directory shadowed the real
package, and src-layout siblings were not on sys.path. `mem20ccorpz/conftest.py`
fixes all three in one place: it drops the estate root from sys.path and leads
with the project root, activates `_mem20_absorbed_finder` by file location,
and mirrors the estate-root sibling scan (src/ parents first). Proven by
`mem20ccorpz/mem20ccorpz/tests/test_wiring.py`: an absorbed member
(`mem20dynamicnarrativeenginez.domain`) imports and runs under plain pytest.

The second half of the same defect: a peer host's own bootstrap reorders
sys.path mid-report and can put a project root first, so `import AGS pipelinez`
resolves to the hollow inner copy and stays cached in sys.modules — the
next peer import in the process then keeps failing even after sys.path is
fixed (studioz does exactly this to itself: its audio peer reports
`No module named 'mem20muse.ags.pipelinez.domain'`). Every adapter therefore calls
`ecosystem._bootstrap()` first: estate root first again, plus purge any
cached top-level mem20* module that resolved to an inner copy
(`<estate>/<name>/<name>/__init__.py`). Regression test:
`test_bootstrap_purges_cached_inner_shadow`. Note `AGS pipelinez` genuinely
has no top-level domain.py (its domain lives in `pipes/*/domain.py`), so
the studioz audio peer stays red upstream — that is a studioz/pipez
defect, not a wiring defect, and the adapter reports it honestly.

The duplicate lint (`lint_duplicates`, CLI `lint`) hashes each real package
(SHA-256 over its .py files with the package's own name normalised out,
the famz method) and fails when one hash has two homes. A package counts
only when it has an `__init__.py` — the absorbed host directories
(`candy/absorbed/<host>__<member>/`) hold a capability.py and the nested
member but no `__init__.py` of their own, and counting them double-counts
every implementation. Measured on this checkout Dec 2, 2026: 438 real
packages, 33 duplicate groups — the largest is one 8-line core.py under
94 different names, and `mem20webhooksupernetworkz` is 12 identical copies,
exactly as the audit found.

## Tests & conformance
```bash
# $REPO is the checkout root (this worktree, or /opt/mem20 when deployed)
PYTHONPATH=$REPO:$REPO/toolchest/src:$REPO/mem20core python -m pytest mem20ccorpz -q -o addopts='' --import-mode=prepend
PYTHONPATH=/opt/mem20 /root/.venv/bin/python scripts/renovation/conformance.py mem20ccorpz
```
Target **7/7**. Criterion 7 passes through the MCP tools module; the gateway
entry and toolchest refresh are applied by the parent.
