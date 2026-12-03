# mem20dreamz — 4.0 promotion gate

The dream engine. Iteration must **improve**, never **condense**.

## The defect this replaces

`cog/braid_dream_section.py:115` did `st["seed"] = out[:300]`. Every iteration
read a 300-character tail of the previous output, so early structure could not
survive and each pass was a resample rather than a revision. Measured on a real
run before the fix, the artifact oscillated `273 -> 993 -> 246 -> 11625` —
regeneration with a lottery. A lineage now keeps the artifact in full, every
intermediate version, an invention register, and its own evolving config.

## Panel: one model per member

The owner's rule. A single-model panel makes its blind spot *systematic*: every
member can be confidently wrong the same way, and agreement is laundered into
consensus. Eight distinct models, every one verified to answer on this host by a
real call. `assert_roster_valid()` **raises** on a duplicate model — it used to
deduplicate silently, which quietly deleted the `systems_inventor` role and left
the panel with a hole nobody could see.

## Remote providers (MEM20_DREAM_PROVIDER)

The local panel is slow: the writers generate up to 16,000 tokens and a 2-core
box with no GPU takes ~1h+ per iteration. Setting `MEM20_DREAM_PROVIDER`
swaps the roster to a remote provider; the local panel stays the default and
the fallback. Keys come from `/opt/mem20/secrets/.env` (via `llm.env_value`),
never from code. No signup or spending is needed for the free pick.

| preset | provider | cost | free-tier limits (Dec 2026) | verified roles |
|---|---|---|---|---|
| `gemini` | Google AI Studio (Gemini) | $0 | Flash 5 RPM / 250K TPM / 20 RPD; Flash-Lite 15 RPM / 500 RPD; 64k max output | 5 of 8 |
| `deepinfra` | DeepInfra | ~$0.03–0.05 / iteration | paid, $30 credit on this host; 200 concurrent/model | 8 of 8 |
| `openrouter` | OpenRouter `:free` models | $0 | 50 req/day unfunded; 1,000/day after a $10 lifetime purchase | 6 of 8 |
| `auto` | first funded remote, else local | — | gemini → deepinfra → openrouter | — |
| `local` | (default) the keyless panel above | $0 | 30s per-provider rate limit | 8 of 8 |

A role whose remote model has not been verified answering is filled by its
local member instead, and `roster_status()` names the filled roles — a preset
is never silently half-remote. A named provider whose key is not funded falls
back to the local panel with the reason reported; an unknown preset name
raises instead of silently running local. `MEM20_DREAM_MODEL` overrides
models: comma-separated `role=model` pairs, or a bare model id for the
`systems_inventor` writer. Overrides still obey the distinct-model rule.

```bash
# run the next dream on Gemini (free tier), writers remote
MEM20_DREAM_PROVIDER=gemini python -m mem20dreamz run --dream-id <id> --iterations 2
```

Free-tier honesty: Gemini's free tier was heavily overloaded at probe time
(Dec 2, 2026) — several models returned 503 and one hung on a read timeout.
The engine retries each call 3×, and a panelist that still fails is recorded
and the run continues with the surviving members. If the overload persists,
`deepinfra` (paid, ~$0.03–0.05/iteration) is the reliable fallback, or
`openrouter` for a second free option.

## Grounded seeding: dreams fed by real material

The idle fleet's 442 random-seed dreams produced 0 inventions; all 9
inventions came from Jesse's two hand-seeded dreams. A random cue is a
collision of two words with no material behind it, so the panel can only
riff on the words themselves. Idle dreaming now draws from a grounded
pool instead (`mem20dreamz/grounded.py`): four source families, rotated
weighted toward the series, deduped on an issued ledger in the idle state
(`grounded_issued`). The old random cue generator (`seeds.py`) is the
fallback ONLY when every grounded source yields zero seeds on a turn, and
each fallback firing is recorded in state (`random_fallback_count` plus a
timestamped entry), so fallback firings are visible. When the sources are
non-empty but everything has been issued, the pool raises `SeedExhausted`
rather than silently repeating a seed.

| family | what it reads | bounds |
|---|---|---|
| `series` | all 4 series, re-read every turn: THE Z CORPS comics (`docs/series/comic/`, `comics/the-z-corps/`), Mem20-naration's Chronicles (`docs/series/chronicles/`, `docs/app/narrative/`), Z Corps cartoon (`docs/series/cartoon/`, `comics/the-z-corps-cartoon/`), Gabe's WaterShack (`docs/series/watershack/`) | small file set, re-read each turn; an empty dir yields no seeds and is recorded empty, never faked |
| `estate` | markdown across the estate: `docs/**`, `roadmaps/**`, READMEs | per-file cap ~200KB, walk capped (~5000 files / 15s), most recently modified first, max ~100 seeds per harvest; skips `.git`, `node_modules`, `__pycache__`, `.venv`, `secrets/` |
| `github` | any PUBLIC repo on GitHub, starting from the 40 public repos in `mem20dreamz/neighbors.json` | one repo per turn (round-robin), file list cached ~24h, at most 3 files read; `gh api` when available, unauthenticated `api.github.com` as fallback; reads `X-RateLimit-Remaining` and backs off honestly on 403/0 — never a faked harvest. PUBLIC ONLY: private repos are never attempted. |
| `agensi` | public Agensi marketplace listing pages (`https://www.agensi.io/openclaw-marketplace` + category pages), read over plain HTTPS with no auth, no helper, no sign-in — verified publicly browsable Dec 2, 2026 | at most ONE fetch per turn (home page first, then category pages discovered from it, each at most once per ~24h, 1h backoff after a failure); results cached ~24h in state; `User-Agent: mem20dreamz-grounded-harvester`. Listings ONLY (title, creator, price, description, uses, rating, listing URL) — never a skill body, never a buy/checkout flow, never a saved/copied/exported skill file. A failed fetch is logged in pool stats and the source is skipped for that turn; a dream run never fails over Agensi. |

A seed carries its provenance into the lineage: `seed_source` on
`Lineage` (`{"kind": "series"|"estate"|"github"|"agensi"|"random_fallback",
"series", "path", "repo", "excerpt", "sha256", "canon"}`), threaded through
`engine.new_dream(..., seed_source=...)`, persisted in `lineage.json`
(backward compatible: old files without the field load with `{}`), and
shown in `status()` as `seed_source_kind` / `seed_source_path`. That is
how later analysis tells which sources produce inventions.

Canon guard (series seeds): the bible
(`~/workspace/your_files/z-corps-cartoon-series-bible.md`, the source of
truth) marks cartoon expansions the comics do not say with `[INVENTION]`.
A seed built from such material carries the guard in its canon note and
its text ("[cartoon invention — not comics canon]") and must never present
it as comics canon. The in-repo bible copy
(`comics/the-z-corps-cartoon/series-bible.md`) is one sentence behind the
source of truth — it lacks the three-realities-three-pipes rule — so the
canon notes in code, not the harvested file, carry the canon.

Refresh the neighbor list by hand: re-check with `gh repo list <owner>
--limit 100 --json name,visibility,description,updatedAt` for
`bythewayz66-glitch`, `playtorawx-ui`, and `JaysonAIOnline`, then update
`neighbors.json` (see its `refresh` note). The list is a deliberate,
reviewed choice, not a crawl. The MCP connection to Agensi stays an
optional richer path for later (library access, etc.) — it is not built
here; browsing the public marketplace needs no connection at all.

```bash
# preview the next grounded seed without consuming it, plus pool stats
python -m mem20dreamz grounded
# pool stats per source: available/issued, last harvest, failures, empties
python -m mem20dreamz seed-sources
```

## Cross-subsystem wiring (mem20 4.0 criterion 6)

A dream is only worth keeping if it is *new* and *true*. The engine already
measures novelty against its own lineage; `mem20dreamz/ecosystem.py` adds the
estate's other half, so a candidate that invents a fact, ships broken code or
blows a triangle budget is caught before promotion.

| subsystem | function called | what it answers |
|---|---|---|
| `memory_engine` | `memory.recall` / `memory.remember` | what the estate already knows about the seed |
| `mem20crewz` | `guardrails.Guards.check_clearance` | may this dream rest on these facts |
| `mem20verify` | `linters.ALL_CHECKS` (each invoked) | is the dream's code structurally sound |
| `mem20kilnz` | `budgets.check_triangles` | is the proposed asset within its authored budget |
| `mem20corez` | `mlp.CharMLP.perplexity` | how unlike the corpus is the candidate |
| `mem20cliz` | `build_envelope` / `split_json_flag` | the fleet's shared `--json` envelope |

`DreamGate.ground()` runs before the dream; `judge()` runs after it. A subsystem
that is missing or raises is recorded as `{"ok": false, "error": ...}` and never
aborts the dream — but `report.promotable` is then `false`, so a caller can
refuse to promote an unverified candidate instead of guessing.

## Runnable example

```bash
cd mem20dreamz
MEM20_STORE_PATH=/tmp/dz-demo python3 - <<'PY'
import sys
sys.path.insert(0, "."); sys.path.insert(0, "..")
from mem20dreamz import ecosystem

out = ecosystem.run_gate(
    "dream.mesh",
    "A lighter prop mesh at 4000 triangles.\n"
    "```python\ndef within(n):\n    return n <= 6000\n```",
)
print("promotable:", out["promotable"])
print("subsystems:", out["subsystems"])
print("lint clean:", out["lint"]["clean"],
      "| budget ok:", out["budget"]["within_budget"],
      "| perplexity:", round(out["distance"]["perplexity"], 2))
PY
```

Real output of the block above, run on this branch:

```
promotable: True
subsystems: ['memory_engine', 'mem20crewz', 'mem20verify', 'mem20kilnz', 'mem20corez']
lint clean: True | budget ok: True | perplexity: 58.84
```

## MCP surface (criterion 7)

Registered in `mcp/tools/dreamz_tools.py` and mixed into `mcp/server.py`:

| tool | what it does |
|---|---|
| `dreamz_status` | is the engine importable, and what does it wire to |
| `dreamz_ground` | what the estate already knows about a seed |
| `dreamz_gate` | judge a candidate before promotion (all five subsystems) |
| `dreamz_estate` | installed vs claimed vs phantom subsystems |

## Tests

```bash
cd mem20dreamz
python3 -m pytest tests/test_ecosystem.py -q
```

`tests/test_ecosystem.py` asserts on the values the *other* subsystems compute —
a dream recorded through the gate is read back by the engine's own `recall` and
labelled `agent_generated`, a known-bad snippet is caught by `mem20verify`, an
over-budget triangle count is rejected by `mem20kilnz` — so the wiring is
exercised, not merely declared.

## Verification

```bash
cd /opt/mem20
python3 scripts/renovation/conformance.py mem20dreamz
```
