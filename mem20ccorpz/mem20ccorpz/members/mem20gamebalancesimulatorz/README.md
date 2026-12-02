# mem20gamebalancesimulatorz — Game Balance Simulator

Balance measured, not guessed: DPS, TTK, economy, difficulty curves, and
deterministic seeded Monte Carlo scenario/agent simulation with
sensitivity analysis and balance guardrails.

Absorbed into the Creative Corps (`mem20ccorpz`) in Wave 1, Dec 2 2026.
The original at `mem20simz/mem20simz/sims/mem20gamebalancesimulatorz/`
was removed; this directory is the one copy.

## What it does

- **Legacy API (`domain.py`).** `dps(damage, attack_speed)`,
  `ttk(health, dps_val)`, `economy_balance(income, expenses)`,
  `difficulty_curve(levels, base, growth)`, `balance_check(stats,
  targets)`, `win_rate(simulations)`.
- **Monte Carlo simulator (`domain.py`).** `run_scenario` (one
  seeded combat/economy/progression run) and `monte_carlo_balance`
  (all strategies × N runs, distributions with p05/p50/p95,
  outliers, per-parameter sensitivity, balance diagnostics with the
  0.35–0.65 balanced band). Deterministic for a given seed.
- **Runtime (`runtime.py`).** The estate template runtime: SQLite WAL
  store, Engine with validation/quota/policy guards, SDK, and an HTTP
  cockpit (`/execute`, `/health`, `/metrics`, `/doctor`, `/`). With
  `operation_kind: progression` (see `CAPABILITY.json`), an `execute`
  payload carrying balance keys (`balance`, `combat`, `economy`,
  `monte_carlo`, `runs`, …) also runs the domain layer plus the six
  peer signals in `ecosystem.py` (skill progression, player
  motivation, level architecture, community challenge, skill transfer,
  impact rewards) — each wrapped so a missing peer reports `ok: false`
  instead of crashing.

## CLI

```bash
# Runtime CLI (needs this directory's CAPABILITY.json; --config overrides)
python -m mem20ccorpz.members.mem20gamebalancesimulatorz execute '{"xp":120,"balance":true,"damage":10,"attack_speed":1.4,"health":100,"runs":20,"seed":0}'
python -m mem20ccorpz.members.mem20gamebalancesimulatorz simulate
python -m mem20ccorpz.members.mem20gamebalancesimulatorz benchmark
python -m mem20ccorpz.members.mem20gamebalancesimulatorz metrics
python -m mem20ccorpz.members.mem20gamebalancesimulatorz serve --port 0
```

## Domain functions (`domain.py`)

- `dps`, `ttk`, `economy_balance`, `difficulty_curve`,
  `balance_check`, `win_rate` — the legacy API (see above).
- `run_scenario(config, strategy, seed, runs_per_scenario=1)` — one
  seeded scenario run (winner, rounds, remaining HP, gold, XP,
  level, upgrades).
- `monte_carlo_balance(config=None, strategies=None, runs=100,
  seed=0)` — the full deterministic balance report.
- `DEFAULT_CONFIG` — the default combat / progression / economy
  config and the four player strategies (aggressive, balanced,
  greedy, turtle).

## MCP tools

`mcp/tools/mem20gamebalancesimulatorz_tools.py`:
`gamebalance_simulate` (config + strategies + runs + seed),
`gamebalance_stats` (damage / attack_speed / health / income /
expenses / levels / stats / targets), `gamebalance_status` (the six
peer signals).

## Tests

`tests/test_domain.py` — 5 tests over the legacy API, run under the
CI-style invocation (venv python, `PYTHONPATH` incl. `toolchest/src` +
`mem20core` + project root, `--import-mode=prepend`, `-m "not
integration"`).

## Wave 1 fixes (what changed in the move)

- `CAPABILITY.json` added in this directory. The old runtime default
  pointed at the host's `sims/` directory, which never had one, so
  `python -m <member>` always failed with `FileNotFoundError`. The
  runtime default now points at the member's own `CAPABILITY.json`.
- The tests now import the member's own domain
  (`mem20ccorpz.members.mem20gamebalancesimulatorz.domain`). Before
  the move they imported the host `mem20simz.domain`, which only
  re-exported these same functions — the member's domain was never
  tested directly. It is now.
- The host `mem20simz` domain still re-exports `dps`, `ttk`,
  `economy_balance`, `difficulty_curve`, `win_rate`, now from the
  member's new home, so existing host callers keep working.
- The `log_message` no-op in `runtime.py` is removed, not justified:
  the stdlib default logs each request to stderr, which is the real
  access log for a live service.
