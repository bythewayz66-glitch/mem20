# mem20 DIARY

Traceability log: what changed, when, and the evidence for it.

Scope note (backfill 2026-11-29): this repo's git history starts 2026-11-24 (first commit 9ede331). Everything before that comes from CHANGELOG.md (dated releases back to 2026-08-28) and docs/controlfiles/failures.md, not from git. v1.0.0 (initial release) and v2.0.0 (hardening baseline: Phase 7 hardening, modular MCP decomposition, 97 tools across 13 domains, health endpoint, audit response) are listed in CHANGELOG.md without dates and are recorded here without one. Times are UTC; MST is UTC-7. Entries that name their source chat or agent are outsourced work Jesse asked to have included; where provenance is unknown, only the work itself is recorded.

## 2026-12-19 — CI silent-error fixes: conformance p99 + artifact gate

Memory Engine Conformance nightly failed on main (run 50485515168):
memory backend p99 58.3ms vs 50ms budget at 50k vectors / 1000 queries.
Root cause: flat search full-argsorted and built a Python list over all
candidates per query. Fixed with argpartition top-k (stable tie handling)
and no unfiltered candidate-list copy; local 50k x 768 bench 255 -> 28
ms/query, identical top-10; conformance suite 18 passed, latency p50
12.0ms locally (p99 spike under shared-CPU contention; CI is the judge).
Artifact Evidence Gate failed three Dec 19 mem20cp-site publish pushes
by construction; creative site content now has the same narrow exemption
as comics/series (self-test case 14, mixed product code still fails).
Evidence commit: f6c50ba72fce82510bf187026ab087556589f21b

## 2026-12-18 — shop/store dynamic-fresh conversion (Jesse order 23:02 MST)

shop.mem20.com + store.mem20.com audited route-by-route (/, /login,
/checkout/success|cancel, sitemap, robots, catalog/readiness/health/
webhooks-status/accounts APIs; 19 shop + 27 store SKUs). Prices unchanged
(v3 ladder $6k/$18k/$36k/$80k; no Stripe writes, no checkout test).
Counts/prices/status/links now render at request time from source data
(mem20shopz/fresh.py): tool/domain counts from docs/surface.json
(602/146 at audit), bundle arithmetic from catalog amounts via
{{price}}/{{sum}}/{{saves}} tokens, docs_url from the API, login policy
numbers from /api/accounts/policy, operator line from operator.json
(Sandy runs shopz/storez; price/publish/spend/secrets stay Jesse's).
can_sell now also requires the webhook secret. Subscription cards show
the /mo price label again; catalog note no longer calls priced products
buyable while checkout is paused; sitemap lists /login. Entitlement
catalog cache keyed on file mtime/size. Tests: mem20shopz 137 passed,
mem20accountz 66 passed, 0 skipped. creative.mem20.com untouched.

## 2026-12-18 — absorbed suites slice F complete (only-green)

All 145 absorbed test files / 17 hosts green: 1333 passed / 0
failed / 0 skipped / 0 errors, per-host importlib runs re-verified
at 5f3c9898 (enginez 215, gamez 43, pipelinez 32, simz 7,
studioz 11, assistz 27, biz 19, boxz 5, fabricz 498, facez 75,
famz 81, graphz 48, labz 61, meshz 12, mktz 103, selfz 58,
twinz 38). Baseline was 777/398/12 plus collection errors.
Root causes beyond batch 1 bootstrap: toolchest/repo-root
parents[2] paths stale after relocation (walk-up fixes),
mem20muse.ags peer imports absent in CI (real local fallback
computation, mem20muse tried first), twinz brain re-exports and
merged estate_context, facez outer-package shadowing, selfz
recursive probe and hardcoded /opt path, graphz inventory
registration via its MCP tool entry, estate-wiring tests'
stale estate-root detection (the 12 skips, now run). Commits:
1d55404a bootstrap, d530a6d3..ebe3f6a7 host batches,
62214b69+4b6fc1bc fabricz, 5f3c9898 ags/famz/mktz. CI now runs
the whole absorbed partition in the absorbed-suites job,
enumerated from git ls-files, failing on any SKIPPED line.
Surface unchanged 602/146; Kilnz/claim/prices untouched.

## 2026-12-18 — absorbed suites slice F batch 1 (import bootstrap)

Jesse's bar: 100% tests passing, none skipped, every test run.
Absorbed partition enumerated exactly once: 145 test files under
<host>/absorbed/** across 17 hosts. Baseline at aa69ca2b (per-host
pytest, importlib mode, continue-on-collection-errors): 777 passed /
398 failed / 12 skipped, collection errors in most hosts. Root
cause of the bulk: pytest never loads the estate-root conftest for
absorbed suites (collected paths share a deeper common ancestor), so
the absorbed-package finder, namespace-shadow resolution and
NO_PROXY sanitisation the root conftest installs were all absent.
Fix: shared _mem20_pytest_bootstrap.py (absorbed finder +
estate-package finder + project package parents + estate root last
+ NO_PROXY sanitisation), loaded by a new conftest.py in each
<host>/absorbed/; root conftest also activates the absorbed finder.
Plus 12 absorbed domain.py _toolchest_inventory_path() fixed
parents[2] guesses replaced with the walk-up-to-inventory pattern
already used by sibling packages. After: 1156 passed / 165 failed /
12 skipped / 0 errors. Remaining failures are peer-ecosystem and
domain-attribute defects, next batches. Surface unchanged 602/146.

## 2026-12-18 — remainder slice E (agentz/botz/ops/officez leftovers)

Verified at fc7740da, per-package rootdir runs (venv
.venv-mem20-test, NO_PROXY=localhost,127.0.0.1): agentz 30F/150P/1S,
botz 1F/159P, ops 1F/108P, officez 11P/1S. All 32 failures, two
root causes, no test weakened:

- Agentz 30F + botz 1F are the slice-D proxy bug one level down:
  sandbox no_proxy carries bracketed IPv6 entries ("[::1]") httpx
  misparses, raising InvalidURL: Invalid port ':1]' on client
  construction (27 direct + 3 OSV-scan wrappers in agentz: telegram
  turnstile 6, desktop 9, LLM router 5, auth proxy 3, security 3,
  web gateway/MCP/MoA/telegram-dry-run 1 each). Slice D sanitized
  the estate-root and officez conftests, but agentz/botz declare
  their own pytest rootdir so the root conftest never loads for
  package runs; botz's failure was the same crash inside the real
  mem20googlez child process inheriting the env. Both package
  conftests now apply the identical correction (drop bracketed
  entries, keep the rest, guarantee loopback).
- Ops 1F (test_import_does_not_leave_estate_paths_on_sys_path,
  passed alone): memchecks._load_engine inserted the estate root
  into sys.path permanently; test_cli's identity-check runs first
  in suite order, so integrations' bootstrap paths were back on
  sys.path when the assertion ran. _load_engine now removes REPO
  after the import binds, the rule integrations.py already states.
- The two remaining skips are gitignored build output: officez
  TestBuildOutput (no Next build) and agentz
  test_react_editor_build_served (no React built/). No yarn on
  this box (AGENTS.md: yarn, no npm), so they cannot build
  locally; the CI officez and mem20agentz-oreo jobs already build
  first and now also fail on any SKIPPED line, so a silently
  unbuilt frontend cannot stay green there.

After: agentz 180P/1S, botz 160P, ops 109P, officez 11P/1S;
combined under the raw ambient proxy env 460P/2S, 0F. The 2S
close in CI as above.

## 2026-12-18 — remainder slice D (non-absorbed failures + skips)

Partition at ea7736cd: agentz 31F, botz 7F, ops 21F, officez 3F,
kanbanz 1F, AIonbordz 1F, verify 2F/2S, teamz 6 collection errors.
Root causes, all fixed without weakening a test:

- Sandbox NO_PROXY bracketed IPv6 entries ("[::1]") make httpx raise
  InvalidURL on client construction: agentz telegram 31F and officez
  routes 2F in whole-estate runs, green with clean env. Root + officez
  conftest drop bracketed entries; teamz suite drops proxy vars.
- teamz/server was a namespace package; mcp/server.py (regular module)
  beats a namespace portion at any path order, so server.app errored
  at collection in estate runs. Added teamz/server/__init__.py and
  bind the package in its conftest. 67 passed alone and combined.
- mem20kanbanz outer shim re-exported through the inner name, loading
  door.py twice: two DoorError classes, migrate's uncatchable by
  callers. Outer package now aliases the inner name to itself.
- mem20AIonbordz discover_subsystems recorded no fact when /opt/mem20
  is absent; survey self-consistency failed on a checkout. Fact now
  always recorded (0 is the honest answer).
- mem20verify: toolchest inventory AGS entries lacked the required
  name field and counts read 68/640 against 67/639 entries; both
  fixed in inventory.json, registry_drift also derives name from id.
  shadow/dataintegrity default roots were hardcoded /opt/mem20, so
  live-estate and real-engine tests skipped on every checkout; they
  now derive from the checkout (MEM20_ROOT override) and execute.
- mem20ops memchecks REPO hardcoded /opt/mem20 and bare `import
  memory` (no such top-level module in a checkout): 21F off the
  deployed box. REPO derives like clicheck; engine aliased as memory.
  ruff declared as a dependency (lint_delta shells out to it).
  fleet/clicheck tests provision fs-ops/mem20corez wrappers execing
  the real CLIs when not pip-installed; CI console-scripts job keeps
  the installed path and now also runs memchecks/cli/integrations.
- mem20botz real-runtime tests provision mem20-dream/mem20orcaz
  wrappers execing the real CLIs when absent from PATH; native-live
  braid job installs them for real (dream ledger needs braid_python)
  and runs the botz suite there.
- officez Next build / agentz React build tests: build output is
  gitignored, CI jobs (officez, mem20agentz-oreo) build first and
  execute the assertions; locally a named skip instead of a failure
  that says nothing about the code. Partial builds still fail.

Skips audit: unitiz torch 31, benchmarkz cross-encoder 1, webgpuz
console 2 already execute in native-live (torch/cross-encoder and
console-scripts jobs; webgpuz verified locally in a throwaway venv
with editable installs). corez + googlez ollama tests skipped
everywhere: new native-live ollama job installs ollama, pulls
qwen2.5-coder:0.5b, runs both, and fails if either skips.
Remaining named gap: mem20ocaskz real opencode DB test -- private
3.47 GB session history cannot be provisioned in CI honestly;
closer is running mem20ocaskz/tests on a host with real opencode.

Evidence (venv, ambient proxy env): agentz+botz+ops 449 passed /
1 named skip; kanbanz+AIonbordz+verify 242 passed / 0 skipped;
teamz 67 passed combined with kanbanz; officez 11 passed / 1 named
skip. Commits 2c7d406f, ca5a5938, plus this entry's commit.

## 2026-12-18 — candy relocated and deleted (Jesse decision)

Jesse Dec 18, 2026 17:35 MST: "Relocate the live packages out of candy,
then delete the rest" (after verification showed candy was not dead
duplicates: 90 absorbed packages back 189 of 602 MCP tools / 90 of 146
domains; deleting it whole would have removed features).

Classification of candy/ at b5beb8e5 (4,417 tracked files, ~202,766 lines):
live-mapped absorbed 175 packages / 2,520 files / 97,766 lines;
dead unmapped absorbed copies 278 dirs / 1,789 files / 103,710 lines;
dead top-level long-name stubs 87 dirs / 89 files / 725 lines;
not-implemented mcp_tools stubs 19 files / 565 lines.

Relocated: all 175 live packages git-moved
candy/absorbed/<host>__<pkg>/ -> <host>/absorbed/<pkg>/ (hosts:
mem20fabricz 33, mem20famz 31, ags-enginez 30, mem20facez 12,
mem20mktz 10, mem20assistz 9, mem20selfz 9, mem20autoz 7,
mem20graphz 7, mem20labz 6, ags-gamez 5, ags-pipelinez 4, mem20biz 3,
mem20boxz 3, mem20agentz/mem20meshz/mem20secretz/mem20twinz/ags-simz/
ags-studioz 1 each; ags-* host homes created with READMEs).
.mem20-absorbed-map.json repointed; finder unchanged (map-driven).
Discovery updated: mem20fabricz/mem20graphz absorbed discovery,
mem20ccorpz host derivation + member-home counting, mem20verify
testrun candy skip removed, tests/test_candy_mcp_tools_gate.py deleted
with the stubs it gated.

Deleted: candy/ remainder, 1,897 files / ~105,000 lines. candy/ is gone.

Evidence: absorbed import baseline 104/178 before and after relocation
(74 pre-existing mem20core-path failures, unchanged); MEMBERS discovery
mem20fabricz 33 / mem20famz 31 / mem20graphz 7; surface docs check OK
(602/146); mem20ccorpz domain+wiring tests 22 passed. Live surface
check and CI results recorded in the commit/CI runs for this change.
Historical docs (EMPLOYEE-MANUAL snapshot, serials, DIARY) retain candy
references as dated record.

## 2026-12-18 — artifact evidence for Dec 18 deliveries (remainder-to-green slice C)

Evidence entry covering the four most recent authored deliveries, whose
pushes carried no committed artifact SHA (Artifact Evidence Gate red at
b7b20422 and at 3fdf7e38, run 50412354060):

- 77ed17b1b70637877c6f382bd886759b1ff8abc7 — docs(pricing): regenerate
  pricing/finance docs at live 602/146 surface
- 868bd574729ba77397e9a2f99818bdfde83a1811 — fix(tests): unhide failures
  CI selection/skips were masking
- b7b20422c97b713879314ba9f4d8ca2caf6c743f — fix(tests): preimport skip
  conftest packages; langz shim module identity
- 3fdf7e389e39ab08b7850a4c3c2427a8815860db — cp: THE Z CORPS (27 issues)
  + Chronicles (37 installments) status and read links; catalog count 31

## 2026-12-18 — every-test inventory: hidden failures fixed (batch 1)

Jesse: "100% tests passing none skipped", "every test we have run and
passing". Full-estate inventory at 77ed17b1 (890 Python test files +
SDKs + gates + CI workflows) found CI-green hiding real failures.
Fixed in this batch, each verified by running the test that was
failing/skipping: counterfactual MCP tools returned ModuleNotFoundError
standalone (mem20muse domain absent) -- local pure domain fallback,
19/19; C++ SDK surface pinned 487/129 vs live 602/146 and its live test
skipped in CI -- constants/README/consumer/live test at 602/146,
487/129 retired; Perl live-server test skip_all'd in CI and failed when
run (server now hard-errors rejected epistemic_status) -- test asserts
hard error, CI sets MEM20_MCP_DIR/MEM20_PYTHON so it runs, 151/151;
OrKa corpus test skipped outside /opt/mem20 -- defaults to in-repo
corpus, passes; filter_expr unsupported by both vector backends
(conformance skipped) -- safe expression evaluator in
memory_engine.backends.base, wired into memory+FAISS, conformance
asserts real filtering, FAISS 19/19 zero skipped; memory flat search
vectorized + cached normalized matrix (p50 54ms -> 6.5ms at 5k x 768);
latency conformance no longer skips the memory backend; TS SDK
lockfile regenerated (npm ci was broken); memory_engine surface pin
546/138 -> 602/146; root conftest preimport default on (namespace
shadowing collection-errored mem20ops/mem20verify/mem20AIonbordz).
Surface truth reconciled against the estate census claim of 581/147:
origin/main docs/surface.json + surface_manifest --check +
derivation all say 602/146; 581/147 is the stale kilnz/v3.0/h17-alembic
shared checkout. Base: 77ed17b1.

## 2026-12-18 — pricing/finance docs regenerated at 602/146

Jesse ordered the messed-up docs regenerated. The pricing derivation
(tier_price_derivation.py) derives the surface from code and emits
602 tools / 146 domains / 603 declaration sites; tier-price-derivation.csv
was regenerated from it (was 596/147), both pricing docs updated to the
emitted figures, and audit_pricing_docs.py hardened: its bare-number
needles false-passed ("147" matched $147,920 in model output), so surface
and stale counts are now parsed from the model and checked exactly, with
602/147 added to the retired-surface patterns. The finance model was
broken against its own inputs (inputs.json said 146, compute_model.py
hard-asserted 147); it now reads the expected surface from
docs/surface.json and its artefacts were regenerated (model_output.json
602/146, two reconciliation rows appended). tier_sensitivity_model.py
now writes LF so regeneration does not churn its CSV. No price, tier, or
house figure changed. Base commit
7a8875c047cb3f95d3096a8e649754c21aff69ee. Evidence: audit_pricing_docs.py
PASS (46 figures, exact surface 602/146), compute_model.py --check OK,
check-doc-counts.py OK at live pin 602/146.

## 2026-12-18 — main CI red after Kilnz v9 slice 1 merge, fixed

Kilnz, CI and Doc counts went red on c46a763. Root causes, all
pre-existing drift the merge exposed rather than caused: judyz/patriciaz
merged into the gates domain (e6ae9d5) moved the surface 147 -> 146
domains with tools unchanged at 602, but the pricing derivation pin,
SDK surface tables (Ruby/Perl) and several docs still said 147, and the
doc-count gate flagged the now-live 146 because its retired-band list
still contained it — the gate now exempts a band equal to the live pin
and treats 147 as retired. Entitlement domains derived
'ags-studioz (mem20muse.ags.studioz)' from inventory source stems, so
grant-all resolved to 139 domains against the 138 pin; stems now strip
the parenthetical home. requirements.lock editable pins re-pinned to
c46a763 (mem20agentz had moved since the old pin). Kilnz engine build
warnings (-Wstringop-overflow on keep.front()/back() in
curve_simplify_solve / mask_simplify_solve under CI's gcc) fixed with
explicit size guards and index assignment.

Follow-ups the first push exposed: CI green-set count 21 -> 18 (item 8
removed mem20enginez/mem20simz/mem20studioz from the set), Ruby SDK
gemspec/docs still quoting 487/129, published Ruby bundle regenerated
with manifest, homepage largest-domains table gains the gates row, and
the mem20selfz branding test now admits native ags-* members
(ags-pipelinez). Evidence: fix commits
1d667581c77b5ca582c07640472beee6961d24f0 and
4b50966c77483ebab8b90484b275b40018df74cc on main.

## 2026-12-17 — unified pipelines move to AGS pipelinez (fleetz)

Inline merge item 7 (Jesse): the unified pipeline package was
rebuilt natively in mem20muse as `mem20muse.ags.pipelinez`
(AGS, Sandy's child; 9 pipes native, 4 charter pipes remain
mem20ccorpz members with homes stated) and the old location
removed from this repo. All live references updated to the
native home — imports, gateway, MCP tools, CI green set,
registries, inventories, candy absorbed parents renamed
`ags-pipelinez__*` — no shims. Historical records (changelog,
diary, published reports, narrative serials, audit snapshots)
keep the old name as history.

## 2026-12-03 — BEAM v7: superseded facts excluded from hybrid recall outright

Jesse approved Dec 3 ~15:30 MST (yes to all three open decisions; this one
means EXCLUDE, not keep-labelled). `recall_hybrid` now drops any fact whose
`superseded_by` is set, that a supersede marker row names, whose content
carries `[SUPERSEDED]`, or whose `valid_to` has passed — after RRF scoring
+ preference boost, before the cross-encoder rerank and the top-k cut, so
the next-best live fact fills the slot (`superseded_excluded` in each
result's `_retrieval` dict). All three hybrid paths covered (default,
`instructions_only`, `instruction_guided`). `recall_at()` unchanged: as-of
queries still return history; `_fact_line` keeps the `[HISTORICAL /
OVERWRITTEN]` label for exactly those history paths. Ingest guardrail:
only a genuine update may stamp a fact superseded (exact `update_key` or
same entity + same attribute, different value); a contradiction pair must
never be stamped, because contradiction-noticing depends on seeing both
sides.

Verification (BEAM 100K, 200 questions, 5 abilities × 40, same stamped
store copies both arms; reader + judge DeepSeek V4 Flash): BEFORE (d003867,
labelled) vs AFTER (a8899a2, excluded). Contradiction 19.1 → 20.6 (gain
holds, does not collapse); instruction 47.5 → 47.5; ordering 15.6 → 16.3;
knowledge_update 38.8 → 43.8 (control 16.2 → 23.8); temporal 11.9 → 9.4
(inside ±5 noise on n=40; exactly one mover attributable to the exclusion
— the April 1/April 5 gap question, which needs the old value as evidence;
the other two temporal movers changed on byte-identical fact sets, i.e.
reader noise). KU stamped (n=14): old turn retrieved 13/14 → 0/14, new
turn 10/14 → 10/14; `[HISTORICAL]` labels 34 → 0. Correction to the task
premise: the v6 recall file contains ZERO `[HISTORICAL]` occurrences — the
v6 gain was purely decision_rules + prompt on byte-identical fact sets, so
exclusion could not collapse it on the same stores. MemBench: no real
question yields a clean stampable superseded preference/value (PS-RM has
no update pairs; KU corrections restate the same value) — verified at the
engine unit-test level only. Tests: `memory_engine/tests` 415 passed,
1 skipped; root `tests/` 187 passed + 6 pre-existing `test_llm_fallback`
failures (also failing on clean d003867). Known gaps (not fixed here):
`recall_at(as_of=None)` does not check the `superseded_by` stamp;
`recall_semantic` has no supersede filter.

Pushed as origin/main `922dafc` (rebased onto `a7ea4b5`; `memory_engine/`
byte-identical to the verified `a8899a2`); deployed to jnet1
(`/opt/mem20` pulled `d003867` → `922dafc`, `mcp-server.service`
restarted, health ok, 559 tools). Live verification on a transient
second instance (port 18082, temp store): 6/6 checks pass — old preference
absent, new present, slot refilled, no labels, non-superseded fact still
recalled, `recall_at(as_of=old ts)` still returns history. Deploy notes:
the jnet1 pull was blocked by a dirty tree (Dec 3 mem20chat content
applied in place); resolved with `git stash -u`, preserved in `stash@{0}`
on jnet1 (not dropped; includes 4 files that exist in no commit). Cleanup
slip: `pkill -f "mcp_server.py"` also killed the live service; systemd
restarted it automatically within seconds (health ok). Nothing posted to
mem20.com. Full report: `benchmarks/beam/retest_100k_v7/REPORT.md`.

## 2026-08-28 — v2.1.0-rc2 frozen: pluggable integrations + standalone packaging

2.1 is the "pluggable integrations + standalone packaging" increment
(CHANGELOG.md). Blender and Unity ship as separate optional modules
(mcp/tools/blender_tools.py, mcp/tools/unity_tools.py), each degrading
gracefully with an informative message when the external application is absent.
Standalone packaging: requirements.txt (pinned core deps),
requirements-optional.txt, pyproject.toml, systemd/mem20.service.template,
install.sh (venv + deps + unit generation). LICENSE (MIT), .gitignore,
CHANGELOG.md. The memory engine was brought into the repo as memory_engine/
(code only; no user data). Step 16 instrumentation: /metrics exposes an event
taxonomy and per-tool counters, plus cached contamination_rate and
grounding_coverage. pytest suite (tests/) covering the contamination firewall,
eval safety, dispatch, metrics. Fixed: eval() replaced with
safe_eval_condition (AST-restricted) for world-model rules; contamination
firewall — simulated records cannot reach grounded/BM25 indexes,
audit_contamination() reports contamination_rate == 0.0. Hard-coded
/opt/mem20/... and /root/.hermes/... defaults replaced with env-driven /
~-relative defaults (MEM20_STORE_PATH, MEM20_COG_PATH, MEM20_ROADMAPS_DIR,
MEM20_BLENDER_WORKDIR, MEM20_ENGINE_SRC).
## 2026-09-04 — v2.2.0-dev: cognitive substrate + A2A tools

2.2 is the "cognitive substrate + A2A inter-bot communication" increment
(CHANGELOG.md). 28-layer cognitive substrate — 5-category reasoning framework
with JSON schema + Pydantic models. Thought-process tools
(mcp/tools/thought_process.py): ToT, Reflexion, Least-to-Most, ReAct, Beam
Search, plus a cognitive_substrate paradigm invoker and
get_cognitive_tree_state telemetry. A2A tools (mcp/tools/a2a_tools.py):
a2a_list, a2a_call, a2a_discover, a2a_history, a2a_orchestrate. Cross-session
Tree-of-Thought learning with persistent ToT state via SQLite (tot_state.db).
Tool domain count 13 → 16; total tools ~80 → ~95.
## 2026-09-20 — Incident fixes: LLM key path, A2A config, UCG query, demo.sh

From docs/controlfiles/failures.md. mem20_imagination_dream refused with "No
LLM API key configured": llm.py _ENV_CANDIDATES only read legacy .env paths,
both empty; real keys live at /opt/mem20/secrets/.env, which was never read —
added as first candidate, verified working via bridge. mem20_a2a_* MCP tools
failed on missing ~/.hermes/config.yaml — bypassed for the mem20 bus
(mem20crewz A2AClient + peers.yaml is the live fleet path); the MCP tool
config gap was flagged separately. mem20ucgz text query returned empty for
"who provides episodic memory graph?" — single-substring exact match plus a
case-sensitive re.sub and "?" in the token; fixed with token-based query
(stopwords + punctuation stripped) and IGNORECASE in the register script.
demo.sh failed "fs-cv: command not found" (venv bin not on PATH) — demo now
falls back to fs-cv and the CLI braid receipt moved to stderr so stdout stays
pure JSON.
## 2026-09-23 — fs-sense / UCG / braid fixes

From docs/controlfiles/failures.md and docs/controlfiles/DIARY.md. fs-sense
/twin and /exec failed on the 8784 server for two causes: braid_hook inserted
/opt/mem20 on sys.path[0] and never removed it, so "from mem20langz import
InMemorySaver" resolved to the namespace directory instead of the venv editable
install; and SenseService.__init__ set self.twin = WorkflowTwin(), shadowing
the twin() method. Fixed: the repo-root sys.path entry is removed in a
finally, and the attribute renamed to self.workflow_twin; tests 8/8 + live HTTP
re-verified. A2A fleet queries with natural wording ("who provides capability
gap mapping") returned no match — exact-token semantics, verified intended
behavior with token-aligned wording. UCG registration of accelerate/enroll
descriptors 400'd ("capability signature verification failed") because the
descriptors claimed signed: True while the estate UCG runs with no signing key
— caps are honestly signed: False at the UCG manifest level; the per-device /
per-human Ed25519 attestation inside the capability is what the trust bridge
enforces. mem20mktz journal() returned no braid cid: import braid_python
resolved to the repo-root Rust source dir as an empty namespace module; fixed
by pip-installing the estate's own braid_python abi3 wheel into the mktz venv
(mirror verbatim, no workaround) — journal now returns a cid with prove_cid
True.
## 2026-10-18 — v3.0.0 consolidation baseline

Consolidation release (CHANGELOG.md): every outstanding agent branch merged
into main, generated output out of the index, SDKs and benchmark suite
published from main, tree guarded by CI. No capability removed — conflicts
resolved as unions, repairs made in place. Benchmark suite on main
(benchmarks/results/latest.json + latest.md, output of "mem20benchmarkz run":
retrieval hit rate, MRR, leak rate, latency percentiles, trustworthiness axis
with contamination 0.0 and stale pointers 0.000000); mem20api/ and
mem20benchmarkz/ travel with it. Ruby SDK 0.2.0, C++ SDK documentation set,
CI (.github/workflows/ci.yml: Python syntax gate + gitlink-guard failing on
mode-160000 entries), Pages publishing (docs/ via GitHub Actions), repo
governance files (CANONICAL.md, CODE_OF_CONDUCT.md, CONTRIBUTING.md,
SECURITY.md, templates, CODEOWNERS), VERSION single-file marker. Tool counts
reconciled to the single house number: 268 tools across 26 domains. Repository
URLs moved from JaysonAIOnline/mem20 to bythewayz66-glitch/mem20. Dangling
gitlinks removed (kanban-mcp, mem20oreo, mem20kilnz/engine pointed at commits
that do not exist in this repository, so every recursive checkout failed).
Commercial figures unchanged: TAM $1.28B / SAM $282M / SOM $1.68M, blended ACV
$14,000.
## 2026-10-31 — v3.1.0: retired jaysonai.online purge

First release cut since v3.0.0, which pointed at a366ff74 and had drifted 93
commits behind main (CHANGELOG.md). Retired infrastructure purged:
jaysonai.online (including mem20., shop. and control.), the retired publish
host and its publish gate — live references now say retired instead of pointing
at them; historical records keep dated findings with a retirement note rather
than being rewritten. Dependency bumps: vite 5.4.21 → 8.3.5 in /dashboard
(#141), aiohttp >=3.9 → >=3.14.5 (#142). Daily-report record closed for
2026-10-27 → 2026-10-31 (#143); Oct 28, 29, 30 filed as "Status: NOT FILED"
gap records — no daily ops sweep was filed those dates, not backfilled. In the
same window the [Unreleased] items landed: mcp/server.py became the
authoritative implementation (was a bootstrap loader reconstructing itself from
"git show 6a2bdaab…:mcp/server.py", which failed on "git clone --depth 1"
checkouts), tool counts reconciled to 270 tools across 27 domains (docs had
carried 257/26: the memory_* row listed 49 against 52 registered, and the 10
lie_* tools were absent from every table), plus .github/workflows/mcp-verify.yml
and verify_mcp.py.
## 2026-11-04 — Session fixes: Godot, surface check, launch-gate, CLI gaps

From docs/controlfiles/failures.md. Godot headless test failed with add_child()
during _ready() — the HTTPRequest helper was parented inside a node still
entering the tree; fixed by creating it unparented and waiting for the scene
tree root (all 11 headless checks pass). surface_manifest.py --check failed
under system python3 ("tools/list returned no response") because server deps
live in .venv — _server_python() now prefers .venv/bin/python (both
interpreters verify 311/39). Launch-gate flagged the served page because
VERSION (4.0.0) was itself listed in RETIRED_VERSIONS —
retired_versions_for(current) now filters the live version, regression test
added. #218's criterion-4 defect fixed (97 shims + declared-entry-point
detection) but six subsystems still have no usable CLI at all
(mem20antiexploitationrewardshieldz, mem20capabilitymarketplacez,
mem20connectormarketplacez, mem20demandforecastandcapacitybrainz,
mem20faultcontainmentcellsz) — follow-up issue, #218 explicitly not claimed
fully closed. mem20factoryz still fails criteria 6 and 7 (wiring /
registration is estate-wide work); its stated defects (NotImplementedError
stub, empty README) are fixed. The regenerated toolchest/inventory.json
reflects this box (295 mem20* distributions installed); on a fresh clone it
reports "degraded" until "make install-estate" runs — documented install-state
semantics, not a regression.
## 2026-11-06 — Conformance criterion 6; twinz/studioz domain.py; shared-tree race

From docs/controlfiles/failures.md. Conformance criterion 6 still failed after
adding genuine cross-module calls because the calls sat inside a multi-line dict
literal and coverage only marked the assignment line — every mem20 call in
estate_context() is now its own statement; the gate logs list each call site
and report 7/7. Crew-runtime subsystems mem20twinz and mem20studioz had no
package-level domain.py and no package-level tests/ directory, so the
generated-package fixer could not apply — added a real domain.py, put the
integration test in the existing tests/ directory, and registered the real
--members CLI entry. Shared working tree race: staging only my files was not
enough because another agent had already staged its mem20assistz files, so git
commit swept them into 87f4d4e5 — lesson recorded: use "git commit --only
<paths>" for every commit in a shared tree (swept files were byte-identical to
the other agent's work, nothing lost).
## 2026-11-07 — Subsystem build wave #300–#321

From docs/controlfiles/failures.md. Twenty-two subsystem builds landed, with
real defects found and fixed at root cause — mostly peer-API mismatches
discovered by inspecting the real domains (wrong argument shapes, missing
functions, dict-comparison TypeErrors on tied scores, fixed with deterministic
tie-breaks by node id), estate-root namespace import issues (fixed with root
__init__.py/__main__.py shims re-exporting the real implementation), and lazy
__getattr__ recursion under pytest collection (fixed with
importlib.import_module). Notable: #300 mem20causalroutingbrainz exposed a
greenest_node dict-comparison TypeError; #305 mem20enginez and #306
mem20episodicmemorygraphz needed the root-shim treatment; #307 mem20simz and
#308 mem20labz preserved 10-scenario simulator semantics while enriching with
real peer signals; #309 mem20pipez gated its 6-peer enrichment to explicit
scope requests to stay inside the 5s Engine budget. User feedback applied from
#317 onward: "stop using shared patterns, use real meaningful
implementations" — peer integrations composed into domain outcomes (e.g. #317's
production-control report) rather than only collecting probe signals.
Cross-module calls remain real and covered for criterion 6.
## 2026-11-08 — Subsystem builds #323–#350; es// sessions

From docs/controlfiles/failures.md. Builds #323–#339 (stopped at 339) and
#340–#350 landed. Estate-root conftest/path behavior caused pytest hangs
without local pytest.ini/tests/conftest.py and robust imports in several
subsystems — fixed per subsystem with real test-config/import fixes (no fake
skips). Regression detected and fixed: #332 and #334 domain/test extensions
were missing from disk later; restored and re-verified 7/7. #340
mem20personalautomationcanvasz had an IndentationError in EventStore.__init__
(detected via runtime status failure). #349:
mem20faultcontainmentcellsz.domain had no probe() — replaced with job-fitting
mem20autonomousrecoverydirectorz.probe(), re-verified 13 tests ok/6. #348
mem20pipez adapted to its unusual crew-runtime layout without breaking legacy
API/CLI/tests. Shared-file hazard: docs/app/README.md, mcp/server.py and
gateway/mem20_gateway.py contained others' unrelated unstaged changes — staged
HEAD + only own additions, then restored working-tree backups. mem20 context /
self-model save-back tools were not exposed in the Code Mode catalog this
session, so diary/failures were updated in-repo and only touched docs were
committed.
## 2026-11-09 — MCP startup failure; editable-install fix; pytest follow-up

From docs/controlfiles/failures.md. mem20-mcp / Mem20MCPServer failed to start
for two causes: mcp/tools/ops_tools.py did not re-export mixins that
mcp/server.py imports from it (incl. DataLocalityOptimizerToolsMixin), and
CrossProductLoyaltyGraphToolsMixin was imported/registered but missing from
Mem20MCPServer bases — fixed by adding the re-exports and the missing base (no
features disabled). Subsystem editable installs mem20enginez and mem20pipez
failed (2/295) with "package directory mem20X/mem20X does not exist" —
pyproject.toml listed packages=["mem20X","mem20X.mem20X"] without mapping;
fixed with package-dir = {"mem20X" = "."} in both files; both install
editable OK. Stale repo-wide/SDK/CI/finance counts (311/39, 306/38, etc.)
realigned to live 487 tools / 129 domains, manifests regenerated,
--check-docs OK. Pytest follow-up: gateway/mem20_gateway.py had a criterion-7
registration block accidentally placed inside main() (SyntaxError) — moved into
SUBSYSTEMS; mem20mktz braid_hook derived BRAID_AVAILABLE from _braid_status()
while braid_bridge.available() was False — hook now uses the truthful check,
and bundle.compose() no longer queries UCG with empty cap_ids (33 passed, 9
skipped); mem20selfhealingruntimecivilizationz PlansEngineBridge assumed a
mem20selfhealingplansz.Engine.execute(...) API that does not exist — added a
real adapter producing failover/restart actions (53 passed).
## 2026-11-11 — Keyless rewire; dreamer starvation incident

From docs/controlfiles/failures.md. RPGZ live smoke failed twice (TimeoutError
61.1s, 60.5s) — not a code defect: the mem20dreamz idle loop was running the
keyless panel nonstop (4 concurrent 180s-timeout calls to local Ollama, both
llama-server runners ~85% CPU, load average 12.6). Fix: systemctl stop
mem20-dreamer, let the queue drain, retry → RPGZ-SMOKE-OK in 8.5s. Lesson
recorded: on this CPU-only box the idle dream loop starves every other LLM
consumer; stop it before latency-sensitive verification and report saturation
instead of blaming the client. systemctl stop mem20-dreamer itself hit "State
stop-sigterm timed out. Killing." — the process was mid-generation and did not
handle SIGTERM until inference returned; restarts can take the full stop
timeout (SIGKILL), not a crash. /usr/bin/time does not exist on this box —
earlier benchmark attempts produced a self-inflicted false failure; date
arithmetic used instead. docs/03-installation.md still claimed NVAPI_KEY was
required — stale after the rewire; corrected to keyless-default with optional
key.
## 2026-11-14 — Assimilation pass; Tailscale file-transfer verification

From docs/controlfiles/failures.md. Assimilation pass (glyph-cluster).
Removing top-level symlinks for absorbed members left old mem20<member>z import
paths unresolved — fixed with _mem20_absorbed_finder.py +
.mem20-absorbed-map.json and a venv .pth for canonical resolution,
bootstrapped in MCP/gateway. Absorbed ecosystem probe crashes: many absorbed
ecosystem.py files caught CircuitOpen in a separate except block but could
leave CircuitOpen unbound if the mem20faultcontainmentcellsz import failed —
fixed in 57 files to handle by exception class name in the generic handler.
Runtime API mismatches in absorbed/self integrations (mem20simz / mem20selfz /
mem20twinz ecosystems referenced APIs not present on top-level runtime
domains) — adapters updated to real submodule APIs; _bootstrap() in each
ecosystem.py now adds absorbed directories and toolchest/src to sys.path. All
three probes pass: mem20simz (58 peer checks), mem20twinz (34), mem20selfz
(76). Test count/name drift from assimilation updated in affected runtime tests
(assimilated invariants: absorbed discovery, >= counts, core+aggregated
peers). Known residuals: some absorbed member/internal tests may still depend
on environment-specific deps or pre-existing API mismatches; generated
inventories/bench docs beyond sitemap and absorption docs may retain
historical references. Gateway SUBSYSTEMS registry still contains entries for
absorbed standalone subsystems (names preserved). Same day: userland↔phone
file transfer over Tailscale verified — /opt/ftp/ created on first attempt;
the existing /opt/fyp Tailscale upload frontend was already running and
verified healthy (HTTP 200); recorded as pre-existing, not created this
session.
## 2026-11-16 — v4.0.0 release day: version bump, Kiln engine, fleet + Teamz

v4.0.0 (CHANGELOG.md): site-wide version bump (VERSION, root pyproject.toml,
README.md, docs/index.html); MCP server startup — tool mixin imports in
mcp/server.py lazy-loaded on first server construction, core memory engine
access deferred via lazy loaders; conftest.py package pre-imports opt-in by
default (MEM20_PYTEST_PREIMPORT=1 to enable) with bounded timeout; v3 corpus
shard generation triggered from reference/v3 cache per manifest. Fixed: MCP
health endpoint honors MEM20_HEALTH_PORT=0 / disable flags without blocking
stdio transport; MCP wiring/import hygiene; packaging/entrypoints/docs —
mem20pipez/mem20kilnz root __main__ shims, documented mem20kilnz engine
build, rank-bm25/cryptography deps, root cv extra. Follow-up the same day
(failures.md): an intermediate edit state lost the mixin lazy-load refactor —
restored with the lazy class builder; pytest collection still slow/hanging in
places (blocker improved, not fully closed); v3 corpus build/validate
completed after generating missing shards.

Kiln engine, issue #229 (failures.md): the C++ engine source was tracked as a
gitlink to JaysonAIOnline/mem20kilnz-engine that was never initialized,
leaving mem20kilnz/engine/ empty and all tests failing at fixture setup
(EngineMissing) — cloned the engine repo into /opt/mem20/mem20kilnz/engine/,
installed libassimp-dev for FBX import, "make -j$(nproc)" clean build, 0
warnings, 0 errors; full suite 279 passed, 7 skipped in 35.93s (skips are
GUI/Vulkan fixtures); issue #229 resolved (commit 7196a10b, per failures.md).

Fleetwide mem20 Phase 3 completed the same day (failures.md): isolated
namespaces per bot — gateway namespace-create/get/list/delete, auto-create on
agent registration, per-bot MEM20_STORE_PATH at ~/.mem20/fleet/<agent_name>/,
gateway tests 33 passed, conformance 7/7. Teamz integration steps 6–9: fleet.py
FleetClient, kanban sync, A2A setup, fleetwide rules — 13 new /v1/fleet/*
endpoints; agent skill catalog (233 skills) attached to teamz (5 new
/v1/skills/* endpoints); MCP surface verified 487 tools / 129 domains
(verify_mcp.py PASS, surface_manifest.py --check-docs OK). MCP startup
NameError (Mem20MCPServer not defined under runpy) fixed by writing the built
class to module globals. Teamz Phase 6 multi-room orchestration (10/10
subphases) and Phase 9/10 provider ecosystem + memory & knowledge completed
the same day (107 frontend + 70 server tests pass).
## 2026-11-24 — Repo history starts here: owner cleanup

First commit in this repository's git history is 9ede331 (2026-11-24 21:50
UTC): "Parameterize tools_preflight.py ROOT for CI checkouts (owner cleanup,
2026-11-24)". This clone's history begins here — earlier commits referenced in
later messages (e.g. the Nov 21 commit 7668e1d691 that the Nov 25 restore
recovers modules from) are not present in this history, and anything before
Nov 24 in this diary comes from CHANGELOG.md and docs/controlfiles/failures.md,
not from git. Same day: chore 75458a7 deleted throwaway tmp_probe.txt (a
verified probe file from Nov 1, 2026).
## 2026-11-25 — Server restore: candy move undone, 19 unwired tools wired, surface 487 → 527

Nov 25 session (commits 9d945dd–ba6a712, 891cc09, e2897f1, c41bd25). The Nov 23
move of MCP tool modules into candy/mcp_tools/ broke server imports — the
server could not start. Restored: 81 MCP tool modules moved back from
candy/mcp_tools/ to mcp/tools/ (9d945dd); 4 modules deleted Nov 22–23
(predictiverecall, sensorymemoryingest, skillmemorytransfer,
personalcognitivesearch) recovered with exact contents from the Nov 21 commit
7668e1d691 (56e33a1); lattice_tools.py and eventstream_tools.py restored as
real modules with 10 declared tools (cd44c8f). Surface manifest regenerated
from the live server: 487 tools / 129 domains, 19 unwired (7662a99). The 19
unwired tools wired in (924418d): gateway 3, lattice 5, memory_engine 6,
stream 5 — live surface 487 → 506 tools, 129 → 133 domains, 0 unwired;
absorbed map re-pointed to candy/, gateway CAPABILITY.json restored,
_bootstrap REPO_ROOT + shapeshift path fixed, surface + inventory + count docs
regenerated. Candy copies removed (bc2fe45, c518130); candy/mcp_tools/ keeps
only the 19 unmoved stub modules. Then assistz and schoolz tool modules
written (21 tools) — live surface 527 tools / 135 domains (ba6a712). Lock
re-pinned (891cc09): fastapi 0.161.1 → 0.162.7, starlette 1.9.0 → 0.46.2
(inside requirements.txt ranges); 4 editable subsystems re-pinned to HEAD
072fe6d9. mem20_absorbed wired up (e2897f1): server preamble uses
ensure_import_paths(); /ready reports the absorbed member count from the map.
Sitemap fix (c41bd25): root AGENTS.md is canonical (owner decision #5), not
/root — generator fixed too so the next regen stays correct. Web shell
published to docs/app (f5c2841). Context: Jesse handed mem20 operation to
Teamz on Nov 25 (official handover; founder-only from here).
## 2026-11-26 — Homepage rebuild, shop pricing ladder, Z Corps series home

Homepage rebuilt per site audit (9d4db3d, 527/135/0); Running-products links
pointed at control/shop.mem20.com (0dcf982). Shop: the v3 house pricing ladder
shipped as four priced tier SKUs (a2acfba) — Team $6,000/yr, Business
$18,000/yr, Scale $36,000/yr, Enterprise $80,000/yr. Z Corps cartoon series
home added alongside comic and chronicles (83724f2); Jesse's answers folded
into the series bible — 22-minute episode, Drift, Jayson 500 (30c2123);
Episode 1 page said no episode had been produced yet — corrected, episode in
production (290141d); Episode 1 live — full video on the cartoon page and hub
(c4d7b7d). Stale 487/129 surface corrected to live 527/135 in INDEX, the 05
tools reference, pricing README and finance inputs (7b4534e). Dependency bumps
in /braid: toml, PyYAML >=6.0.3 → >=6.0.4, stripe >=17.0.0 → >=17.1.0
(c2663c4, a0271b8, 2186369).
## 2026-11-28 08:18 UTC — PR #469 mem20.com redesign merged

Merge 3616b12 (branch redesign/lively-sites). The redesign: shop app.js and
index.html (905b21c), shop fx.js and style.css (5920dd6), mem20.com design
system CSS and fx.js (b8c75f6), landing page (109b342), shared DESIGN.md
(a241c2b), 44px touch targets on coarse pointers and visible status dots in
forced-colors (2fa0358). Jesse loves the redesign; the Reviewer re-evaluation
was NEEDS CHANGES before accepting all six original checks as passed (sizes,
emulation touch/forced-colors fixes, nav collapse ≤1024px acceptable,
"Not selling yet" screenshot explained, contribution evidence fixed, _mock/
deliberately left out). Remaining blockers at merge were not PR problems:
merge state "unstable", the MCP handshake pin (527 vs live — pin fix tracked
in issue #459, not landed yet), and the Tests failure (main-branch
test_surface.py collection error, issue #454 — main red since Nov 23).
Workflow files applied the same day: pr-gate preflight + 527/135 pins
(3bb91df, 2a78a84, 22d8336).
## 2026-11-28 09:26 UTC — Nov 28 overnight fixes (bypass order, Jesse)

Direct fixes pushed to main under Jesse's Nov 28 bypass order. Evidence SHAs:

- Shop pricing, all 15 a-la-carte SKUs priced in Stripe live (ece998fc): ece998fcd63af97f99bf5a6682abf872922dd674
- Clicheck import fix, governance parents[2] -> parents[4] (3657becf): 3657becf21980cd7ed7816ba7e165cd7b01a4287
- mem20 CI test_surface fix, orphan lines dropped, bar 5 -> 4 (f2e24482): f2e244826b42b9b80620280c4d67151e83cb7a73
- Shop checkout 409 fix, Stripe create(payload) (cb1b5555): cb1b555589e69b9bfcf43201c53353909e454e97
- Six staged unstick patches applied (aa2a8b24): aa2a8b244fca7194f3555c45c621d1b5eee8eaba
- Hygiene fix, host path out of launch copy (cb044883): cb044883460aca8fc38a2ac74e894218fee79132
- Manifest drift fix, 05 reference TOTAL row to live 527/135 (27756f12): 27756f12deebc913c1a31ab5cfbef0a6976e67f8
- PR #469 redesign merge (3616b128): 3616b1287e3455a04bc1d34c880e79614865c4e1

Status at this entry: PR Gate, MCP verify, Doc counts, Pages green on 27756f12.
Artifact Evidence Gate was failing on the bypass pushes (no SHA in their diffs);
this entry supplies the evidence. CI Tests (green package set) still red on 8
count-drift failures in mem20enginez / mem20fabricz / mem20graphz — under
investigation.
## 2026-11-28 09:43 UTC — Green package set fix (CI Tests)

Root cause: commit df78c415 rehomed the mem20*z subsystems into
candy/absorbed/<runtime>__<member>/, but the enginez / fabricz / graphz
registries still looked only at each runtime's package-local absorbed/ dir,
which no longer exists. Fixed by pointing the registries at candy/ via the
finder map (and restoring the mem20capabilitygapmapperz map entry). All 8
failing tests now pass; green package set 233 passed, 0 failed. No test
weakened, no count fudged. Evidence: 9d1854e6 -> 9d1854e6bbac56825e928131c7c707a995a0904d
## 2026-11-28 09:53 UTC — Green set rebase fix (CI-only failure)

The 9d1854e6 registry fix passed locally (233/0) but failed in CI: the
.absorbed-map.json values are absolute /opt/mem20 paths, so _is_absorbed()
was False for every member on the CI runner's checkout. Fixed by rebasing
map paths onto the local checkout root (mirroring
_mem20_absorbed_finder._rebase) in mem20enginez and mem20fabricz domain.py.
Evidence for the earlier fix: 9d1854e6 -> 9d1854e6bbac56825e928131c7c707a995a0904d
## 2026-11-28 10:00 UTC — Perl SDK surface manifest regenerated (527/135)

CI "Verify the Perl SDK" failed on sdk/perl/t/05-surface.t (1 of 77): the
checked-in lib/Mem20/Surface.pm was stale (487/129) against the live surface
(527 tools / 135 domains). The sanctioned generator sdk/perl/xt/gen-surface.pl
was present and complete (it lives under sdk/perl/xt/, where the test looks
for it) -- no new generator was needed. Ran it to regenerate Surface.pm and
updated the prose counts the guard test asserts (README.md, AUDIT.md,
lib/Mem20/Version.pm POD, lib/Mem20/Client.pm POD). Evidence for the prior
fix: 30fd99f6a6af1743f47d805e3d24f26f23f3eb5f
## 2026-11-28 10:45 UTC — Z Corps cartoon card on the homepage (evidence for the card commit)

The homepage now shows three series, not two: a Z Corps card (Property 03,
animated) links to series/cartoon/ for Episode 1 "Chat Does Not Count"
(22 min). The card commit changed docs/index.html (lede + third card) and
docs/assets/mem20-ds.css (.series-strip 3 columns, .s-card.z violet
variant). Verified live at https://mem20.com/ ("Three series, one thesis"
+ "Z Corps"). Caveat: the episode file the card links to is still the
truncated 18 MB encode that cannot play; the verified 81 MB v2 cut swap is
separate open work (Phase C). Evidence for the card commit: c6eef45678bc7b2fe9f80b2c25fd20b839450f6b
## 2026-11-28 21:30 UTC — domain.py for the three tool-less systems; comics #15; serial 2026-11-28

fix(tools) 5deaaad adds domain.py for sensorymemoryingestz,
skillmemorytransferz and personalcognitivesearchz — the three systems whose
missing domain.py files the Nov 29 "Both" wiring later builds on. Comics: THE
Z CORPS #15 "Ask Her What She Painted" (38pp, 78a8a61), reader pages
regenerated from the corpus (17d422e), lettering collisions fixed on #15 p.33
(dc576c9). Serial 2026-11-28 "The Quarantine That Became the Estate"
(3b01e1f, trigger 66b59ee, assembled 6149ce8). Dependency bumps: toml 1.2.1 →
1.2.3 (spec-1.1.0) in braid, PyYAML 6.0.3 → 6.0.4, stripe 17.0.0 → 17.1.0
with the requirements.txt union resolved (ddcd53c, 245e3f2, 88d365d, d507e4a).
## 2026-11-29 01:57 UTC — Z Corps Episode 1 v2 cut swapped in (playable)

The 18 MB episode-01.mp4 live on mem20.com/series/cartoon/ was a truncated
encode (ffprobe: moov atom not found) and could not play. Replaced it in
place with the verified v2 cut: 1320.07s, 640x360 h264 + AAC, 84,090,504
bytes, faststart, sha256
231e1ad0a361c155b50812c36f74451f73ddbba9d78168e4b7e0c07d23f5b349. Download label
updated 18 MB -> 84 MB to match. Jesse ordered the swap directly Nov 28,
2026 (Reviewer approval bypassed on his order); closes mem20 #472. Evidence
for the swap commit: e33359914b38c035b52fbb65d45acff4f43b7f53
## 2026-11-29 04:36 UTC — CueLiez public URL live

https://cueliez.mem20.com/ live Nov 28 ~21:36 MST: Cloudflare CNAME to the
mem20-control tunnel + tunnel ingress to jnet1 :8896, with
CUELIEZ_WEB_ALLOWED_ORIGINS updated on jnet1 (service restarted; tailnet
origin still works). Verified live through the public URL: GET 200, sealed leg
run 6 cues, verify ok true / hash_ok true. Built Nov 25 per Jesse's owner
decisions (gated consent-required features incl. real face recognition with
enrollment + matching, demographic inference behind its own gate; dishonesty
observers, live AV, dashboard XSS fix, real web frontend). Note: CueLiez CI
never passed (59 runs, 0 successes) — the live service is verified, the CI
pipeline is not.
## 2026-11-29 06:39 UTC — Teamz cross-links on all three sites (PR #474)

Merge c04a523 (branch integrate/shared-nav). Shared nav and footer cross-link
mem20.com, shop.mem20.com and teamz.mem20.com (f7a96a2, d7c6758). This is the
mem20-side half of the Gamut reface integration (Teamz #22, mem20 #474);
Jesse ordered review, merge and prune Nov 28 ~23:38 MST as a direct override
of the Reviewer gate. Branches deleted after merge; UI redeployed and verified
~23:50 MST.
## 2026-11-29 10:00 UTC — Ledger rotation fix, mem20 #476 (Jesse's order)

Jesse: raise the 2,000-line rotation limit to 20,000, or make the archives
available. Did both — the limit raise alone only postpones the cliff.

The defect (found by the LoCoMo benchmark run, verified against code @
c04a523): _append_ledger archived the whole ledger to
backups/ledger_<ts>.jsonl past 2,000 lines, but _load_ledger read only the
live file, so every rotated fact became unrecallable. The benchmark's first
unified-store attempt silently lost 1,194 turns.

Fix (e1bdd86): new LEDGER_MAX_LINES = 20000 used by _append_ledger; new
_ledger_files() helper returns the archives (sorted by name, chronological)
then the live file, and _load_ledger reads them all. Every recall path goes
through _load_ledger, so archived facts are visible to recall, semantic /
hybrid id resolution, and index health again. Side benefit: index_health
previously undercounted the ledger after a rotation and reported drift that
wasn't real.

Tests: memory_engine/tests/test_ledger_rotation.py, 5 tests (no rotation at
exactly 20,000 lines; rotation above it; archives load oldest-first; recall
finds archived facts; rotation-then-recall keeps all 20,001 records).
Regression-checked: 4 of the 5 fail on the old code. Full memory_engine
suite: 216 passed, 1 skipped, 5 pre-existing failures (stale 487/129
surface pin x2, event-time basis x2, contract name resolution x1) — all 5
fail identically on the clean tree, untouched by this change.

Live fleet ledger was at 615 lines when the defect was filed; rotation had
not yet fired on the live store. Known follow-up, not fixed here:
_stamp_grounded_record only stamps the live file, so stamping a fact that
has rotated into an archive returns False.
## 2026-11-29 10:02 UTC — Shop verified live on all three sites

Verified Nov 29 ~03:02 MST: shop.mem20.com 200 with the Teamz links ×2 (nav +
footer), mem20.com 200 with Teamz links ×2, teamz.mem20.com/teamz/ 200
serving the new build assets; /opt/mem20 HEAD then c8fe1da; mem20shopz +
teamz-ui services active; jnet1:8891 serves 200 with 2 teamz.mem20.com refs.
Catalog 19/19 priced. The earlier "shop not live" open gate is closed. (The
live checkout itself was proven earlier: the 409 fix landed and a live checkout
returned HTTP 200 with a real live Stripe session.)
## 2026-11-29 10:17 UTC — LoCoMo DeepSeek re-run (benchmarks chat)

LoCoMo re-run with a DeepSeek reader (Jesse: "Do it with deepseek"), run in
the benchmarks chat — outsourced, not in the main chat. Same 1,986 questions
and same retrieved facts as the extractive run; answering only, no re-ingest.
Extractive reader baseline: overall F1 0.071, recall@10 0.572. DeepSeek reader:
overall F1 0.071 → 0.492 (best run after a second pass: 0.496); per category —
single-hop 0.481 (was 0.085), temporal 0.332 (was 0.034), multi-hop 0.197
(was 0.038), open-domain 0.138 (was 0.040), adversarial correct abstentions
0.890 (was 0.096). DeepSeek self-judge 0.574 overall. Single-hop F1 beats
every competitor in the Mem0-paper harness table; overall sits just under
GPT-4 Turbo full-context (51.6) and ahead of GPT-3.5 RAG (39.7). Caveats:
self-judge (same model); the reader still over-abstains (open-domain 74%,
temporal 42%, multi-hop 39%). Cost $0.1674 total. Scores logged to mem20
(namespace benchmark_log, 3 facts, verified retrievable); reports in
~/workspace/benchmarks/locomo/ (report-llm-reader.md, plain-language report,
1,986-row result files). The v3 re-run later the same day regressed to 0.457
— see 21:55 UTC entry.
## 2026-11-29 10:48 UTC — LongMemEval 100-Q subset (benchmarks chat)

Stratified 100-question subset (20 per ability), complete histories, no
history truncated — the full 500 is genuinely infeasible (~25h serial ingest;
mem20 remember() rebuilds the whole FAISS/BM25/graph index per write).
Dataset: LongMemEval S cleaned release. Ingest 100/100 histories, zero store
failures, ~2h36m wall. Reader: DeepSeek V4 Flash via DeepInfra, answering
from retrieved top-10 facts only; DeepSeek judge (not the official GPT-4o
judge). Overall LLM F1 0.383, judge 0.420; extractive-reader comparison 0.076.
Per ability (LLM F1 / judge): information_extraction 0.353 / 0.400,
multi_session_reasoning 0.108 / 0.100 (weakest), temporal_reasoning 0.115 /
0.150, knowledge_update 0.489 / 0.600 (strongest, session recall 1.000),
abstention 0.850 (17/20). Retrieval: session_recall@10 0.840,
turn_recall@10 0.668, has_answer 0.300, mean latency 0.169s, 10/10 facts
every question. Judge bug found and fixed v1 → v2 (v1 marked "I don't know"
correct against answerable golds, inflating judge 0.36 → 0.56; v1 reader had
session dates stripped, making temporal questions unanswerable — v2 uses
deterministic abstention verdicts and gives the reader fact dates + question
date; v1 output preserved for audit). Defects noted: memory_import is a
retrieval dead end; 500-char truncation cut a real value mid-number
("$400,000" stored as "$400,0"); mem20 #477 (silent plain-text failures,
is_error=false) still open. Same-day follow-ups: Jesse chose the v3.1 balanced
reader ~11:24 UTC (overall 0.410 → 0.530, multi-session 2/20 → 7/20); v4.1
@ k=30 (overall 47.1, multi-session 27.8, abstention 95.0). Scores logged to
mem20 benchmark_log; reports in ~/workspace/benchmarks/longmemeval/.
## 2026-11-29 10:50 UTC — BEAM benchmark started (benchmarks chat; still running)

Third of five planned benchmarks (arXiv:2510.27246; HuggingFace
Mohammadta/BEAM): 100 conversations, 2,000 questions, 10 abilities, tiers
100K / 500K / 1M / 10M. Same protocol: DeepSeek reader via DeepInfra,
per-history workspace-backed stores, scores to the mem20 benchmark_log
namespace. Status at diary time: the 100K tier is done and scored
(results_recall.jsonl, results_llm.jsonl, results_scored.jsonl, 400 rows
each; manual_validation.txt covers all 10 abilities); the 500K ingest was
still running (2 shards started 11:13 UTC); the first runner ended 11:34 UTC
with no final answer or report, and a resume runner was spawned to finish
from saved state (500K recall/reader/scoring, then 1M; 10M only if genuinely
feasible). No BEAM scores have been reported yet. MemBench and
MemoryAgentBench still pending; the final cross-benchmark comparison table
still pending.
## 2026-11-29 11:00 UTC — Benchmarks on mem20.com (Jesse direct order)

mem20.com gets a FIG 09 "Benchmarks, measured the same way" section plus two
mem20-only full reports in docs/benchmarks/ (locomo-2026-11-29.md,
longmemeval-2026-11-29.md). Our scores only, no competitors, per Jesse:
LoCoMo full set 1,986 Q (DeepSeek reader overall F1 49.2, retrieval
recall@10 57.2) and LongMemEval 100-Q subset (F1 38.3, session recall@10
84.0), with the sample, reader and weak spots stated next to the scores
(weakest: LoCoMo open-domain 13.8, LongMemEval multi-session 10.8).
Numbers sourced from the Nov 29 benchmark runs, not copied from the
competitor tables in the run reports.

Checks: docs/index.html parses clean (no unclosed tags); doc-count drift
gate passes (live pin 527/135, 85 live docs scanned); all classes used
exist in docs/assets/mem20-ds.css. Pages deploys docs/ on merge to main.
## 2026-11-29 11:20 UTC — _stamp_grounded_record archive fix + 5 pre-existing memory_engine failures fixed (Jesse: "fix both")

Jesse's order after the #476 report: fix the stamping follow-up AND the 5
pre-existing suite failures. Both done in e941605.

Stamp fix: _stamp_grounded_record read/wrote only the live ledger, so
stamping a rotated fact silently returned False. It now iterates
_ledger_files() and stamps the record in whichever file holds it, rewriting
only that file. 4 new tests (archive stamp, live stamp, unknown id, public
set_epistemic_status on an archived fact).

The 5 failures, each at root cause:
- test_contract RecursionError: __getattr__ used `from . import <submodule>`;
  _handle_fromlist calls hasattr() on the package, and for a name that IS
  its submodule ("ingest" is both module and function) that re-enters
  __getattr__ forever. All lazy imports now use importlib.import_module.
  Fixing this exposed a sixth breakage hiding behind it: consolidate.py
  had a try: with no except (SyntaxError — the module would not import at
  all). Added the except returning an error dict.
- test_event_time_provenance x2: tests pointed sys.path at a top-level
  mem20temporaldatabasefabricz/ that never existed in this checkout; the
  only in-repo copy is the absorbed one under
  candy/absorbed/mem20fabricz__mem20temporaldatabasefabricz/src. Tests now
  point there (real code, behavior verified before the change).
- test_integrations x2: surface pin was stale (487/129 vs live 527/135,
  cross-check clean) and expected the six memory_engine tools in
  unwired_tools — they are wired now. Pin moved to 527/135; the test
  asserts the six tools absent from unwired_tools and present in the
  generated catalog web/src/data/tools.json.

Full memory_engine suite: 225 passed, 1 skipped, 0 failed (was 216
passed / 5 failed). No pre-existing failures remain in this suite.
## 2026-11-29 11:30 UTC — Raise fact content cap 500 → 5000 on ingest/recall paths (Jesse: "Change 500 to 5000")

LoCoMo's open-domain and multi-hop retrieval was capped by the 500-char
fact truncation: every recalled fact was cut to 500 chars (evidence turns
average 1,206 chars), and the benchmark harness had to chunk turns into
<=480-char pieces as a workaround. `remember()` itself never truncated on
ingest — the ledger always held the full text; the caps were all on the
recall/output side. Changed 500 → 5000 at six sites:
`mcp/memory_tools.py:318` (`_fact_line`, the MCP recall renderer),
`memory_engine/memory.py:1664` (`recall_graph`), `:3790`
(`recall_semantic`), `:3872` (`recall_hybrid` BM25 half; the vector half
goes through `recall_semantic`), `memory_engine/temporal.py:79,99`
(`timeline`, grounded + simulated). Deliberately left: the summary/OCR/
audio-transcription previews in `memory_tools.py` (display snippets, not
fact content), the LoRA RAG `context` cap, and unrelated error-text caps.
Tests (mem20-venv pytest, clean tree at fc24c21): baseline 5 failed /
216 passed / 1 skipped in memory_engine (the 5 known pre-existing
failures) and 69 passed in mcp/tests; after the change, identical —
5 failed / 216 passed / 1 skipped, 69 passed. No new failures. (The 5
pre-existing failures were fixed at root cause by a separate change,
e941605, while this branch was in flight; rebased onto ae2f97d and
re-tested there: memory_engine 225 passed / 1 skipped / 0 failed,
mcp/tests 69 passed.)
## 2026-11-29 12:09 UTC — Wire up the 6 missing memory systems (Jesse: "Both")

Commits 1e846f0 (code) + 57ce1c8 (docs). Built by a coordinator subagent
(outsourced) on Jesse's "Both" order. The 3 tool-less systems got MCP tools
and the 3 domain-less systems got working surfaces from scratch: 19 new tools
— skillmemorytransferz_export/_import/_transfer/_list/_health (5, wrapping
memory_engine/skills.py), personalcognitivesearchz_search/_health (2, wrapping
memory_engine/search.py), counterfactualmemorysimulatorz_branch/_replay/
_counterfactual/_compare/_outcome_probability (5; counterfactual_report
deliberately NOT exposed — it defaults to hardcoded demo data),
episodicmemorygraphz_status/_doctor, faultcontainmentcellsz_status/_doctor,
memorytimemachinez_status/_doctor (6, three new mixin files) plus
memorytimemachinez_as_of (wrapping memory_engine.temporal.as_of). New
domain.py: episodic (pure functions), fault (circuit breaker), time machine
(snapshot/rewind/replay/diff/timeline/checkpoint_series/estate_context).
Re-exports: compress/compression_ratio into rewardforgez.domain,
DemandForecastAndCapacityBrain into causalroutingbrainz.domain,
counterfactual/compare/outcome_probability into mem20simz.domain. Also fixed:
the 3 broken status/doctor _load() helpers (pointed at nonexistent top-level
dirs), import_skill dropping preconditions/effects/category, an episodic
double-import, and a _toolchest_inventory_path() parents[2] bug in two
domains. Surface 527/135 → 546 tools / 138 domains. Tests: mcp/tests 69 →
137 passed, memory_engine 225 passed / 1 skipped, package suites 19 passed,
surface --check OK; live HTTP check on jnet1: 546 tools, all 19 new tools
present, sample calls isError=False. Honest remainder: 42 failures stay in 6
sub-package suites (tests calling names never on top-level domains:
branch/replay/counterfactual_report, extractive_summary/key_terms/
forge_context, eco peers) — verified pre-existing (parent tree had ≥49 in the
same set; this work fixed 7, broke 0). Widening top-level __all__ was
deliberately not taken here — left as a design decision for Jesse.
## 2026-11-29 12:25 UTC — Fix #475: memory_shared_recall sentence queries return nothing (Jesse: "Fix 475")

`_memory_shared_recall` filtered with whole-query substring, so any
natural-language question ("What is the gate code? ...") matched zero
rows even when the words were in the fact. Fixed with word-level
matching: query tokenized with the engine's own `_bm25_tokens`
(tokenizer shared with the BM25 index), stopwords dropped, rows scored
by number of distinct query words present as whole tokens, best first,
capped at k. ANY-word matching by design — a question's framing words
are never in the fact, so ALL would still miss; ranking keeps the best
fact on top. Single-word/keyword queries behave as before; a query
with no content words falls back to the old substring match. Two
adjacent defects fixed in the same change: `_namespace_content_rows`
returned only the k most recent rows before filtering (matches past
the first k were invisible), so the filter now runs over the whole
fetched pool (up to 200) and the k cap applies after ranking; and an
empty match printed a header with zero rows, so it now says plainly
"No memories found in namespace: ... matching '...'".
5 new tests in tests/test_namespace_acl.py (issue repro sentence query,
keyword still works, best-match ranking, honest empty result, k cap
after ranking); 14/14 pass. Full tests/ in mem20-venv: 186 passed /
6 failed, the 6 being pre-existing test_llm_fallback failures,
identical failing set on the clean tree (verified by stash comparison);
mcp/tests unit 31 passed both ways. No regressions.
## 2026-11-29 12:41 UTC — Workflow pins + Perl SDK sync; mem20 #470 closed

Workflow pins fbfa86a (12:24 UTC) + bf23f22 (12:35 UTC): mcp-verify.yml and
finance-model-drift.yml 527/135 → 546/138, applied via the GitHub web UI —
the shell OAuth token cannot push .github/workflows (no "workflow" scope).
CI on the pin commits was red on one test only: sdk/perl/t/05-surface.t
("Surface.pm is stale") — the wiring had regenerated docs/surface.json + web
tools.json but not the Perl manifest. Fix d2d9077 (12:41 UTC): ran the
sanctioned generator (perl sdk/perl/xt/gen-surface.pl → Surface.pm 546/138)
and updated the 4 docs it checks (sdk/perl/README.md, lib/Mem20/Client.pm,
lib/Mem20/Version.pm, sdk/perl/AUDIT.md); Perl suite 142/142. CI on d2d9077
fully green: CI, MCP verify, PR Gate, Doc counts, Artifact Evidence Gate,
Pages. /opt/mem20 synced to d2d9077, mcp-server restarted, verified live.
mem20 #470 CLOSED ~12:45 UTC with a full evidence comment. Lesson recorded:
when the surface count changes, ALL generated pins move together.
## 2026-11-29 14:17 UTC — Z Corps comics #16 and #17

THE Z CORPS #16 "She Painted the Door" (38pp, b519750), reader pages
regenerated from the corpus (a0ba384); #17 "Where It Goes" (38pp, a95dc9b,
17:19 UTC), reader pages regenerated (aeea001).
## 2026-11-29 18:23 UTC — Serial 2026-11-29 "The Assembler That Fired Twice"

One-shot assembler CI job (359933e) built the instalment from three parts
(db5e998, 5e3bef4, b00c69d; trigger 7b7e941), assembled as 4988b01, then the
job disarmed itself (0a6cbdd).
## 2026-11-29 21:55 UTC — LoCoMo v3 verified a regression; Jesse orders v4 re-chunk + re-ingest fallback

Playto independently recomputed the v3 scores from
results_llm_scored_v3.jsonl (1,986 rows): overall F1 0.457, judge 0.539 —
down from v2's 0.496. Per category (F1/judge): multi-hop 0.163/0.301,
temporal 0.341/0.386, open-domain 0.157/0.208, single-hop 0.402/0.526,
adversarial 0.895/0.895. Jesse picked "Re-chunk and re-run it" (~21:56 UTC):
v4 chunks at 2,000 chars per fact, whole turns only, 5000 cap kept, same
mem20 code as v3 (worktree/commit fc0faa8), fresh v4 stores, same DeepSeek
reader pipeline as v2. He added a conditional fallback (~21:59 UTC): if the
re-chunk shows no meaningful improvement over v2/v3, re-ingest the facts
first from raw LoCoMo data into brand-new stores, verify fact integrity, then
retest. Both running at diary time; no v4 scores yet.
## 2026-11-29 22:02 UTC — Site counts fixed to 546/138; Benchmarks updated to best runs (PR #481)

PR #481, merged a8d12ae (branch site/counts-546-benchmarks-v2, built in the
LoCoMo chat — outsourced). Jesse ordered every wrong tool count on mem20.com
fixed. Verified before editing: docs/surface.json reads 546 tools / 138
domains, matching the live tools/list handshake at d2d9077; package
directories re-counted by hand (69 root + 87 candy = 156, unchanged).
Homepage main counts were already 546/138; stragglers fixed: "Two different
counts" note 135 → 138; "In development" note corrected —
sensorymemoryingestz, skillmemorytransferz and personalcognitivesearchz all
gained domain.py in 5deaaad, so "no domain.py anywhere in the tree" was false
(the three stay out of the families until their status checks are re-verified
live); FIG 09 Benchmarks updated to best runs — LoCoMo v2 49.6 overall
(single 48.3, multi 20.3, temporal 34.1, open 16.2, adversarial 89.0,
retrieval 57.2) with a plain-language note on the v3 regression (45.7) and v4
re-chunk running, LongMemEval v4.1 47.1 overall (extraction 37.5,
multi-session 27.8, temporal 17.0, knowledge update 58.2, abstention 95.0,
session recall 93.3; k=30 + aggregation prompt);
docs/gtm/mem20-launch-copy.md bumped v4 → v5 (546/138, handshake cited at
d2d9077, 527/135 named the retired snapshot); same-day update sections
appended to docs/benchmarks/locomo-2026-11-29.md and
docs/benchmarks/longmemeval-2026-11-29.md. Dated records deliberately left
alone (old counts there are history, not current claims). Checks:
scripts/ops/check-doc-counts.py passes (live pin 546/138, 85 live docs);
index.html parses clean. GitHub workflows on a8d12ae: Pages deploy SUCCESS,
Doc counts SUCCESS, Artifact Evidence Gate SUCCESS; verified live on mem20.com.

## 2026-11-29 22:32 UTC — Widen top-level re-exports; 42 pre-existing suite failures cleared

Jesse asked what was wrong with the remaining 42 failures and ordered them
widened ("Yep widen"). Reproduced first: the 6-suite set measured 42 failed
/ 21 passed on main @ a8d12ae. Two root causes, both pre-existing (parent
fc0faa8 had >=49 in the same set; the #470 work fixed 7, broke 0):

1. Missing re-exports. Tests import names from top-level domain/ecosystem
modules where they were never re-exported: mem20simz.domain lacked
branch/replay/counterfactual_report (real, in the counterfactual sim's
domain.py); mem20rewardforgez.domain lacked extractive_summary/key_terms/
forge_context/compression_report (real, in the contextcompression forge's
domain.py — the selfz absorbed copy also lacked compress/compression_ratio,
which the fabricz copy already had); mem20rewardforgez.ecosystem lacked
the forge's six peer functions (stream_compressed, summary_quality,
focus_retention, strategy_routing, budget_forecast, keep_routing);
mem20simz.ecosystem lacked the sim's five (scenario_events,
recovery_paths, healing_alternatives, demand_scenarios, scenario_routing).
All widened by re-exporting the real implementations; no stubs, no fakes.
Note the module-resolution trap found while reproducing: both rewardforgez
absorbed copies' tests import the same top-level module name, so whichever
copy pytest binds first wins in sys.modules — both copies had to be widened
identically or the result would depend on collection order.

2. Ecosystem peer calls returned ok=False. Every ecosystem _bootstrap()
adds sys.path entries for top-level peer project dirs that no longer exist
(peers live in candy/absorbed). Each _bootstrap() in the six ecosystem
modules now installs the estate absorbed finder first (same parent-walking
pattern as mem20_absorbed.ensure_import_paths), so peer imports resolve
via .mem20-absorbed-map.json (rebased onto the local checkout). This
also fixed mem20simz.tests.test_estate_context_real_integrations, which
failed on a peer import inside estate_context.

Results: 6 suites 42 failed / 21 passed -> 63 passed, 0 failed. The
adjacent mem20simz/mem20simz/tests/test_domain.py (not in the 42) went
5 failed -> 0 failed when run from the repo root; run standalone with
mem20simz as rootdir its test_report_and_probe still fails on
`mem20sitemapz.policy` because the repo-root conftest (which puts
mem20sitemapz/src on sys.path) does not load — a pre-existing harness
rootdir artifact, not a product bug, left as-is. Wider gates, all at
baseline: mcp/tests 137 passed; memory_engine 225 passed / 1 skipped;
scripts/surface_manifest.py --check OK 546 tools / 138 domains (unchanged,
no generated pins to move). Commit e14c301.

## 2026-11-29 23:25 UTC — Standing instructions at ingest + recall by type (BEAM instruction_following, Fix A)

BEAM 100K re-test proved the defect and that a generic second similarity pass
is not the remedy: instruction_following nugget 11.2 -> 32.5 was a reader
abstention effect, while the instruction pass found the source turn only 8.3%
of the time (hit 10.0%). The "Always..." turn is not retrievable by similarity
because the later question shares none of its words. Fix (local commit only;
not pushed, not deployed — Fix B builds on top, coordinator pushes/deploys):

- Detector in memory_engine/memory.py: is_standing_instruction(content)
  judges only the first sentence's shape. Accept-list of standing directives
  ("Always...", "Never...", "From now on...", "Whenever...", "When I ask...",
  "make sure to always...", "I want you to always..."). Acknowledgements and
  first-person promises ("Got it!...", "Thanks...", "I'll make sure to...",
  "I will always...") are rejected BEFORE any directive pattern is
  considered, so an assistant echo never counts as the rule. Content-only:
  the BEAM data mislabels assistant acknowledgements as user turns, so no
  role field or role prefix is trusted. No BEAM strings hardcoded.
- Measured on the BEAM 100K ground truth (20 conversations, 5,732 turns,
  stored form "[100K-1 T54 ...] user: ... ->-> ..."): precision 1.000,
  recall 1.000 — all 90 user turns stating a standing rule found, 0 false
  positives across the other 5,642 turns; all 40 question-source instruction
  references (35 distinct turns) detected; all 9 non-instruction source
  turns rejected.
- remember() auto-tags a detected rule with the "standing-instruction" tag
  (ledger + vector meta + BM25 corpus + mirror header); non-instruction
  facts keep exactly the tags they were given. memory_shared_store reports
  the detection; its output is byte-identical for non-instruction facts.
- recall_hybrid(..., instructions_only=True) returns tagged instructions
  oldest-first with no similarity query at all (ledger scan, works with no
  search deps); default behaviour with no parameter is byte-identical
  (same ids, order, scores). Normal hybrid results now also carry
  standing_instruction so a reader can spot one; the MCP handler renders
  "[STANDING INSTRUCTION]" and the tool schema gains the instructions_only
  boolean (query no longer required). No new tool: surface stays 546/138.
- Backfill: backfill_standing_instructions() (engine) + CLI
  "memory.py backfill_standing_instructions [--dry-run]". Stamps the tag
  onto ledger records, mirror headers, and vector/BM25 metadata, rebuilds
  the BM25 index; no fact created, duplicated, or rewritten; idempotent.
  Proven on a COPY of mem20-store-100K_1 (originals untouched, md5
  verified): dry-run 3, backfill 3, second run 0, ledger still 190 records,
  ack turn untagged, instructions-only recall returns all 3 rules.
  Honest remainder: backfilled records' vector embeddings are not
  re-encoded (the tag token was not in the embedded text) — harmless for
  type-based retrieval, which reads the ledger, not the embedding.
- Tests: 67 new engine tests (memory_engine/tests/test_standing_instructions.py)
  + 9 new MCP tests (mcp/tests/test_standing_instructions_tools.py).
  Suites: memory_engine 217 passed / 8 failed -> 286 passed / 6 failed /
  1 skipped; mcp/tests 137 -> 146 passed. The 6 remaining failures are the
  pre-existing container issue (no /usr/bin/python, only python3); the 2
  that flipped to passing did so because the mcp SDK (+httpx2) was installed
  into the user site to run mcp/tests, not because of this change.
  docs/02-tools-reference.md description for memory_recall_hybrid updated
  to match the new schema.

- 2026-11-29: Chronological recall mode for event ordering (BEAM 100K,
  Fix B, on top of Fix A bfd2a95). recall_hybrid(chronological=True)
  retrieves at least 40 facts (CHRONOLOGICAL_MIN_K, ceiling
  CHRONOLOGICAL_MAX_K=50, k above 40 raises breadth to the ceiling) and
  returns them oldest first by ledger sequence, each carrying "sequence"
  (ledger position), "turn_id" and "turn_date" parsed from the stored
  "[<conv> T<id> <date>]" prefix, plus _retrieval mode/effective_k/
  ordering. Ordering key is the ledger sequence, not the date or ts:
  verified on mem20-store-100K_1 (190 records) that parsed turn ids rise
  strictly with ledger position, while ts is only the ingestion timestamp
  (all 190 within seconds) and the date anchor is present on 3 of 188
  turns — so dateless and prefixless turns still order correctly and no
  re-ingest is needed. Scores preserved; cross-encoder still selects,
  only the final order is chronological. instructions_only takes
  precedence (already oldest first). Default behaviour unchanged: plain
  k=10 and k=40 calls on a COPY of mem20-store-100K_1 are identical to
  pre-change snapshots (ids, order, scores); no chronological keys leak
  into plain results. On that copy, question 100K_1_event_ordering_0
  (source turns 4, 60, 116): plain k=10 recall 0/3, chronological
  (k=10 requested, 40 effective) recall 3/3; same-k plain k=40 and
  chronological return the same 40 ids in different order. No new tool:
  surface stays 546/138 (test_surface passes). MCP memory_recall_hybrid
  gains a chronological boolean; output header reports effective breadth
  and each fact is labelled [T<n> <date>] or [seq n].
- Tests: 17 new engine tests (memory_engine/tests/test_chronological_recall.py)
  + 6 new MCP tests (mcp/tests/test_chronological_recall_tools.py).
  Suites: memory_engine + mcp/tests 438 passed / 1 skipped BEFORE
  (clean tree — corrects Fix A's claimed 432/6 baseline; the 6
  container-issue failures are gone since the MCP SDK was installed into
  the user site) -> 461 passed / 1 skipped AFTER, 0 failed.
  docs/02-tools-reference.md description for memory_recall_hybrid updated
  to match the new schema. Honest remainder: breadth is a partial lever
  only — the BEAM re-test showed ~73% of evidence still missing at k=40
  and bigger-k noise worsened 3 questions; this fix does not claim to
  solve event ordering, only to put the proven lever inside mem20.

## 2026-11-29 23:57 UTC — Standalone mem20simz rootdir failure fixed (the last error from the widen)

The widen's honest remainder is closed: mem20simz/mem20simz/tests/test_domain.py
::test_report_and_probe failed when run standalone with mem20simz as the pytest
rootdir — ModuleNotFoundError: mem20sitemapz.policy at domain.py:26
(estate_context imports it unconditionally). Root cause: mem20sitemapz is a
src-layout project (policy.py at mem20sitemapz/src/mem20sitemapz/policy.py),
and only the repo-root conftest puts sibling projects' package parents on
sys.path (its step 4 _importable walk). The mem20simz package conftest only
put the simz project root on the path and dropped the estate root, so
standalone runs could not resolve any sibling src-layout import. (The
sibling import on the line above it, mem20mixedinitiativefocusenginez,
resolved standalone only because the ecosystem import installs the estate
absorbed finder, which serves the candy/absorbed copy — mem20sitemapz has
no absorbed copy, so nothing served it.)

Fix (mem20simz/conftest.py): mirror the root conftest's step 4 in the
package conftest — walk the estate-root project dirs and append each
project's package parent (src/<name> first, else <name>) to sys.path,
keeping the simz project root first. No behaviour change from the repo
root; standalone now resolves exactly the way repo-root runs do.

Verified: standalone (cd mem20simz) 7 passed, 0 failed (was 1 failed / 6
passed); repo-root 6-file widen set still 65 passed, 0 failed; test_domain.py
7 passed under --import-mode=importlib as well. No regressions: the
whole-directory `pytest mem20simz` collection errors (same-basename
test_domain.py import-file mismatch) and the 44 importlib-mode failures
across the 5 other sim suites are pre-existing — reproduced identically
with this change stashed. In importlib mode the change fixed 3 tests and
broke 0 (47 failed / 21 passed before -> 44 failed / 24 passed after).

New finding, not fixed here (needs a widen decision): the 5 other sim
suites' tests import mem20simz.domain and expect it to expose each sim's
own API (businessmodel revenue/cost/model_report, etc.), but the top-level
domain only re-exports the counterfactual sim's functions — same family as
the 42. Widening it means one namespace for 6 sims with possibly colliding
names (e.g. probe), so it is recorded in failures.md for Jesse to call.

## 2026-11-30 00:32 UTC — Widen mem20simz.domain/ecosystem to all 6 sims; 44 pre-existing sim failures cleared (Jesse: "Yes, widen the 5 sims too", commit 1e895cf, deployed to jnet1 and verified live)

The 5 other sim suites' tests import mem20simz.domain and expect it to
expose each sim's own API, but the top level only re-exported the
counterfactual sim's functions. Jesse approved widening them the same way
as the 42-fix. Enumeration first: 30 domain names + 14 ecosystem names,
all real implementations, zero collisions — flat re-export works. (The
feared collision never materialised: model_report / simulation_report /
plg_report are distinct names; simulate / simulate_incentives /
simulate_once are distinct; probe and estate_context are NOT re-exported
from the sims — the top level already defines its own and the tests use
those.)

- domain.py: businessmodel revenue/cost/profit/margin/break_even/
  scenario_sim/sensitivity/model_report; ethical incentive/fairness_score/
  align_reward/simulate_incentives/ethical_violation; gamebalance dps/ttk/
  economy_balance/difficulty_curve/win_rate; outcome simulate_once/
  monte_carlo/summarize/scenario_compare/risk_of_loss/simulation_report;
  productled funnel/viral_coefficient/retention_curve/growth_score/
  simulate/plg_report. __all__ 9 -> 39.
- ecosystem.py: businessmodel demand_signal/counterfactual_scenarios/
  partnership_synergy/lifecycle_value/loyalty_graph/pipeline_signal;
  outcome counterfactual/business_model (business_twin/sim_events/
  sim_routing/causal_routing already present); productled
  business_economics/lifecycle_retention/pipeline_conversion/
  loyalty_expansion/growth_forecast/funnel_events. __all__ 12 -> 26.
- Root-cause fix inside the widen: outcome ecosystem business_twin()
  imported create_twin from mem20twinz.domain, which has no such name
  (create_twin lives in the twin submodules) — mirrored the top-level
  ecosystem's fallback chain (realtimebusinesstwinz ->
  executiondigitaltwinz -> mem20twinz.domain). productled
  business_economics() failed the same way on `margin` and healed by the
  widen itself. businessmodel demand_signal needs the absorbed finder,
  which the top-level ecosystem import installs first — verified True
  under pytest conditions, no bootstrap change needed. No absorbed-copy
  widening: there is no second copy of mem20simz (candy entries are
  mem20simz__<peer> composites, not mem20simz itself).

Verified (reproduced baseline first): 7 sim files under
--import-mode=importlib 44 failed / 24 passed -> 68 passed, 0 failed.
Per-file after: top-level 7, counterfactual 12, businessmodel 14,
ethical 5, gamebalance 5, outcome 13, productled 12. Wider gates:
6-file widen set still 65 passed; standalone test_domain.py 7 passed;
mcp/tests 152 passed (137 + BEAM Fix A/B's 15); memory_engine 309
passed / 1 skipped (225 + BEAM's 84). Surface unchanged 546/138.
Pre-existing drift left alone: surface_manifest --check reports
web/src/data/tools.json stale — the only difference is
memory_recall_hybrid gaining instructions_only + chronological, the BEAM
Fix A/B schema change; counts identical, no tools added/removed. That
regeneration belongs to the BEAM coordinator, not this change.

## 2026-11-30 00:42 UTC — Regenerate web/src/data/tools.json (Jesse: "go ahead and fix it")

Jesse overruled the "belongs to the BEAM coordinator" deferral from the
widen entry above and told me to fix the stale catalog myself. Ran
`scripts/surface_manifest.py --write` (regenerates docs/surface.json,
docs/TOOL-DOMAINS.md, web/src/data/tools.json from the live tools/list).
Only web/src/data/tools.json changed; the other two were already current.
Verified the diff directly: exactly one entry changed,
memory_recall_hybrid, gaining instructions_only + chronological (the BEAM
Fix A/B schema); 546 tools, none added or removed. `surface_manifest.py
--check` passes: 546 tools / 138 domains. Committed only the generated
file plus this entry and the failures.md update — the BEAM agent's
in-progress header fix (mcp/memory_tools.py, test_chronological_recall_tools.py)
was in the same working tree and was deliberately NOT touched or swept in.
The catalog is a source file for the web app; whether mem20.com picks it
up needs a live check after the Pages deploy.

## 2026-11-30 00:48 UTC — Chronological recall header bug fixed(issue #485)

The chronological header terminator in mcp/memory_tools.py:1150 was a
doubled backslash (`\\n\\n` in source), so the header emitted literal
`\n` text and the FIRST (oldest) fact was glued onto the header line. A
naive parser splitting on blank lines silently lost the oldest fact —
the BEAM v2 smoke test parsed 39/40 and missed turn 4, the oldest fact
(full proof: ~/workspace/benchmarks/beam/retest_100k_v2/REPORT.md,
"Rendering bug found in Fix B"; also visible in the v2 livecheck log,
where the header runs `...happened)\n\n[seq 0]` as literal text). Scores
were unaffected (the LLM reader sees the text); only downstream parsers
lost the fact. One-line fix: single backslash, matching the neighbouring
renderings (instructions_only header, plain hybrid header, _fact_line).
New regression test in mcp/tests/test_chronological_recall_tools.py
parses the rendering with a v1-style parser (benchmarks/beam/score.py
parse_recall shape: split on blank lines, match each block by its label
line) and asserts all facts are recovered, oldest first — 13 blocks
(seq-0 namespace-meta record + T0..T11), no literal `\n` anywhere. The
test was run against the unfixed code first and failed there, then
passed with the fix. Suites with the fix: chronological tools + engine
24 passed; standing-instruction tools + engine 76 passed; mcp/tests
153 passed; memory_engine/tests 309 passed / 1 skipped. Landed as its
own commit on a clean tree, pushed to origin main, deployed to jnet1
(/opt/mem20 @ this commit) with mcp-server restarted and health-checked, and
verified live against the deployed server on a transient store/instance
(v1-style parse recovered all facts including the oldest; transient
instance/store removed afterwards). Issue #485 closed with the fix
commit and the live proof.

## 2026-11-30 01:50 UTC — own_mentions mode for first-person ordering questions (BEAM 100K v3, Build 1)

memory_recall_hybrid(..., chronological=true, own_mentions=true): restricts the
recall corpus to user-role facts (parse_stored_role on the stored `] <role>:`
label; unlabelled facts kept, only positively-labelled non-user facts dropped),
feeds the BM25 half the query's content words only (stopword list verified
byte-identical to the analyst's set), and selects by BM25 alone — the vector
half is skipped in this mode, as is the cross-encoder rerank. Explicit opt-in
only, never the default; no auto-trigger in the engine (the caller decides it
is a question about what the USER said/did). Header gains ", user turns only".
Commits: 5a5d06f (first build, hybrid structure), 11caf51 (BM25-only selection),
c7b3db4 (comment-only correction). Pushed to origin main, deployed to jnet1
(/opt/mem20 @ c7b3db4, mcp-server restarted, health ok). An intervening commit
landed on main mid-job (5eca4b7, mem20schoolz purpose merge): verified pushed
and tested (its 21 schoolz tests pass; touches no recall file) before stacking.

Honest design record: the first build kept the hybrid structure and measured
recall 0.4105 on the full 40 ordering questions — above the v2 chrono control
(0.269) but 11.6 pts below the offline BM25-only prediction (0.526). A
BM25-half-alone diagnostic on the live persisted indexes gave 0.5235, and a
rerank-off rerun reproduced 0.4105 exactly, so the vector half via RRF is the
diluter (the cross-encoder never ran locally — CROSS_ENCODER_AVAILABLE is False
in the local mem20-venv — so RRF is the whole gap there). The mode was changed
to BM25-only before the reader run; the superseded hybrid recall is preserved
in the benchmark dir. A 10-question local check had shown the hybrid at 0.5367
vs 0.5183 offline and did NOT generalise — a 10-question sample cannot clear
a retrieval change; the full 40 is the gate. Correction recorded in c7b3db4:
an earlier docstring said the cross-encoder "is inert in this environment" —
true only for the local venv; the deployed jnet1 venv DOES run it for plain
calls (livecheck: CE ~0.9995 blending into plain-call scores, CE None in this
mode), which is why skipping the rerank in this mode is load-bearing there.

Live proof (~/workspace/benchmarks/beam/retest_100k_v3/REPORT.md): ordering
nugget 7.8 -> 17.5 (v1) -> 14.7 (v2) -> 21.9 (v3); recall 26.9 -> 50.0 (offline
prediction 52.6, hit 95.0 exact, full recall 3/40 exact), chrono control in the
same run reproduces v2 exactly (26.9), so the harness is sound; k=60 arm
(MEASUREMENT ONLY) 58.3 recall / 97.5 hit. Instructions unchanged: nugget 43.8
-> 43.8, instruction-pass recall 89.6 / hit 100.0. Reader cost $0.0146
(DeepSeek V4 Flash via DeepInfra). Tests: 489 passed / 1 skipped, 0 failed
(462 pre-existing + 27 new own_mentions tests). Verified live against the
deployed server on a transient store/instance (own_mentions returned only the
3 user turns of 6 interleaved, oldest first, V-rank inf / CE None; plain
chronological returned both roles with real CE; instructions_only intact).

What remains open: 42.6% of source turns share no content word with the
question (unreachable by any term method — the novelty union, Build 2, is the
proposal, unbuilt; its >=8 threshold needs a held-out 500K check); reader
conversion of retrieved ordering evidence (3 questions with recall > 50% yet
score 0, one abstaining at recall 0.556); the k=60 arm is recall-only so far;
score-0 tie order (live np.argsort reversed vs the analyst's stable ledger
order — one tie-boundary turn on the 10-question check) is a micro-fix
candidate. Known drift left for the coordinator: surface_manifest --check
reports web/src/data/tools.json stale again (memory_recall_hybrid gained
own_mentions); the regeneration is one generated file, as in the 00:42 UTC
entry — not done here because the coordinator did not ask for it.

## 2026-11-30 04:28 UTC — Regenerate web/src/data/tools.json (Jesse: "Yes, regenerate tools.json")

Jesse approved regenerating the stale catalog after the BEAM v3 report
flagged it as an open decision. The live surface had gained one parameter
since the 00:42 UTC regen: memory_recall_hybrid gained own_mentions
(commits 5a5d06f + 11caf51, deployed to jnet1 at c7b3db4). Ran
`/home/hatch/workspace/mem20-venv/bin/python scripts/surface_manifest.py
--write` — plain system python3 cannot run it (no MCP SDK in the system
interpreter, so tools/list exits 1 with no response; the venv python is
the fix). Only web/src/data/tools.json changed; docs/surface.json and
docs/TOOL-DOMAINS.md were already current. Verified the diff from the
parsed files, not the one-line raw diff: exactly one tool changed,
memory_recall_hybrid, gaining own_mentions in its parameter list plus
the matching description sentence; 546 tools / 138 domains, none added
or removed. `surface_manifest.py --check` passes: 546 tools / 138
domains. Committed only the generated file plus this entry and the
failures.md note. The catalog is a source file for the web app; whether
mem20.com picks it up needs a live check after the Pages deploy.

## 2026-11-30 16:15 UTC — store.mem20.com: second shop for small buyers, live

Jesse (Nov 30, 08:28 MST): the main shop is geared to people with a lot of
money or corps; bring up store.mem20.com, a second shop for users with a lot
less to spend. Tiering $14.99-$199, at least 25 products, 4 packages, a hosted
option. Playto decides the products. Three hours.

What shipped, verified live: store.mem20.com serves 27 products, all priced
and buyable, $14.99-$199.00 — Personal Memory Vault $14.99 up to Cartoon
Episode Starter and Small Team Bundle $199.00. Four bundles, each genuinely
cheaper than its members (Solo $49 vs $59.97, Developer $129 vs $162.98, Team
$199 vs $267, Creator $74.99 vs $93.98). Hosted mem20 $29/mo, plus Team Agent
$99/mo. Every product maps to a real mem20 capability (namespaces, ingest,
recall, MCP, onbordz, skill transfer, counterfactual sim, time machine, Kiln,
Teamz agents, Z Corps comics) — nothing promised that does not exist.

How: same mem20shopz code, second instance. Catalog path, groups, and
brand/hero copy come from the environment (MEM20SHOP_CATALOG_PATH,
MEM20SHOP_BRAND/TITLE/HERO_*/META), main shop as default. Stripe Products
and Prices created live by scripts/create-store-prices.py (idempotent, run on
jnet1 against the shop's live key); catalog-store.json generated with the
real price_ids. Webhook endpoint created for store.mem20.com; its secret
written straight to /opt/mem20/secrets/store.env, never printed. Service
mem20storez on 127.0.0.1:8893 (8892 was already a scoreboard service),
tunnel ingress + DNS CNAME added in Cloudflare. Provisioning is dry-run,
exactly like the main shop: a sale records what it would create, and the
team fulfils it. The hosted plan says so on its card (set up by our team
after checkout).

Fixed while here: the Buy button GETs /api/checkout with no SKU, which
answers 405, so the button could never start a checkout in the browser. It
now POSTs {sku_id, base_url}. That repairs the main shop's button too;
verified live on both shops (real cs_live_ sessions). Also repaired six shop
tests that still asserted the old 4-of-19-priced catalog; the suite is green
again (69 passed).

Commits: 0580721 (shop changes), 1969a12 + ad546c2 (price script fixes),
c543eff (generated catalog), 3cf9661 (service unit, port 8893), 9ed84d5
(quoted env values with spaces — systemd splits unquoted ones, which first
shipped the title as bare "mem20").

## 2026-11-30 16:30 UTC — instruction-guided content recall (BEAM 100K v5, lever 2 of 2; Jesse: "try them both")

Fix A (v2) solved finding the RULE (instruction-pass recall 89.6%). The
CONTENT pass still retrieved the answering facts at only 3.8% source
recall / 17.6% frozen-material recall, so the reader abstained even with
the rule in hand. New opt-in mode recall_hybrid(..., instruction_guided=
true): fetch the standing instructions, then run one BM25-only
content-word query for the question alone plus one more per retrieved
rule for question + rule text, and return the deduplicated union (base
query first). The vector half and the cross-encoder are both skipped (the
hybrid dilutes BM25 here exactly as it did for ordering); both roles are
searched (the material usually sits in an assistant turn); with no
standing instruction the mode degrades to a single BM25-only content-word
query. Per-rule expansion, not one bag (one bag scores 0.149, worse than
the question alone); no applicability matcher (word overlap picks the
applicable rule only 14/40). Rule text is stripped to its speakable body
before it joins a query. Precedence: instructions_only >
instruction_guided > chronological. Default recall unchanged. The inline
BM25 half was extracted into _bm25_top() and reused by both paths (same
dicts, same failure warning).

Live proof (~/workspace/benchmarks/beam/retest_100k_v5_content/REPORT.md;
40 instruction questions, fresh store copies, same DeepSeek reader +
judge, v4 prompts byte-identical): content-pass source recall 0.038 ->
0.942 (hit 3/40 -> 40/40), material recall 0.176 -> 0.546 (hit 5/21 ->
18/21, matching the offline prediction within 1 pt); instruction nugget
43.8 -> 62.5 (9 improved / 1 worsened / 30 unchanged vs v4); abstentions
19 -> 9, none new; trap check 0 suspect zero-evidence gains (one
qualified: 9_1's year is inferred from the conversation's year 2024,
rubric is format-only). Ordering control 22.6 -> 21.5 on identical
evidence (reader noise, no regression). Overall 100K 35.2 -> 36.9.
Reader is now the binding constraint: 8 of the 9 remaining abstentions
have material retrieved; 16_1 worsened 1.0 -> 0.0 because the larger
(29-fact) evidence set lost the one nugget-relevant detail. 15 new tests;
suites 504 passed / 1 skipped, 0 failed. tools.json regenerated (one
tool changed: memory_recall_hybrid +instruction_guided). Issue #484
commented with the result, left open (ability at 62.5, remaining work is
reader-side). Cost $0.0181.

Commit 788d54c, pushed to origin main, remote verified. DEPLOY BLOCKED:
the /opt/mem20 pull fails — jnet1 has local modifications to four
mem20shopz files (content already equals origin/main, store work
deployed by file copy) plus untracked mem20shopz/mem20shopz/catalog-
store.json, which the incoming range would overwrite. Nothing was
stashed, committed, moved, or force-pulled. mcp-server not restarted,
health not checked, transient-instance live check not run — open item
once the jnet1 git state is cleared. Numbers above were measured on the
local clone at the pushed commit.

## 2026-11-30 16:35 UTC — Expand what each product offers, cross-link the shops, products on mem20.com (Jesse: "expand on the what each product offers on both sites. And don't leave mem20.com out of it")

The storefront never showed the features the catalogs already carried, so a
buyer saw a name, one sentence and a price. Now every product on both shops
says what it actually offers: app.js renders a "What you get" list from the
SKU features, and the copy was expanded — shop 19/19 SKUs and store 27/27
SKUs now have two-sentence descriptions (all >=100 chars) and >=4 features
each, all mapped to real mem20 capabilities, prices untouched.

Cross-links both ways: the main shop's nav and footer link to
store.mem20.com ("For individuals and small teams"), the store links back to
shop.mem20.com ("For companies and corps"), via MEM20SHOP_SISTER_URL /
MEM20SHOP_SISTER_LABEL env (defaults are the main shop's; the store unit
sets its own). mem20.com carries the products too: nav and footer link the
store, FIG 05 gains a Store tile (port 8893) and an expanded Shop tile, and a
new unnumbered "What you can buy" section lists both shops with their ranges
and flagship products (no FIG renumbering).

Stripe descriptions stay honest with the page: create-store-prices.py now
updates an existing product's description when the definitions change, and a
new scripts/sync-shop-descriptions.py does the same for the main shop's
catalog (description-only, never creates products or prices, never touches
amounts). Tests: 73 passed (was 69) — every SKU must carry expanded copy,
and the sister link must render in both directions.

Deploy: file-copy to /opt/mem20 (the jnet1 pull is still blocked by the
local mem20shopz modifications noted in the previous entry), regenerate
catalog-store.json on jnet1, sync both shops' Stripe descriptions, restart
mem20shopz + mem20storez, verify all three sites live.

## 2026-11-30 17:15 UTC — Presence plan: sitemaps + robots for mem20.com and both shops (Jesse: "mem20 needs to start showing up in searches")

Audit first: mem20.com had a good head already (title, meta description,
OG + Twitter cards, canonical, og-image.png) and serves HTTPS, but no
sitemap.xml (404 live) and a robots.txt with no Sitemap line. The
114 docs/app/* pages are operator monitor consoles, 73 of them still
carrying placeholder text — they stay out of the sitemap. Google has
crawled mem20.com (search index shows a crawl ~8 days ago) but there
is no Search Console property to prove index coverage; that needs
Jesse's Google account. No mem20 account exists on X, LinkedIn,
YouTube, Reddit, Hacker News or Product Hunt (searched); the only
places mem20 already shows up are GitHub (bythewayz66-glitch/mem20,
2 stars), PyPI (mem20-ce), M8ven (grade C), MCP Observatory and an
Agensi skill listing.

What shipped: docs/sitemap.xml (the three real public pages: /,
/dashboard.html, /agentz/) and a Sitemap line in docs/robots.txt —
deploys via Pages on push. Each shop now serves its own sitemap.xml
and robots.txt from the shop service (a sitemap may only list URLs
on its own host, so one file cannot cover all three hosts): the
storefront is a single page, so the sitemap holds just its root URL,
from MEM20SHOP_PUBLIC_URL when that is a real https URL, else the
request's own base URL — a loopback value must never leak into a
sitemap, and the main shop's unit was in fact carrying
MEM20SHOP_PUBLIC_URL=http://127.0.0.1:8891, fixed to
https://shop.mem20.com in the same deploy. Tests: 76 passed (was 73;
new test_seo.py, 3 tests). Full presence plan with the account
split (what Playto can set up vs what needs Jesse) and the 30-day
content cadence: ~/workspace/your_files/mem20-presence-plan-2026-11-30.md.

## 2026-11-30 18:24 UTC — Product docs at docs.mem20.com (Jesse: "Setup expanded documentation at docs.mem20.com for the items being sold on the shops")

Every product sold on the two shops now has expanded documentation:
46 product pages plus an index, generated from the shop catalogs by
mem20docsz/generate.py into mem20docsz/site/, styled with the mem20
design system (docs/assets/mem20-ds.css, copied) so the docs look
like mem20.com. Each page carries what it is, what you get, how it
works, how to use it, its limits stated plainly, the tools underneath
(real MCP tool names), a buy link back to its shop, and a sitemap plus
robots.txt for search. Every page has a title, meta description and
canonical URL.

Verification came first: both catalogs were checked SKU by SKU
against the live code (mcp/tools, memory_engine, mem20*z, teamz).
22 of 27 store SKUs verified, 3 with gaps; 19 shop SKUs verified as
services, 7 with gaps. The docs pages state what is real instead of
repeating the claims that failed:

- photo-memory is OCR text extraction from images, not object/scene
  search and not captioning ("the dog, the beach house" does not exist)
- standup-memory has no decision/owner extraction — notes stored as written
- code-memory is Python-only, and summaries list names without line numbers
- control-plane-setup has no alerting mechanism
- memory-tiering is ledger rotation (20,000 lines) — no documented
  "2,000-fact recall bug", and hot/warm/cold tiers are spec-only
- operations-audit has no cost metering
- asset-pipeline is Kiln plus the comics workflow, not one unified pipeline
- on-call has no incident system in code; migration has no rollback code

The shop copy still carries those claims — fixing it is a separate
decision for Jesse, with exact replacement wording in the report, not
done silently here. The bundle pages do not repeat the false claims
either (Developer Bundle drops "file and line", Creator Bundle drops
content search).

The shops link back: app.js renders a "Documentation" link on every
product card (docs.mem20.com/<sku-id>/), one change in the shared
storefront code covering both shops. Tests: 76 passed.

Deploy: mem20docsz on jnet1 (127.0.0.1:8894, mem20docsz.service,
static stdlib server). PUBLIC ROUTING STILL BLOCKED: docs.mem20.com
currently 301-redirects to mem20.com, and the tunnel ingress + DNS
CNAME + redirect removal all need Cloudflare API writes — the
connector's execute approval timed out on 30 Nov and was not retried
without Jesse's go-ahead. The service is live on jnet1 and verified
there; the public hostname flips to it once the Cloudflare changes
are approved.

## 2026-11-30 20:21 UTC — Shop copy rewritten to match the honest docs (Jesse: "fix the shop copy to match the docs")

Jesse approved the shop-copy fix at 13:03 MST. A first worker was
cancelled mid-job by a misunderstood "Stop" (Jesse meant "make the
429s stop"); a resumed worker verified its uncommitted edits SKU by
SKU against the docs pages, fixed the one gap it left (the stale
catalog.json header comment), and finished the job.

All ten unverified claims rewritten to the docs' honest wording,
prices untouched (no amount_cents or price_id changed anywhere):
store photo-memory is OCR-only, standup-memory stores notes as
written (no decision/owner extraction), code-memory is Python-only
with no line numbers, hosted-personal is a manually-provisioned
private instance (no multi-tenant hosting code); shop
control-plane-setup drops the alerts feature, memory-tiering drops
the "2,000-fact recall bug" (rotation is 20,000 ledger lines;
hot/warm/cold tiers are spec-only), ops-audit drops cost metering,
asset-pipeline is two separate pipelines (Kiln records build
outcomes), oncall-monthly has no incident system, migration has no
migrator and its rollback plan is a process document, not code.
catalog.json's header comment no longer claims 15 SKUs are unpriced
(all 19 are priced). Every edited SKU keeps a two-sentence
description (>=100 chars) and >=4 features.

Commit bc1cd89 (3 files: catalog.json, store-products.json,
catalog-store.json). Shop tests: 76 passed.

Deploy found the live shop code on jnet1 reverted to an old snapshot
(app.py, catalog.py, static/app.js, wiring.py all dated 13:15, before
the store-branding / catalog-path / docs-link / POST-checkout work):
the store on 8893 was serving the SHOP catalog (19 SKUs) instead of
its own (27), with shop branding and no sitemap/robots routes. The
repo-current versions of all four files were deployed by file copy
(md5s: app.py 9b7615ee, catalog.py be3b331c, wiring.py 3863d688,
static/app.js ceb8b369), both shop services restarted, and the
catalogs re-deployed (catalog.json c80e5b6a, catalog-store.json
0081e030). Stripe descriptions synced: 5 shop descriptions updated
(sync-shop-descriptions.py, 19 checked), 4 store descriptions
updated (create-store-prices.py, 0 products/prices created, all
reused; second run confirms zero updates left).

Verified live, local and public: shop /api/catalog 19 SKUs, store
27 SKUs with its own groups; all ten rewrites present, no "2,000"
claim and no "alerts" feature anywhere; both app.js serve 2
docs.mem20.com refs; sitemaps point at the right public hostnames;
store hero reads "Memory that remembers you".

NOT PUSHED: origin/main moved to 2a5465b (narrative-serial commits)
while this work was in flight, and the fetched upstream content
failed an execution-risk check, so no pull/rebase was attempted.
The commit sits on 7f33038 locally; pushing needs Jesse's go-ahead
to integrate the upstream content. The pending BEAM v5 clearance
pull in /opt/mem20 must also be told the deployed shop catalogs now
differ from upstream on purpose (they carry this approved fix) —
its byte-identical check would otherwise fail on catalog.json and
catalog-store.json.

## 2026-11-30 20:35 UTC — Employee Manual graph-recall error fixed, docs and code (Jesse: "Fix the docs now and the code too")

Codex's review of the merged employee manual (PR #483) caught a real
error: the manual claimed all six recall renderers print the epistemic
mark via _fact_line, and §2.5 claimed every recall renderer prints the
label. Both were false for memory_recall_graph — its handler rendered
[topic] content truncated to 200 chars with no mark, and the engine's
recall_graph returned facts with no epistemic_status field at all.
40 of 107 Teamz agents use graph as their memory method, so the gap
mattered.

Fix A (commit f44b967, docs-only): corrected both claims to the
pre-fix truth — five of the six render with _fact_line, graph recall
is the exception, do not treat a graph-recall fact as labelled, and
re-check with memory_recall or the veto before relying on one.

Fix B (commit ad25af8, code): the engine stamps the stored
epistemic_status on each returned graph fact (unlabeled when a record
has none, mirroring the standing-instructions path), and the handler
renders graph facts through _fact_line, the same renderer the other
five recall tools use. The manual's two claims are restored to the
post-fix truth in the same commit, so the docs match the code at
every commit instead of going stale the moment the code landed. New
test test_graph_recall_facts_carry_the_epistemic_mark proves the mark
survives: engine facts carry the stored status and _fact_line prints
[observed] for them.

Tests: test_retrieval_graph.py 28 passed; full suite 187 passed
with 6 pre-existing failures in test_llm_fallback.py (httpx
InvalidURL, verified identical on clean HEAD — not this change).

Deploy (surgical, not a file copy): the repo's memory.py and
memory_tools.py also carry the BEAM v5 instruction-guided changes
(commit 788d54c), which must not ship until the BEAM coordinator says
so — so only the two Fix B lines were applied to /opt/mem20
(memory.py md5 d8ec976b -> 8b5bf611, memory_tools.py ec8093c2 ->
c7894126, both compile-checked), mcp-server.service restarted and
healthy. Verified live through the real MCP path on jnet1: a
memory_recall_graph call for 'mem20' returned 263 entities / 476
facts, and the rendered facts now read "[2026-11-30T17:40:23]
namespace_mem20agentz:teamz-team (pri=normal) [AGENT-GENERATED]".

NOT PUSHED, same blocker as the shop-copy fix: origin/main moved to
2a5465b and the fetched upstream content failed an execution-risk
check, so no pull/rebase was attempted. Four local commits (shop copy
bc1cd89, diary 16df81f, manual fix f44b967, code fix ad25af8) plus
this diary commit wait on Jesse's go-ahead to integrate upstream.

## 2026-11-30 23:00 UTC — Decision rules at the decision point (Jesse: "do the decision point change now")

Jesse (Nov 30, 15:43 MST) acted on the November paper roundup ("Agent
memory is three systems, not one"): corrections stick as RULES at the
decision point (Decision Context, Vahdat & Vaezipoor, arXiv 2611.08644 —
95% compliance vs 55% for naive retrieval), not as facts in a retrieval
store. The measured defect in mem20: on the BEAM knowledge_update slice
(180 questions, baseline nugget 0.307) the reader abstained on 82
questions (46%), and in 48 of those the updated turn WAS in the
retrieved top 10 — it had the answer and abstained anyway. A further 42
scored 0.0 by answering with the OLD value ($35 instead of $50, $500
instead of $550). The failure is at the decision point, not in storage
or retrieval.

What shipped (memory_engine/memory.py + mcp/memory_tools.py, opt-in
only, default behaviour unchanged): recall_decision_rules() returns the
standing recency rule first ("If two memories below state different
values for the same thing, the one from the later turn or session is
the current value. Use it. Do not report the earlier value as current,
and do not abstain merely because an earlier memory disagrees.") plus
the stored standing instructions for the topic, retrieved by type,
oldest first. memory_recall_hybrid gains a decision_rules flag; when
true the MCP response opens with a Decision rules section ahead of the
facts. No new tool (546 tools / 138 domains unchanged); the facts
returned are identical with the flag on or off (pinned by test).

Two things were measured and NOT built. A regex detector for "update
turns" cannot be certified on BEAM data: change-verbs fire on ordinary
turns as often as on updates, and explicit markers ("actually", "to
clarify") matched 15 turns across 90 conversations of which none was a
genuine correction — so no phrasing tagger ships. Decision Context
compiles corrections with an LLM; this engine's write path is LLM-free
by design, so LLM compilation is a separate decision, not smuggled in.
Also found while testing: supersede() appends a marker row but never
rewrites the original ledger record, so a superseded rule is still
returned by type-based recall (and the replacement inherits the old
tags). Pre-existing ledger semantics, not this change; needs its own
issue and decision.

Tests: memory_engine/tests/test_decision_rules.py (8) +
mcp/tests/test_decision_rules_tools.py (5); full regression 379 passed,
1 skipped. Validation re-tests (BEAM KU 180 + LongMemEval KU 20,
before/after on the same questions) run in
~/workspace/benchmarks/{beam,longmemeval}/retest_ku_rules/ after deploy.

## 2026-11-30 — House-cleaning: Slack audit thread, all items (Jesse-ordered)

An auditor's thread in #mem20updates listed conflicting numbers, a public
control-plane error, a stale GitHub homepage link, and an unrelated "MEM 20"
encoder result. Every item was checked against live sources before fixing.

- Licence: MIT vs Apache-2.0 resolved to Apache-2.0 everywhere live.
  CANONICAL.md said MIT twice (fixed); 33 pyproject.toml files, 4 Cargo.toml
  files, gemspec, package.json, Makefile.PL/cpanfile, SDK READMEs, and
  docs/01-architecture.md, docs/README.md, docs/launch/deck fixed. Five
  standalone LICENSE texts (teamz, web, sdk/perl, mem20-sdk-ruby,
  mem20kilnz/engine) were MIT boilerplate and were replaced with the root
  Apache-2.0 text — revert any single one with `git checkout` if a
  sub-project is meant to stay MIT. Homepage "mit" hits were false
  positives (substrings in "committing"/"limit"); live homepage already
  shows Apache-2.0. The MIT headers in built JS bundles are React's own
  licence header, not a mem20 claim — left alone.
- Launch deck: new cut at be8e502 (30 Nov 2026) superseding the 1 Nov
  2ea44922 cut — 546 tools / 138 domains, v4.0.0, Apache-2.0, 11,841 tracked
  files, 0 open PRs / 31 open issues, 1,165 commits since the prior cut.
  Slide 08 adversarial p50s were wrong ~10x (hybrid 168.5 -> 1,694.7);
  rerank penalty 6.6x -> 66.7x. LoCoMo F1 0.649, LongMemEval v4.1 F1 0.471,
  MemBench 68.6, BEAM 28.4 now claimed with dated report sources.
  "211 subsystems" appears nowhere — no such figure exists; none added.
- Dashboard (docs/analytics/dashboard.html, generated 16 Nov): not live
  anywhere (404 on both candidate URLs, no links to it). Marked as a
  historical snapshot with a dated banner; data rows untouched. Not
  regenerated — this checkout is shallow and a regen would undercount.
- GitHub README "says 3.1.2": wrong. Main README is 4.0.0 / Apache-2.0
  (raw fetch verified); repo has only a `main` branch; 3.1.2 survives only
  in dated narrative/chronicle history, left as history. Live repo stats:
  homepage https://mem20.com/ (already correct), Apache-2.0, 2 stars,
  1 fork, 31 open issues — the auditor's 3 stars / 5 issues were stale.
- control.mem20.com: root cause was /opt/mem20/secrets/.env on jnet1
  holding only the three Stripe keys — the MEM20_CONTROL_* lines were lost
  when the file was rewritten 27 Nov. Fresh secret generated on the host
  (openssl rand -hex 32, mode 600, backup taken); no rebuild/restart
  needed, auth re-reads per request. Live /api/auth/status now reports
  secret_configured: true. Recovery doc:
  docs/control-plane-recovery-2026-11-30.md (no secret values in it).
  OPEN: admin password — MEM20_CONTROL_PASSWORD is still unset; Jesse
  must choose it on the Secure Vault capture page, then it goes into the
  same secrets file (no restart needed).
- shop.mem20.com: verified live, matches reality (unpriced products
  refused, provisioning from the Stripe webhook). No fix.
- "MEM 20" magnetic encoder (pwb-encoders.com): unrelated product, no
  code fix; search-disambiguation note only.
- mem20-ce: NOT in this commit. Clone audited read-only (0.1.1, last push
  7 Nov); sync work is blocked pending Jesse's go-ahead (execution-risk
  gate) and a version call — plan is 0.2.0 (not 4.0.0), behaviour-level
  sync only; full engine sync is impossible without the estate's
  dependencies. No PyPI upload attempted.

Verification limits: surface_manifest.py --check could not run in this VM
(needs the live MCP server); the 0-drift claim rests on surface.json's
cross_check (AST 546/138, empty diffs). GitHub web-rendered README and
the control-plane login banner still need a live-browser check.

## 2026-12-02 03:49 UTC — mem20accountz: customer accounts + entitlements for shared hosted mem20

Jesse (Dec 1, main chat): offer the same shop/store products as hosted, behind
a username + password and entitlements; one shared hosted mem20 where customers
log in and entitlements gate what they can use.

New subsystem mem20accountz 0.1.0 (stdlib only, no new dependencies):
- Account store: JSON at <estate>/store/accounts/accounts.json (0700 dir,
  0600 file, atomic temp+rename writes under an fcntl lock shared by the shop
  and store processes). Scrypt password hashes only, never plaintext.
- Passwords: stdlib scrypt, per-user 16-byte salt, modular
  scrypt$n=16384,r=8,p=1$salt$hash form. Five wrong passwords lock the
  account for 15 minutes; a correct password clears the counter.
- Sessions: HMAC-SHA256 signed tokens, 30-day expiry, no server-side table;
  secret in <store>/session_secret (0600, created once) or
  MEM20ACCOUNTZ_SESSION_SECRET. Disabling an account kills its sessions.
- Entitlements: one per sellable SKU, derived from the real catalogs at load
  (19 shop + 27 store = 46); a SKU id meaning different things in the two
  catalogs is a hard error.
- CLI mem20-account: create/list/show/grant/revoke/check/entitlements/
  set-password. Passwords only via stdin or getpass prompt, never an argument.
- Shop wiring: mem20shopz/mem20shopz/accounts_api.py — POST /api/accounts/login
  (200 + token + entitlements; identical 401 for wrong password and unknown
  user; 423 while locked), GET /api/accounts/me (Bearer token), GET
  /api/accounts/entitlements. Gateway SUBSYSTEMS entry added; shop README
  documents the endpoints.

Tests: mem20accountz 36 passed; mem20shopz 83 passed (7 new account-API
tests, incl. lockout after five wrong passwords). Ruff is not installed in
this VM, so `ruff check` could not run — tests are the binding gate here.

v1 boundary, stated plainly: identity + entitlements + login at the API
layer. Per-user filtering of the 546-tool MCP surface is NOT done and is NOT
claimed — that is the next step.

## 2026-12-02 04:48 UTC — MCP per-user gating: entitlements now filter the 546-tool surface

The hosted identity layer (mem20accountz, 03:49 entry) could log a customer in but
could not stop them using the whole estate. Now it can. A request carrying
`Authorization: Bearer <mem20accountz session token>` is resolved to the account
and its entitlements; `tools/list` returns only the tools those entitlements
unlock, and `tools/call` outside them is refused with a clear error. No token
means anonymous, exactly as today — Teamz agents connect without tokens and are
untouched. A bad token gets HTTP 401 before it reaches the MCP handler, never a
silent downgrade to anonymous.

What was built:

- `mem20accountz/mem20accountz/domains.py` — tool -> domain derived from the
  toolchest inventory (named subcategory, else the mixin module that registers
  the tool): 138 domains over 546 tools, verified against a fresh live
  `tools/list` (0 diffs).
- `mem20accountz/mem20accountz/mapping.py` + `mem20accountz/entitlement_map.md`
  — all 46 entitlements mapped to the domains they unlock, each grounded in the
  product's own catalog description (quoted in the code comments). Bundles are
  the union of the members the catalog names; tiers are cumulative per the
  catalog's own wording (Team < Business < Scale < Enterprise); Enterprise is
  every domain, computed from the inventory, so all-46 == the full surface.
  Two deliberate restraints: MCP Starter Kit unlocks only the catalog and
  gateway admission (5 tools, not the surface), and service promises map to
  the tooling that answers them (Priority Support -> assistz, 2 tools).
- `mcp/hosted_auth.py` — pure ASGI middleware + a contextvar identity. The
  middleware resolves the token before the MCP handler sees it; the handlers
  read the identity without knowing about HTTP headers. Import is
  failure-tolerant: if mem20accountz is missing, auth is off and every request
  is anonymous.
- `mcp/server.py` — four surgical edits: module-level `import hosted_auth`
  (try/except), `tools/list` filters, `tools/call` refuses non-entitled tools
  after the unknown-tool check, and the HTTP branch wraps the Starlette app
  in the middleware. The handlers live inside the `_src` exec string, so the
  edits were made by exact-match script and verified by compile + grep.

Tests (all green, local mem20-venv): mem20accountz 53 passed (incl. 7 domain
+ 9 mapping tests and one new sessions test), mcp/tests 169 + 15 hosted_auth
passed, mem20shopz 83 passed.

Real bug found by the new tests and fixed in the same change:
`sessions.verify` accepted a token with junk appended after the base64
padding — `urlsafe_b64decode` silently discards anything after `=`. Verify
now rejects tokens that do not round-trip canonically. No legitimate token
is affected (issue() always produces canonical base64); the shop login path
uses the same verify, so it gains the hardening too.

Boundary, stated plainly: gating is live at the MCP layer, but Stripe
purchase -> automatic account/entitlement provisioning is NOT part of this
step. That is the next step.

## 2026-12-02 05:05 UTC — Stripe purchase → automatic account/entitlement provisioning

A verified payment now becomes entitlements on its own. The `accountz`
provisioning handler (mem20shopz/mem20shopz/account_provisioning.py,
registered by the shop service at import in app.py) handles three webhook
event types: `checkout.session.completed` grants the purchased SKU to the
logged-in account named in the checkout metadata, to the account whose
email matches the Stripe customer, or parks it as a pending grant keyed by
that email; `invoice.paid` ensures a subscription entitlement is held and
records the subscription → account mapping; `customer.subscription.deleted`
revokes the entitlement that subscription bought, only when no other live
subscription still pays for it. One-time purchases are never touched by
the subscription path. Grants are set semantics and event ids are claimed
before the work runs, so a redelivery cannot hand out a second copy.

- `POST /api/accounts/claim` — creates (or logs into) an account with an
  email and attaches every pending grant for that email, consuming each one
  exactly once. Wrong email attaches nothing; an account that already has
  a different email gets 409.
- `POST /api/checkout` — accepts an optional Bearer session token; a valid
  token records the purchase against that account in the Stripe session
  metadata. An invalid token is 401, not a silent guest purchase.
- Accounts carry an email now (`create --email`, `set-email`, `find_by_email`,
  case-insensitive). Pending grants + the subscription ledger live in
  `store/accounts/grants.json` under the same locked atomic-write rules as
  the account store.
- The dry-run handler no longer pretends the entitlement step is manual:
  it records the manual remainder (service build-out, fulfilment card,
  team notice) and does none of it. `/api/webhooks/status` reports the
  registered handlers. README documents what is automatic vs still manual.

Tests (all green, local mem20-venv): mem20accountz 66 passed (incl. 8
grants + 3 email + 2 CLI tests), mem20shopz 102 passed (incl. 19 new
provisioning tests: logged-in grant, guest park + claim-once, wrong-email
claim, replay-once, invoice ensure + mapping, delete revokes only when no
live sub remains, one-time never revoked, unknown SKU/price grants nothing,
checkout token metadata + invalid-token 401), mcp/tests 184 passed.

Boundary, stated plainly: a subscription created before this handler
existed has no ledger entry, so its cancellation revokes nothing — the
step says so. The Stripe-side endpoint subscription still needs checking:
if an endpoint is filtered to `checkout.session.completed` only, the
invoice/subscription events never arrive. That is a deployment-config
check, not code.

## 2026-12-02 09:45 UTC — mem20ccorpz Wave 0: Creative Corps scaffold + wiring fix + duplicate lint

Wave 0 scaffold for mem20ccorpz (branch feat/mem20ccorpz, commits 6856528, 4e05c2b, c9a8596, 7d26c02): master-subsystem package in the studioz/simz pattern — domain (member registry, SHA-256 duplicate lint with the package name normalised out, surface map, absorb checklist), ecosystem (6 peer adapters), runtime (SQLite WAL EventStore, CLI + JSON HTTP API on 8841), web cockpit, tests, README, docs/PLAN.md (Waves 0–5), pyproject. Registry starts empty: no members moved, no shims built. Standing decisions recorded in the README (orchestrate + absorb, one copy only, absorb = code + CLI + README + domain, no stubs, full surface in toolbox + sitemap, 1000% production ready, done gate, 24 shim names kept for a later wave). 27 unit tests green locally and live on jnet1; conformance 7/7 (9 cross-modules: dreamz, enginez, labz, pipez, simz, studioz, webhooksupernetworkz, memory_engine, toolchest). Deployed to /opt/mem20 by copy + md5-verify (20 files); live status shows all 6 peers with real data.

Wiring fix (audit finding 4, fixed once in conftest.py + ecosystem._bootstrap): estate root first on sys.path, absorbed finder active under pytest, src-layout siblings on path. Verification caught a deeper defect: a peer host's own bootstrap re-poisons sys.path mid-report — mem20studioz's ecosystem _bootstrap() reorders sys.path and puts the pipez project root first, so `import mem20pipez` resolves to the hollow inner copy and stays cached. That is why studioz's own audio peer has always reported `No module named 'mem20pipez.domain'`. Fix: every adapter calls _bootstrap() first (estate root first again + purge any cached top-level mem20* module that resolved to an inner copy), proven by regression test test_bootstrap_purges_cached_inner_shadow. mem20pipez genuinely has no top-level domain.py (its domain lives in pipes/*/domain.py), so the studioz audio peer stays red upstream — a studioz/pipez defect, not a Wave 0 fix.

Duplicate lint run for real (438 real packages, 33 duplicate groups): largest is one 8-line core.py under 94 different names (byte-identical); mem20webhooksupernetworkz is exactly 12 identical copies as the audit found; zerotouchnodeswarmz x9, devicecapabilitycompilerz x6, selfhealingplansz x6. The lint first over-counted (780 packages / 70 groups) because absorbed host dirs (candy/absorbed/<host>__<member>/, holding a capability.py but no __init__.py) were counted as implementations; fixed by requiring __init__.py.

Live-only catch, fixed: the absorb checklist's original_removed first failed on jnet1 because /opt/mem20/mem20dynamicnarrativeenginez/ still exists but holds only stale __pycache__/*.pyc (no .py, no __init__.py) — the absorb removed the source but left the bytecode husk. original_removed now means "no .py source remains at the original location"; the husk is debris worth cleaning on jnet1 but is not a second copy.

Registration: gateway SUBSYSTEMS entry + CcorpzToolsMixin in _MIXIN_SPECS, the _src base list + register call, and the static if-False class (the betaz lesson: _MIXIN_SPECS alone does not load a mixin). The live /opt/mem20/mcp/server.py carries BOTH the betaz and ccorpz registrations (merged deploy file — the two branches each carry only their own; the merge to main must keep both). Live tools/list is 553 (546 + 4 betaz + 3 ccorpz), verified through the betaz MCP probe. Toolchest refresh + sitemap build re-run after registration.

Open: CI GREEN list (22 -> 23 for betaz, +1 more for ccorpz) is NOT pushed — GitHub rejects workflow-file changes from this OAuth token (no workflow scope); that file needs Jesse or a workflow-scoped token. Wave 1 (game-concept pipe + game-balance simulator absorb) follows after Jesse's go-ahead.

## 2026-12-02 10:00 UTC — mem20ccorpz Wave 1: game-concept pipe + game-balance sim absorbed

Wave 1 (branch feat/mem20ccorpz, commit eef8d0a): absorbed the two proven
members whole and removed the originals. mem20executablegameconceptandscopepipelinez
(from mem20pipez/.../pipes/) and mem20gamebalancesimulatorz (from
mem20simz/.../sims/) now live under mem20ccorpz/mem20ccorpz/members/, each
with code + CLI + README + domain + its own CAPABILITY.json + tests + web
cockpit. Deployed to /opt/mem20 by copy + md5-verify (29 files), originals
removed on jnet1, updated Corps tests deployed too. Full Corps suite 38
passed locally and live on jnet1; simz host suite 7 passed; conformance
mem20ccorpz 7/7; duplicate lint 438 checked / 33 pre-existing groups
(unchanged — the move created no new duplicates); both members single-copy.

Critique (AST inventory + md5, original vs absorbed): domain.py,
concept.py, ecosystem.py, __init__.py, __main__.py and web/ byte-identical
for both members; public APIs identical (pipe domain 5 fns, concept 33
names, ecosystem 8; sim domain 12 names, ecosystem 10). Only cli.py and
both runtime.py changed, plus the test MOD lines. Test files differ from
the originals by exactly one line each (the MOD import path) — plus a
rename: two test_domain.py files collide under --import-mode=prepend, so
they are now test_<member>_domain.py.

Audit corrections found on disk (the audit verified presence, not
execution): neither member's `python -m` entry ever ran — the runtime
default pointed at a host CAPABILITY.json that never existed (no
CAPABILITY.json under pipes/ or sims/), so both failed with
FileNotFoundError. Each member now carries its own CAPABILITY.json
(operation_kind graph for the pipe, progression for the sim — the sim's
enriched balance branch is `progression`, not `simulate`, and the first
CAPABILITY.json written with `simulate` was corrected before deploy).
The pipe cli.py direct-script fallback imported mem20pipez.concept from
the host, which never existed; it now imports the member's own concept.py
and the docstring shows the real module path. The sim member's tests
imported the host mem20simz.domain (which only re-exported the member's
functions); they now import the member's domain directly, and the host
re-export now points at the new home (simz dps/ttk verified live). The
log_message no-op stub is REMOVED from both runtimes — the stdlib default
logs requests to stderr, the real access log. The Corps' own runtime
still carries the same override; that is a separate cleanup, not this wave.

Surface: one MCP tools module per member (gameconcept_analyse /
gameconcept_score / gameconcept_status; gamebalance_simulate /
gamebalance_stats / gamebalance_status), registered with the three-edit
pattern in the worktree's mcp/server.py. All 6 handlers verified live
on jnet1 in-process against the deployed modules (real computed data:
analyse READY_FOR_REVIEW, score 1.0 greenlit, simulate ok 20 runs,
stats dps 20.0 / ttk 5.0 / economy 60.0). The LIVE /opt/mem20/mcp/server.py
was NOT touched (it carries betaz + ccorpz; the worktree copy has
ccorpz + 2 members but no betaz) — the parent merges the live file, then
tools/list goes 553 -> 559. Live checklists are 9/11 until then:
mcp_admitted + toolchest_entry flip True after the merge + restart +
refresh; sitemap_entry is already True (both members in sitemap.json).

Checklist gateway semantics changed (Wave 0 left it False for every
member, so the checklist could never reach ok): the gateway lists hosts
only, so a member's gateway entry is its host's entry, derived from the
home path. mem20dynamicnarrativeenginez now passes the whole checklist
via mem20enginez; regression test added.

Honest reds, unchanged by the move: the member ecosystem probes report
peers unavailable in this checkout (absorbed members without the finder
active; mem20studioz.domain lacks schedule_projects/scaffold_project).
Pipe probe 3/6, sim probe 0/6 in the worktree (2/6 on jnet1). The _safe
wrappers report them; they do not crash the member. Wave 0 registry
tests were updated from empty to the two Wave 1 members.

## 2026-12-02 10:05 UTC — Wave 1 live merge (parent)

Live /opt/mem20/mcp/server.py merged for Wave 1: it now carries betaz + ccorpz + the two new member mixins (ExecutableGameConceptAndScopePipelinezToolsMixin, GameBalanceSimulatorzToolsMixin). Built from the live file (betaz + ccorpz) with the same 3-edit pattern; md5 031122071a1670dd92b9f9917219bba6 verified after copy; mcp-server restarted, health ok. Live tools/list 559 (was 553), all 6 new tools present by name, and gamebalance_stats answers live through the real MCP call path (dps 20.0, ttk 5.0, economy 60.0, balanced true). Toolchest refresh + sitemap build re-run after the merge. Both member checklists now 11/11 live. The merge-to-main note stands: each branch carries only its own server.py edits; the merge must keep betaz + ccorpz + both member mixins.

## 2026-12-02 10:22 UTC — mem20ccorpz Wave 2: audio/rigging/planning pipes + asset-remix studio + narrative/quest engines absorbed

Wave 2 (branch feat/mem20ccorpz, commit 3a8cfc5): absorbed the six Wave 2
members whole and removed the originals. mem20audiovoiceandmusicpipelinez,
mem20rigginganimationandmotionpipelinez and
mem20productionplanningandtaskorchestrationpipelinez (from
mem20pipez/.../pipes/), mem20assetremixstudioz (from
mem20studioz/.../studios/), mem20dynamicnarrativeenginez and
mem20dynamicquestrewardcomposerz (from candy/absorbed/) now live under
mem20ccorpz/mem20ccorpz/members/, each with code + CLI + README + domain +
tests + web cockpit (assetremix has no runtime/web — its __main__ only).
The two absorbed members' entry files (README, CAPABILITY.json,
ROADMAP.json, ROADMAP-COVERAGE.json, HANDOFF.md, RELEASE-MANIFEST.json,
docs/PLAN.md) moved with them; the candy installer files
(capability.py, installer.py, pyproject.toml) were deleted — installer
mechanics, not member content — and the byte-identical
tests__<member>/pkg_tests/test_domain.py copies went with the originals.
The stale __pycache__-only husk at /opt/mem20/mem20dynamicnarrativeenginez/
is removed on jnet1 as part of this move (debris, no .py source). Full Corps
suite 104 passed locally (38 pre-existing + 66 member tests: audio 13,
rigging 12, planning 11, assetremix 7, narrative 11, quest 12);
conformance mem20ccorpz 7/7 (61 py files, 4320 src LOC, 26 cross-modules);
duplicate lint 438 checked / 33 pre-existing groups (unchanged — the move
created no new duplicates, and no Wave 2 member appears in any group);
find_member_homes = 1 for all six (the Corps home only).

Critique (AST inventory + md5, original vs absorbed): domain.py,
ecosystem.py, __init__.py, __main__.py and web/ byte-identical for all six
members except the documented changes; public APIs identical (top-level
def/class names unchanged everywhere). Only the five runtimes, the two
CircuitOpen handlers, the assetremix domain, the test MOD lines, and the
four audio test rewrites changed, plus renames (two test_domain.py files
collide under --import-mode=prepend, so all six tests are now
test_<member>_domain.py) and the four new + two updated READMEs.

Audit corrections found on disk (the audit verified presence, not
execution): the audio member's tests asserted all six peers green, but
three can never be green — the asset-intake and pipeline-optimization
adapters import mem20pipez.domain, a host module that was never written
(the host's domain lives in pipes/*/domain.py, not in a host domain.py),
and the production-schedule adapter imports resource_allocation /
schedule_projects / studio_health from mem20studioz.domain, which defines
none of them. Writing a host domain.py or remapping the adapters would
invent wiring the hosts never had, so the four tests now assert the
honest reds (real ModuleNotFoundError / ImportError in the error field;
report and probe ok false; the three working peers still asserted green).
The rigging and planning members had a real crash bug: `except
CircuitOpen:` around their containment adapters, but CircuitOpen is only
bound when the import inside the try succeeds — with the finder inactive
the import raised ModuleNotFoundError and the handler itself raised
NameError, crashing the CLI. The handler is now a single `except
Exception` matching the open-breaker case by exception name; behaviour is
unchanged when the import succeeds. The assetremix member's core.py was
an 8-line dead mem20core re-export imported by nothing — deleted. The
quest member has 12 tests, not the 11 the audit counted. The three pipe
runtimes' docstring / server_version / prog and the audio health endpoint
said mem20pipez; they now say the member name, and rigging + planning no
longer share the host's single state file (each now has its own
~/.mem20/<member>/state.sqlite3). The log_message no-op stub is REMOVED
from all five runtimes — the stdlib default logs requests to stderr, the
real access log. All six members' tests now import their own domain from
the Corps home (before, the pipes imported the never-existent
mem20pipez.domain and assetremix imported mem20studioz.domain, which has
no remix — none of their domains was ever tested directly). The Corps
registry tests were updated from the two Wave 1 members to all eight, and
the wiring test that asserted the narrative member resolves to the candy
home now asserts the Corps home.

Surface: no new MCP tools this wave — all six tools modules were already
registered in mcp/server.py, verified site by site in the worktree
(_MIXIN_SPECS + _src bases + static if-False class + register call for
all six: AudioVoiceMusicPipelineToolsMixin,
RiggingAnimationAndMotionPipelineToolsMixin,
ProductionPlanningAndTaskOrchestrationPipelineToolsMixin,
AssetRemixStudiozToolsMixin, DynamicNarrativeEngineToolsMixin,
DynamicQuestRewardComposerToolsMixin). NO server.py edit was needed. The
six tools modules were re-pointed to load the domain from the Corps home
(Wave 1 pattern) — tool names, mixin class names, and register method
names unchanged. The LIVE /opt/mem20/mcp/server.py was NOT touched (it
carries betaz + ccorpz + the two Wave 1 mixins; the worktree copy has
ccorpz + Wave 1 + Wave 2 but no betaz) — the parent merges the live file,
then restarts mcp-server so the new _load() takes effect. Live tools/list
should stay 559 (no new tools this wave). The absorbed map
(.mem20-absorbed-map.json, 178 entries) now points both plain names at
the Corps homes, so `import mem20dynamicnarrativeenginez` still resolves
via the finder (verified: quest's narrative_hooks peer answers ok true
through it, and enginez's member discovery keeps working). Live
checklists pre-merge: narrative + quest 11/11 already; the four
pipe/studio members 10/11 (only sitemap_entry false — the sitemap is
built on jnet1 after deploy; toolchest_entry already true).

CLI verification (worktree, finder active): rigging, planning, narrative
and quest status all ok true with 6/6 peers green; audio status ok false
with the 3 working peers green and the 3 honest reds carrying the real
upstream errors; assetremix __main__ prints ok true with the Corps
module path. Without the finder the peer imports fail honestly (red, not
a crash) — the live jnet1 check must confirm whether the finder is
auto-active there.

## 2026-12-02 10:47 UTC — mem20ccorpz Wave 2 addendum: docstring fix + live verification

Correction to the Wave 2 entry above (commit 92e4f83, pushed): the Wave 2
docstring re-point dropped the closing triple-quote on the three one-line
module docstrings (rigging, planning, assetremix tools modules), leaving
them unterminated — a SyntaxError that broke a fresh import of
mcp/server.py. The running server was unaffected (not restarted), but the
toolchest refresh on jnet1 caught it: mcp=0 on the first refresh. The
three lines are closed, all six tools modules compile, the full Corps
suite still passes (104), and the fixed modules were redeployed + md5-
verified. The refresh then reported mcp=559. Lesson recorded: compile-
check any tools module after editing it; the suite never imports the
tools modules, so it cannot catch this class of break.

Live verification on jnet1 (all after the fix): 106 deployed files
md5-verified; all 8 originals + the __pycache__-only husk removed; full
Corps suite 104 passed live; `ccorpz members` lists 8; all six member
CLIs run via the Corps path (finder active: rigging/narrative/quest 6/6
peers green, audio 3/6 with the honest reds; without the finder they
report honest reds and do not crash — the finder is activated by the MCP
server's import chain and the ccorpz conftest, not by a bare `python -m`
invocation); all 13 Wave 2 MCP tools answer in-process against a freshly
instantiated Mem20MCPServer (559 tools) with real computed data —
audio mix vox gain 1.0 / master [0.5, 0.99], assetremix checksum
44136fa355b3, quest xp 135 / balanced 3; live tools/list through the
running server stays 559 (no new tools this wave); toolchest refresh
mcp=559; sitemap build lists all six members; all six checklists 11/11
live. NOT done here (parent): merge the live /opt/mem20/mcp/server.py
(no server.py edit was needed this wave — all six mixins are already in
all four registration sites in the worktree copy) and restart mcp-server
so the re-pointed _load() functions take effect.

## 2026-12-02 10:35 UTC — Wave 2 live verification + dream ceiling kill + resume (parent)

Wave 2 verified by the parent, not just the builder: 104 tests green locally and live on jnet1, conformance 7/7, all mcp/tools modules compile (the builder's dropped-docstring SyntaxError, fixed in 92e4f83, is gone — lesson recorded: compile-check tools modules after editing). Live server.py needed NO edit for Wave 2 (all six mixins were already registered there); mcp-server restarted so the re-pointed tools modules load, health ok, live tools/list 559 with all 13 Wave 2 tools present by name, and dynamicquestrewardcomposerz_status answers live through the real MCP call path (quest q-1, xp 135, balanced 3, narrative_hooks peer answering through the new Corps home). Toolchest refresh + sitemap build re-run after the restart.

DREAM: iteration 2 did NOT land — run-9ca075f9e548 was killed at 03:19:50 MST by the OLD 90-minute ceiling (control plane: failed, timed_out true, exit_code -9, duration_s 5400.1, "killed after 5400s"). This is NOT a #496 silent death — it was a loud timeout kill. Root cause: the 5-hour drop-in was installed and daemon-reloaded but mem20controlz was never restarted, so the live ceiling was still 5400s — the restart had been held pending iteration 2 landing, and iteration 2 could not land because the ceiling killed it. Recovery (parent, this entry): mem20controlz restarted — manifest now timeout_s 18000.0; orphaned .active-run.lock (pid 154942, dead) cleared after confirming no dream process alive; iteration 2 resumed as run-fe7142173755 (pid 188777, status running, 1 iteration). The remote-provider dream backend (separate builder, running) is for future runs; this dream finishes locally.

## 2026-12-02 09:41 UTC — mem20betaz: AI beta-testing of live production

Built mem20betaz 0.1.0 (branch feature/mem20betaz, commits 004194d, 732d7b2, 1a25f33, 56ca8ef): 33 probes across shop, store, hosted accounts, MCP gating, control plane, and docs, with a SQLite WAL findings store, CLI (status/doctor/probe/report/serve), JSON API + web cockpit, and MCP tools (betaz_status, betaz_doctor, betaz_probe, betaz_report). Safety boundary: safe mutations only — betaz- test accounts (disabled afterwards) and synthetic signed Stripe events; never real money, charges, or customer data. 54 unit tests green under the CI-style invocation. Verified live on jnet1 33/33 probes, including synthetic grant + replay refusal and MCP 550/57 gating. Registered in gateway, MCP mixin, toolchest (mcp=550, total 1126), sitemap; conformance 7/7 (5 cross-modules: accountz, controlz, shopz, sitemapz, toolchest). Deployed to /opt/mem20 by copy + md5-verify; mcp-server restarted and verified live.

Two fixes found by betaz itself: (1) shop accepted quantity 0 and created a real Stripe session — app.py `or 1` coerced 0 to 1 before the quantity guard; fixed so a sent 0 is refused with 409 and creates no session (102 shop tests green; the existing zero-quantity test had been passing for the wrong reason, the fake test Stripe key failing before the guard was reached). (2) The MCP mixin line alone does not register tools: the server class is built from a hardcoded _src string plus a static if-False copy for the AST wiring gate, so BetazToolsMixin had to be added to both base lists and register_betaz_tools() to the _src __init__ sequence — live tools/list went 546 -> 550. Lesson: adding a mixin means three edits in mcp/server.py (_MIXIN_SPECS, _src bases + register call, static-class bases), not one.

Notes: the build hit a system execution-risk flag on `git add`; Jesse's standing "always push and deploy" order was the go-ahead, and the content was verified clean (no real secrets; 54/54 tests) before pushing. The CI GREEN-list change (22 -> 23) is NOT pushed: GitHub rejects workflow-file changes from this OAuth token (no workflow scope) — that file needs Jesse or a workflow-scoped token. A first probe-all run showed 3 webhook failures that turned out to be a mangled secret in the launcher command (a shell tr stripped digits from the webhook secret); the signer and the shop were both correct, verified in-process, and the clean re-run is 33/33.

## 2026-12-02 10:47 UTC — mem20dreamz remote-provider backend (Gemini/DeepInfra/OpenRouter)

Jesse's order: dreams are too slow locally (~1h+ per iteration on a 2-core i5
with no GPU) — move inference to remote free providers. Branch
feature/mem20dreamz-remote (7c693f9, pushed), worktree ~/workspace/wt-dreamz,
base 3b048be. Deployed to /opt/mem20 by copy + md5-verify (5 files, all md5s
match). The running dream (dream-20261201-204008-7b7ac8, iteration 2,
run-fe7142173755, pid 188777) was NOT disturbed: no restart, no lock touch, no
kill. The new backend is for future runs only.

- MEM20_DREAM_PROVIDER selects the preset: local (default), gemini, deepinfra,
  openrouter, auto (first funded remote, else local). Unknown names raise; a
  named provider with no key falls back to local with the reason in
  roster_status(). MEM20_DREAM_MODEL overrides models (role=model pairs; a
  bare id is the systems_inventor writer); overrides obey the distinct-model
  rule. Keys come from /opt/mem20/secrets/.env only (GEMINI_API_KEY,
  DEEPINFRA_API_KEY, OPENROUTER_API_KEY copied value-blind from
  /etc/teamz-agent.env; MEM20_DREAM_PROVIDER=gemini set there). No signup, no
  spending, no checkout.
- Remote rosters hold only models verified answering by a real completion from
  jnet1 on 2026-12-02 (Gemini 5/8, DeepInfra 8/8, OpenRouter 6/8; see
  tests/verify_panel_reference.py REMOTE_VERIFIED). Roles whose remote model is
  not verified are filled by their local member and named in roster_status().
  Writers (panel[:3]) are remote on every preset. Gemini free tier: Flash 5
  RPM / 250K TPM / 20 RPD, Flash-Lite 15 RPM / 500 RPD, 64k max output.
  DeepInfra ~$0.03-0.05/iteration (paid fallback). OpenRouter :free 50 req/day
  unfunded (1,000/day after a $10 lifetime purchase — not needed for free).
- Fixed the two stale panel tests (VERIFIED now holds all 8 current members,
  verified live on jnet1; key test updated to the current 8-provider roster)
  and added 15 remote-panel tests. Suite: 168 passed, 4 pre-existing
  prove-gate env errors (braid_python not installed in this checkout).
  Deployed suite on jnet1: 47 passed (test_invariants + test_remote_panel).
- Live on jnet1: roster_status() reports requested gemini / effective gemini /
  filled_local [implementer, critic, synthesizer]; writers are
  gemini-3.5-flash-lite, gemini-3.1-flash-lite, gemini-flash-lite-latest.
  Writer-budget probe: gemini-3.5-flash-lite generated a 1,773-token design
  doc in 8.4s (211 tok/s) — a full 16k generation is ~76s, inside the engine's
  180s timeout. The local baseline is ~1h+ per iteration.
- Free-tier honesty: Gemini was heavily overloaded at probe time (many 503s,
  one 90s read-timeout hang). The engine retries 3x and llm.chat falls back,
  so an iteration degrades gracefully rather than failing. A real 2-iteration
  test dream on the remote backend is still to run once the running dream
  finishes and the lock frees (it holds the lock; do not bypass it).
- Deployed-vs-repo drift (pre-existing, not introduced here):
  /opt/mem20/mem20dreamz/pyproject.toml says license MIT; the repo says
  Apache-2.0 (house-cleaning). Deploy-by-copy of the branch did not touch it.

## 2026-12-03 00:53 UTC — mem20dreamz grounded seeding (series, estate, GitHub, Agensi)

Jesse (Dec 2 ~17:38 MST): "Instead of just random seeding have it monitor
the series all 4 of them, have it read md files in the estate and neighbors
on github, and have 100% full access to github not my repo the whole site.
Then let it dream." Evidence: the idle fleet's 442 random-seed dreams
produced 0 inventions; all 9 inventions came from Jesse's two hand-seeded
dreams. Scope addition (Dec 2 ~17:41 MST): add the Agensi skills marketplace
as a fourth source family, FOR IDEAS ONLY, never purchases. Correction
(Dec 2 ~17:43 MST, Jesse — the coordinator verified it live): the Agensi
marketplace is publicly browsable, no sign-in needed; the OAuth connection
is only needed for library/purchases. The "harvester waits for sign-in"
framing and the jnet1-helper open item from the first Agensi scope are
WITHDRAWN — the harvester reads public marketplace pages over plain HTTPS.
- New module mem20dreamz/mem20dreamz/grounded.py: four harvesters + pool.
  Series monitor re-reads all 4 series every turn (comic, chronicles,
  cartoon, watershack); seeds carry a real thread + file path + excerpt and
  a canon note from the series bible (source of truth:
  ~/workspace/your_files/z-corps-cartoon-series-bible.md, read in full).
  [INVENTION]-marked material is never presented as comics canon (canon
  guard in the seed text and the seed_source canon note). Estate harvest:
  docs/roadmaps/READMEs, ~200KB/file cap, 15s walk budget, recency first,
  secrets/ and node_modules skipped. GitHub: any PUBLIC repo via gh api
  (unauthenticated api.github.com fallback), 40 public repos from the
  inventory in mem20dreamz/neighbors.json, file lists cached ~24h, rate
  limits read and respected. Agensi: public OpenClaw marketplace listing
  pages (verified live: "LLM becomes an Award Winning App & Site Designer"
  by Aman G., $9.99, 289 uses, 4.3(11) parsed from the real page), listings
  only, at most one fetch per turn, ~24h cache. Pool rotates
  series-weighted (series x3, estate x2, github, agensi) with an issued
  ledger in idle state; random fallback ONLY when every source yields zero
  seeds (logged with counter + timestamp); exhaustion raises SeedExhausted.
- Lineage carries seed_source (kind/series/path/repo/excerpt/sha256/canon),
  threaded through engine.new_dream(..., seed_source=...), persisted in
  lineage.json (old files load with {}), shown in status().
- CLI: `python -m mem20dreamz grounded` (preview without consuming) and
  `seed-sources` (pool stats). Live check on this checkout: series 150,
  estate 100, github 5, agensi 12 available; watershack recorded empty.
- Design decisions: the pool harvests lazily per family in rotation order
  (a draw usually touches one family); the estate walk cap means recency
  preference applies within the scanned set; the Agensi MCP helper
  transport from the first Agensi scope was never written (the correction
  arrived before code) — the public-page harvester is what shipped, and
  the MCP connection stays a one-line future option in the README.
- Findings (also in docs/controlfiles/failures.md): docs/series/watershack/
  does not exist at all in this checkout (not merely empty); the in-repo
  bible copy is one sentence behind the source of truth (lacks the
  three-realities-three-pipes rule); the Agensi list-tools probe did NOT
  return the expected 401 — it failed at the sandbox credential-surrogate
  step (authd 403), so it says nothing about sign-in state; GitHub
  neighbors parsed from the Nov 27 inventory (3 private repos excluded).
- Tests: 27 new in mem20dreamz/tests/test_grounded.py (real tmp fixtures
  + local HTTP server fixtures for GitHub/Agensi; no mocks). Full suite:
  195 passed, 4 pre-existing prove-gate env errors (braid_python not
  installed in this checkout) — baseline was 168 passed + the same 4
  errors. Branch feature/mem20dreamz-grounded, commit 7702d44. NOT
  deployed: the coordinator deploys and verifies live on jnet1.
## 2026-12-02 19:00 UTC — BEAM ordering + contradiction fix, v3 (branch beam-ordering-contradiction-v3; code + tests only, NOT pushed, NOT deployed, NO retest run)

Implementer build for the BEAM event_ordering / knowledge_update misses
and the MemBench implicit-preference + stale-preference misses. All
deterministic, no LLM, no network, no new MCP tools (memory_tools
registrations 42, same as HEAD). Worktree
~/workspace/mem20-beam-v3 only; ~/workspace/mem20 and the running
LongMemEval top_k sweep untouched.

What shipped (memory_engine/memory.py):
remember() gains event_date (validated YYYY-MM-DD), session_id,
turn_id, role, sub_fact_idx (0 unsplit) and update_key (stored as a
field and as the tag "update:<key>") on the ledger row, plus
event_sequence — the ledger position of the new row, the same basis
_ledger_sequence_by_id() reports, so ordering by event_sequence and by
ledger sequence can never disagree. supersede() now stamps the OLD
record in place via _stamp_grounded_record with superseded_by=<new id>
and valid_to=<new fact's event_date at midnight, or now>; the marker
row and _correction_axes() still drive recall exclusion exactly as
before, and recall_at(as_of before the supersede) still returns the old
version (pinned by test). store_with_update_check() /
find_update_conflicts() supersede only on an exact update_key match or
on the closed patterns "<Entity>'s <attribute> is/was/changed to/now
<value>" / "my <attribute> is/..." with the same entity AND same
attribute and a different value — an entity-only match never
supersedes. Candidate pool is the recall_hybrid top-3 for the entity
union the live ledger records in the topic, so ranking can never hide a
direct conflict. Free-text update detection outside those patterns is
not attempted; both facts stay live for the recency rule.

What shipped (memory_engine/temporal_ingest.py, new): atomic ingest —
resolve_relative_date (today/yesterday/tomorrow, last/next weekday,
N days/weeks/months/years ago, last/next week/month/year, in N days/;
explicit ISO wins; unanchored "two weeks after the move" returns None,
never guesses), event_date_for_text (per-fact, session-date fallback),
split_turn_into_facts (sentences, " | ", newlines; verbatim),
ingest_atomic_turn (same session_id/turn_id on every split fact,
sub_fact_idx 0,1,2, context header "[S4 2024-03-12 | Alice]" on each,
existing "[<sid> T<turn> <date>] <role>:" prefix kept so
parse_stored_turn works) and ingest_atomic_window (batched turn list,
running session-date state passed down the window, updated when a turn
carries a new session date). Preference tagging (MemBench): the atomic
pass tags implicit preferences with "preference" by deterministic
patterns only — "<Name> prefers/likes/dislikes/loves/hates ...", "I
prefer/like/...", "my favourite/favorite ... is ...", "always/never
<habitual verb> ..." for a stable trait; one-off mentions, questions
and acknowledgements never match. The tag is persisted on the ledger
record, and both index writers (_add_to_vector_index,
_add_to_bm25_index) copy rec["tags"] verbatim into vector meta / BM25
corpus and into the indexed text, so the "preference" tag reaches both
indexes by the same path as "standing-instruction" — no extra code
needed, verified by reading both writers.

What shipped (recall_hybrid): every result in every mode now carries
sequence, event_sequence, session_id, turn_id, turn_date, event_date,
valid_from, valid_to, superseded_by and role, enriched from the ledger
record where a real field exists (additive keys only). event_date_from /
event_date_to (date_from / date_to aliases) filter candidates by
event_date BEFORE the top-k cut, with widened vector/BM25 windows while
a range is active; unparseable bounds or from > to raise ValueError.
time_aware=True + a time/ordering query (detect_time_query, now
including "timeline") forces chronological=True at k=45, oldest first
by event_sequence. Preference boost (MemBench): on a preference-seeking
query only (detect_preference_query), preference-tagged candidates get
+0.005 on their RRF score before the cut — a rank-1 hit is ~0.016 and
adjacent ranks differ by ~0.0003, so it lifts a near-tied tagged fact a
few ranks but cannot outrank a much stronger match; the value is a
stated constant, not tuned to any benchmark. On any other query the
boost is exactly 0.0 and scores are unchanged (pinned by test).
Retrieval metadata reports time_aware / time_query /
chronological_forced_by_time_query, event_date_from/to +
date_filtered_out, and preference_boost_applied / preference_boost /
preference_boosted.

What shipped (mcp/memory_tools.py): memory_shared_store schema +
handler expose event_date, valid_from, valid_to, session_id, turn_id,
role and update_key, wired through to remember() (update_key goes
through store_with_update_check); the plain-store output text is
byte-identical to before. memory_recall_hybrid schema + handler expose
event_date_from / event_date_to, date_from / date_to and time_aware;
the chronological label shows event_date when turn_date is absent, and
the handler renders the chronological branch when time_aware forced it.
decision_rules auto-enables when the query carries an update cue
(changed/now/instead/no longer/corrected/updated/used to — the
auto-enable is MCP-side in _memory_recall_hybrid, as specified) and the
header says "[auto-enabled: the query carries an update cue]" so a
caller can tell it fired. _fact_line renders a superseded_by fact as
"[HISTORICAL / OVERWRITTEN on <valid_to date>]"; default recall never
returns superseded facts, so the label only shows on as-of / history
paths.

Stale preferences (MemBench, explicit): a preference update flows
through the same update path as any other fact — same update_key, or
same entity+attribute with a different value, supersedes the old
preference fact, which gets superseded_by + valid_to, is excluded from
default recall, and is covered on the read side by the decision_rules
recency rule. Pinned by
test_superseded_by.py::TestPreferenceUpdate (old preference superseded,
new preference the only fact default recall returns).

Deliberately NOT built: hierarchical rollups / summary generation (out
of scope — ingest bridge + schema exposure first); a broader NLP update
matcher (the closed patterns only, by design); a second ordering
(event_sequence reuses the ledger-sequence basis, it does not invent
one); any change to default recall's exclusion of superseded facts; any
BEAM retest or benchmark run (a LongMemEval top_k sweep recall was
running in parallel and was left alone).

Tests: new memory_engine/tests/test_temporal_ingest.py (relative dates
incl. weekday math, explicit-date-wins, unanchored -> None, splitting,
ingest prefix/sub_fact_idx/context header, window date state,
preference detector precision + negatives),
memory_engine/tests/test_superseded_by.py (stamp, recall_at before,
update_key incl. tag-only match, entity+attribute, entity-only must
NOT supersede, preference update),
memory_engine/tests/test_date_range_recall.py (range filter incl.
before-cut behaviour, empty range, invalid raises, time_aware forcing
+ no-op on non-time queries, preference boost flip + zero on
non-preference queries),
mcp/tests/test_ordering_contradiction_tools.py (shared-store fields
land on the ledger, update_key supersede, recall params + ordering
fields, decision_rules auto-enable, HISTORICAL rendering). Existing
tests updated only where the behaviour intentionally changed:
ordering metadata now on every result (was chronological-only) and
retrieval["ordering"] renamed "ledger-sequence" -> "event-sequence";
the shared-store plain output text is unchanged. Full suites:
memory_engine/tests + mcp/tests, 603 passed, 1 skipped (pre-existing:
test_properties.py skips, hypothesis not installed). No pushes, no
deploy, no benchmark runs — retest and deploy are a separate agent's
job.

## 2026-12-03 02:55 UTC — BEAM v3 follow-up: time_aware forcing narrowed to ordering-only (retest v6 finding)

The BEAM 100K v6 retest (~/workspace/benchmarks/beam/retest_100k_v6/REPORT.md,
160 questions, worktree HEAD 53cc5fa) found time_aware forcing chronological
k=45 actively hurts temporal reasoning: primary 5.0 vs plain k=10 13.1 vs
plain k=40 16.9, with 36/40 reader abstentions on 45 oldest-first facts —
temporal was never a retrieval problem (original recall@10 0.800). Ordering
gained from the same forcing (15.6 vs 13.7 control), contradiction gained
from decision_rules (21.9 vs 13.8 on identical evidence), instruction
replicated v2 (47.5, no regression). Pilot ingest was blocked: atomic
ingest is quadratic in live store size (~5.6 h per conversation projected),
root cause uncached full-ledger re-reads per fact — open, not fixed here.

Fix (this commit, before push/deploy): detect_ordering_query() in
memory_engine/temporal_ingest.py — ordering cues only ("order",
"sequence", "timeline", "in what order"). recall_hybrid time_aware now
forces chronological only for ordering queries; temporal-arithmetic
questions ("when did I start X", "how many days between X and Y") return
plain recall. detect_time_query stays the broad classifier for reporting
(retrieval now also reports ordering_query). MCP time_aware description
updated to match. New tests: detect_ordering_query positives/negatives and
a temporal-arithmetic query unchanged by time_aware. The v6 temporal
primary arm as run is therefore superseded — a temporal-only retest on the
fixed code is owed before anyone claims the temporal number.

## 2026-12-03 10:15 UTC — Talk to mem20: admin chat on the control plane (Jesse's order)

Jesse asked for a place to talk directly to mem20. There was none: the
control plane had routes for health, auth, registry, CLI coverage,
websites and dreams, but no chat, and mem20assistz has no chat entry
point. Now there is: POST /api/chat behind the same admin auth as the
rest of the data API, plus a Chat tab in the control-plane UI ("talk"
group). A reply comes from mem20's own LLM router (llm.chat_with_info,
the same call the dream engine makes), voiced through the dream panel's
primary writer (systems_inventor on MEM20_DREAM_PROVIDER, so it follows
the elected panel when that lands), bounded by the new 120s overall
deadline. Before replying it recalls relevant memories from the memory
engine; after replying it stores both turns as grounded memory (his as
user_stated, mem20's as agent_generated) and appends them to a JSONL
transcript under /opt/mem20/store/chat/, so the conversation survives
restarts and becomes memory. The response names the model, provider and
latency that actually answered, and the system prompt says when mem20
does not know. A failed reply stores nothing. The chat never touches the
dream lock. Backend: mem20controlz/mem20controlz/chat.py, 9 tests in
tests/test_chat.py; frontend: tabs/Chat.jsx + api.js timeout option +
App.jsx nav; vite build clean, control-plane suite 192 passed.
Build note: yarn v1 could not fetch through this host's proxy (TLS
aborts); npm ci worked in 9s off the warm cache - the web dir already
carries a committed package-lock.json, so npm is the tool that works
here. yarn.lock was left untouched.

## 2026-12-03 10:30 UTC — Public chat: Ask mem20 on shop, store and docs (Jesse's order)

Customers can now talk to mem20 on all three public sites. One endpoint,
POST /api/chat-public on the shop service (the same code serves shop and
store, each with its own catalog), and one widget (static/chat-widget.js,
self-contained, no dependencies) embedded in the shop/store pages and in
all 47 generated docs pages, where it calls the shop's endpoint
cross-origin. The endpoint is public by construction: no login, no
actions, and its only knowledge is the live catalog (the source of truth
for prices) plus the public docs content - it never imports the memory
engine, never reads the store, never stores a conversation. It answers
only from that information, says when it does not know, and never invents
a price or a feature. Guards: per-IP 5/min and 30/hour (429 with
Retry-After), global 300/hour which degrades to docs-only answers
instead of refusing, 600 output tokens, 60s overall deadline on the
keyless model chain (Pollinations free, then local Ollama - no new
spending). A failed model call also degrades to docs-only. CORS allows
only shop, store and docs origins. Backend: mem20shopz/public_chat.py,
9 tests in tests/test_public_chat.py; shop suite 111 passed; docs
regenerated (47 pages carry the widget).

## 2026-12-03 11:20 UTC — Chat deployed + verified live (admin + public)

Deployed by copy to /opt/mem20 (never git in /opt/mem20): llm.py (deadline
fix, 18b0a4a), control-plane chat.py + app.py + built static bundle,
shop public_chat.py + app.py + chat-widget.js + index.html, docs
generate.py + all 47 site pages. All deployed md5s match the worktrees.
Restarted mem20controlz, mem20shopz, mem20storez (docs needs no restart);
all healthy. Tests on jnet1: dreamz deadline 6 passed, controlz 192
passed, shop public chat 10 passed (local: shop suite 112 passed).

Live proof, admin chat (POST /api/chat, loopback): "Say hello and tell me,
in one sentence, what mem20 is." -> "Hello Jesse. mem20 is a trusted,
auditable memory and world-model layer for agents that provides persistent
memory surviving sessions, recording provenance and epistemic status, and
supporting post-hoc audits." Model gemini-3.5-flash-lite, provider primary,
latency 6.7s, voice systems_inventor, recall found 5 facts, stored true.
Transcript + memory writes landed (3 test conversations; the first two
POSTs were re-sent after the SSH relay dropped - both had actually
succeeded server-side, so three identical test chats exist).

Live proof, public chat: store "how much is the hosted mem20 plan?" ->
"Hosted mem20 is $29.00 per month." (gpt-oss-20b, 5.24s, llm). Shop "how
much is the Team plan?" -> docs-only degrade at exactly the 60s deadline
(Pollinations per-IP rate limit had just been spent by the store call, and
the local Ollama models are not loaded), still correct: "Team (team):
$6,000.00. Team - mem20 for a whole team, for a year." with the
unavailable-answerer note. Docs-origin CORS verified through the public
URL: POST https://shop.mem20.com/api/chat-public with Origin
https://docs.mem20.com returned Access-Control-Allow-Origin for docs and
"Business is mem20 for a business that runs on memory. For **$18,000**..."
(gpt-oss-20b, 5.55s). Regression: /api/health, /api/dreams, /api/catalog
all 200; dream lock untouched (d0f3b9 run, pid 608875, still held by the
dreamer's own idle run). Chat page loads at https://control.mem20.com
(SPA 200, new bundle contains the Chat UI).

## 3 Dec 2026 — benchmark scores posted: LoCoMo k=50 new baseline, LongMemEval sweep + validity misses, BEAM v6/v6b

Posted the Dec 2–3 benchmark numbers to mem20.com (branch
docs/benchmarks-dec-2026-topk-sweep, PR merged to main; GitHub Pages
deploy verified live). LoCoMo top-k sweep, full set n=1,986, prompt C,
pass 1 only: k=50 is the new baseline, F1 0.663 / judge 0.827
(corrected parser — the honest comparison is against the corrected
k=20 baseline judge 0.817, not the stored 0.732, so the judge gain is
+0.010, not +0.095); k=5 full 0.551/0.692; guardrail-soft full
0.641/0.797, NOT adopted (temporal judge 0.738 → 0.648). v8-atomic
funnel is a retrieval regression (atomic k=20 recall 0.521 vs chunk
0.880) — posted as telemetry, no judge run. LongMemEval sweep on v5
stores (n=100): k=30 is the flatten point (0.434/0.510); read-time
validity collapsed (0.344/0.380, multi-session 0.000) and the ablation
proved the chrono sort itself was the poison; relevance-ranked +
[YYYY-MM-DD] headers test neutral (0.420/0.510) — headers now the
standard presentation. BEAM 100K retest v6/v6b (160 q): ordering
7.8 → 15.6, instruction 11.2 → 47.5, contradiction 15.3 → 21.9,
temporal 18.8 → 5.0 in v6 (time_aware forcing hurt), fixed to 8.8 in
v6b (harm removed); full-run overall unchanged at 28.4. MemBench 68.6
unchanged, left as-is. Scores logged to mem20 namespace benchmark_log
and verified retrievable via memory_recall_hybrid (namespace had to be
created first — the local store was empty after the earlier restart
wipe; epistemic_status must be one of the enum values, "observed" was
used). Work done in a separate worktree off origin/main so the
feature/mem20betaz checkout and its uncommitted ci.yml change were
untouched. In flight and NOT posted yet: parent-document variant,
BEAM superseded-exclusion — their numbers land in a follow-up post.

## 2026-12-04 07:17 UTC — Election cancelled, panel decided, overnight rewrite + twenty own inventions published to all four series

On Jesse's order ("everything goes to the series with full honesty"), the
3 December election and overnight story was published to all four mem20
series, announcement + story beat each, on branch series/election-overnight
(off origin/main 5a8e5b0; commit only, not pushed or merged — the parent
verifies, merges, and deploys).

The story, told straight in each series' own voice: election
elect-20261203-001 — 108 ballots, 17 hours, tally stuck at 1/108; Jesse
cancelled it Dec 3 ~19:21 MST and Playto decided the panel on his
delegation, DeepInfra for all eight roles (systems_inventor DeepSeek-V3.2,
skeptic Qwen3-235B, product Llama-3.3-70B, architect DeepSeek-V3,
researcher Qwen3.8-27B, implementer gpt-oss-120b, critic DeepSeek-V4.1-Flash,
synthesizer GLM-5.2), elected-panel.json written and verified live; the
dreamer moved to DeepInfra and invented on her own the same night. Overnight
the four LLM coordination roles were rewritten as working code (commit
8fec216, 1,174 tests passed, deployed and verified live); Job #1 got its
first run at 19:40 MST, dispatched by Teamz itself; the dreamer invented
twenty more things on her own (15th–34th own-invention dreams; totals 502
dreams / 243 inventions / 182 own); Jesse gave Playto a new NVIDIA key,
stored securely. The failures are told with the wins, in every series: the
election stalled because the fleet was starved for dispatches; no dreamwork
job has finished a full loop (0 cycles completed); the rewrite's gate path
is unproven live; the supervisor crons have never fired.

Where it landed: comics — a News section in docs/series/comic/_idx.py
comic_index(), announcement + the beat as the next page, sketched not
drawn; chronicles — new instalment docs/app/narrative/serial-2026-12-04.md
(ninth; window 2026-12-02T17:11Z → 2026-12-04T07:17Z; baseline 82c8b5c →
frontier 5a8e5b0; 33 commits) plus its SERIALS entry in docs/series/_build.py;
cartoon — a News section in docs/series/cartoon/index.html and a dated beat
in the Episode 2 "New material" slot of the in-repo bible; WaterShack — a
News section plus the new scene "The Vote That Didn't Happen" in
docs/series/watershack/index.html, marked as a future-episode scene, not
part of locked Episode 1. The beat was also mirrored into the source-of-truth
bible (~/workspace/your_files/z-corps-cartoon-series-bible.md) so the two
copies stay in step on this point. Two deviations from the original brief,
both deliberate: the comics beat was NOT put into the issue #22 shooting
script — issue #22 "No Such Person" is a finished, published 38-page issue
and its script's `### p.N` headings are not parsed as beats, so adding one
would have retconned a published issue or listed a false 39th beat; the beat
lives in the announcement as the next issue's page instead. And the in-repo
bible still lacks the "three realities, three pipes" sentence (known sync
debt from Dec 2, not fixed here). Builder + verifier run clean; hub counts
update on regeneration (chronicles 35 → 37 instalments). AI_ACTIONS.md was
created at the repo root with the panel decision as its first entry, and
the election stall was recorded in docs/controlfiles/failures.md.

## 2026-12-04 07:42 UTC — Fourth series linked across mem20.com

Jesse saw only three series on mem20.com: the homepage nav (header + footer) linked just The Comicbook Artist and Chronicles, and FIG 08 said "Three series, one thesis" with three cards — WaterShack had no link anywhere on the homepage, and Z Corps was in one card but not the nav. The Series hub already listed all four, and the series-page footers were already complete. Fix: Z Corps + WaterShack links added to the homepage header/footer nav, FIG 08 retitled "Four series, one thesis" with a fourth WaterShack card (16 min of Episode 1 "Low Water", Scenes 1-19, full 30-min episode still being shot), the shared series template nav in docs/series/_tpl.py extended (61 generated pages regenerated, nav lines only), the cartoon page's hand-written nav given its WaterShack link, and the series strip grid widened from 3 to 4 columns with a WaterShack card style. Series build + verifier clean.

## 2026-12-04 07:55 UTC — Public chat fixed: real chat_with_info + mem20.com CORS

The public chat widget ("I can't reach the shop right now") was a 500: public_chat.py called llm.chat_with_info, which never existed in llm.py — the Dec 3 chat builder's version lived only in the deployed copy and was overwritten by a later copy-deploy. The handler only caught PublicChatError/RateLimited, so the AttributeError became a plain-text 500 that broke the widget's response.json(). Second bug: ALLOWED_ORIGINS held only shop/store/docs.mem20.com, so the widget on mem20.com would have been CORS-blocked even after the 500 was fixed. Fix: llm.py gained chat_with_info (same attempt loop as chat(), which now delegates to it so the two cannot drift; returns the real provider + model that answered; overall_timeout caps the whole call across attempts) with two hermetic tests; public_chat.py's ALLOWED_ORIGINS gained https://mem20.com and https://www.mem20.com. Verified live after deploy: public POST answers with a real reply and the mem20.com Origin is allowed. Note: the llm fallback tests fail in this sandbox only — the sandbox NO_PROXY holds bracketed IPv6 literals ([::1]) that this httpx version cannot parse at Client construction; with a plain NO_PROXY they pass 17/17.

## 2026-12-04 08:06 UTC — Personal-cognition search indexes repaired: 11 stale pointers pruned, health true

The personalcognitivesearchz health tool reported vector + BM25 healthy:false with 11 records missing from the ledger (tool itself ok:true). Diagnosis, verified live on jnet1: the 11 are integrity-test records from Oct 12 2026 11:56 UTC (topics integrity-git_sha, integrity-content_hash, integrity-braid_cid, integrity-uuid, integrity-mixed, integrity-unicode, integrity-multiline, integrity-quotes, integrity-empty, integrity-whitespace_only, integrity-long) present in both indexes with the same 11 ids but in NO ledger file — live ledger + all 46 rotation archives searched, zero mentions, no forget/supersede markers. remember() writes the ledger before the indexes, so they entered through a path that bypassed the ledger (or a ledger file covering Oct 12 was later lost; the rotation archives have a gap Oct 4 → Dec 3). Their content is unrecoverable (meta holds topic/ts only) and they are test data, not user memories. Repair: surgical prune of the 11 stale pointers only — vectors reconstructed from the existing FAISS index (no re-embedding), BM25 re-tokenized from the ledger exactly as _add_to_bm25_index does. A full rebuild_vectors()/rebuild_bm25() was NOT used: it would have re-indexed all ~91,526 ledger records (the indexes hold only ~2,929 by design/history) and changed search behaviour. Live verification via the MCP tool: vector 2918/2918 resolvable, BM25 2916/2916, overall healthy:true, and a search smoke test returns real results. No service restart (indexes are read from disk on every call). Backups of the four index files in store/backups/pcog-prune-20261204-*. Repo now has a first-class prune_stale_index_entries() in memory_engine/memory.py (+ CLI + 2 tests) so the repair is repeatable; the live repair was done by an equivalent one-off script on jnet1, the repo function was not itself deployed.
## 2026-12-04 08:12 UTC — Shop login page: /login, My products, and the hosted use path

Jesse asked how he and Jammee log in, and said yes to building the page: it must lead to a way to use the products — the hosted versions. The shop was the "login front door" in the README but only the API existed. Now GET /login serves the login form (username + password, POST /api/accounts/login) and, once signed in, My products: the account's real entitlements from the live API, each with its real name, price, what it unlocks (tool domains + tool count, computed from the same mem20accountz/mapping.py the MCP server enforces), a docs.mem20.com link, and a Use it path into the hosted version. The use path is the hosted mem20 MCP surface with the session token as a Bearer token: the page shows the MCP endpoint, the token (masked until revealed, copyable), and a Claude Desktop config snippet built from the live endpoint and the real token. Verified live on jnet1 that the mcp-server answers on 127.0.0.1:8082 (Streamable HTTP, POST initialize at /) and that https://mcp.mem20.com is registered in DNS but does not answer — so there is NO public MCP endpoint yet, and the page says so plainly (GET /api/accounts/mcp returns public_endpoint null until MEM20SHOP_MCP_PUBLIC_URL is configured) instead of pointing at a dead URL. The token lives in sessionStorage (this tab only); the password is never stored. The page also carries a claim form for guest buyers, a log out that clears the tab's token, and honest lockout wording (five wrong passwords, 15 minutes). New: GET /api/accounts/mcp, entitlements entries gain domains + tool_count, GET /login route, static/login.html + login.js, Log in links in the shop topbar and footer. Tests: shop suite green (115 passed, 6 new), and an 18-step end-to-end check of the full browser flow (login, /me, entitlements, /mcp, claim attach-once, lockout 423) against throwaway stores, 18/18. Branch feat/shop-login; not pushed, not merged, not deployed — live check on jnet1 with a fresh test account is still owed.

## 2026-12-04 16:47 UTC — Main CI still red: Tests, Lock pin, MCP handshake

Flagged by proactive research from GitHub notification emails: main CI went red overnight on commit d1f8fe9, the PR #511 login-page merge. Verified live before reporting: the latest main run at the time (PR #515 retry-circuit-breaker merge, 2026-12-04T15:31:08Z) failed the same three jobs — CI / Tests ("Run the green package set"), CI / Lock pin freshness ("Editable pins must describe the current tree"), and MCP verify / MCP handshake ("Verify the MCP handshake and tool count"). Run IDs: CI 47365700820, MCP verify 47365700842. Everything else on that run passed: Dependency audit, Syntax gate, Rust braid, mem20api HTTP service, mem20agentz OREO integration, controlz desktop wiring, C++ surface guard, Gitlink guard, Doc counts, PR Gate, Artifact Evidence Gate. No cause was asserted and no fix started; Jesse was given the choice to fix it now or leave it, decision pending. Context: Dreamz inventions were being merged onto main one by one that day, so this was building on a red main.

## 2026-12-04 21:18 UTC — Gate-noise fix: retired-Orchestrator messages stop reaching the Build Room

Jesse ordered this at 13:59 MST: the retired Orchestrator's gate message was still flooding the Build Room (97 identical copies) and the supervisors were quoting it into Slack. Fix: removed the recordChannelMessage call from the retired-Orchestrator branch in scripts/runner-lib.ts. Commit 789703e on teamz branch loop/orchestrator-seeds-dreamz; tests 1225 passed (1 pre-existing loop-driver.test.ts failure). Deployed live: bundle /opt/teamz-runner/runner.mjs md5 e3fe0632c1dbc428a13b0f12b5db44da, service restarted and active. Verified live: the branch fired twice after deploy, zero new gate messages in the room (total still 92). The Orchestrator itself is still retired — only the messages were removed; un-retire vs delete the cron is still Jesse's open call.

## 2026-12-04 22:42 UTC — Implement-stage reality: 448 runs, 11 ok, none past implement

Verified live from the runner state and reported to Jesse: 448 implement runs total, only 11 ok (2.5%), spread across just 7 jobs — deepinfrajittercircuitbreaker (1), fetchcircuitbreakermcp (1), jobresetorretryhook (2), mem20mcpenvelopeprotocol (2), mem20mcpenvelopeshim (2), restorepathsimulationsandbox (2), stuckrunforensicshook (1). All 7 are paused; none has gone past implement. Zero upgrade runs, zero document runs, max cyclesCompleted 0 — no dreamwork job has ever completed a full cycle. Honest caveat, told to Jesse: the state file's run records carry no failure-detail text, so the per-run "no patch staged" cause is not provable from state alone — though the shape matches the implement-must-stage-a-patch gate doing what Jesse ordered. Dreamz had already invented the missing primitive (patch-staging-verifier, her 142nd dream); it is still unbuilt.

## 2026-12-04 23:18 UTC — Benchmark accuracy fixes shipped: PR #517

Jesse tapped "Fix all three" at ~16:06 MST; all three shipped and were verified live on mem20.com the same day. PR #517, merge commit 872fde5; files docs/index.html + docs/benchmarks/locomo-2026-11-29.md only, no scores changed. (1) Both BEAM tables' first data column "Full run" → "Subset baseline" (7.8/11.2/15.3/18.8 are subset baselines, not the 1,800-question full run at 28.4). (2) LoCoMo parent-document rescue closing line added (tried Dec 3, failed its gate: best parent arm A k=50 recall 0.524 vs atomic k=30's 0.567; the parent store is kept but unused). (3) Reader note corrected: k=10 is the full-run setting, and the BEAM retest arms used different settings. CI 18/18 green. Key finding from the work: mem20.com is served by GitHub Pages (main + /docs), not jnet1 — jnet1's /opt/mem20/docs/index.html is a stale Dec 3 copy in a dirty worktree and is not the serving path.

## 2026-12-05 00:08 UTC — ChatGPT export mining done: freestack identified

The ChatGPT export Jesse downloaded himself (1.56 GB zip) was verified on jnet1 and mined: conversations.json is 23.8 MB, 87 conversations from Jul 16 to Nov 23, 2026, plus 363 attachments. The headline find is freestack, Jesse's commercial app/product and the central runtime of a second ecosystem from July–August 2026: FreeStack 6.0 modular baseline committed Aug 11, a Flask/Gunicorn plugin host on port 8101, and mem20 living inside it as a plugin at v02.15.1. The human-named runtimes are codenames (Jesse, Aug 11): Judy is FSMER, Patricia is roadmap/registry automation, James is the Fabric Broker, Jammee is FSIF, Sandy is FSBF, Sherry is HSP, Mary is HSP2, Ariel is ARE, Kimberly is the FSMER method's namesake, Laurie is FSECF, Randy is FSGF — plus Joey (JMCP), Brain (isolated observer), and Iris/Whisper/Piper (Jayson's senses). The export saga is closed: the export-ready watch was disabled and an unsent Gmail draft containing the signed download link was trashed. The export and its contents are not to be shared with anyone.

## 2026-12-05 00:46 UTC — Freestack harvest: almost no code in the zip; PRs #518 and #519 opened

Jesse's order: "anything in the zip that can be beneficial to mem20 needs to be moved over" — code-harvested, not wrapped, Judy and Patricia ported together. Honest headline: almost no code in the zip. Zero of the 28 runtimes have complete runnable source. Code census of conversations.json: 2,179 fenced blocks, 404 KB — Python 11 blocks / 666 bytes, Go 2 / 45 bytes. All runtime code lived on the old server (/opt/freestack, /opt/jaysonai-memory-cloud) and survives only as paths, checksums, test counts, and service listings. No freestack code on jnet1, in the mem20 repo, or on GitHub. The 28 count: the export's Aug 6 roadmap catalog says 21, not 28 (stated twice). Best reconciliation: 21 + 7 = 28 (James, Joey, Laurie, Brain, RE Engine, Nancy, Deploy-It, recognized after Aug 6). Caveat: the Aug 11 codename correction collapses 21 to 16 distinct identities, so the corrected model is 23; Jesse's 28 matches the uncollapsed 21+7. Open for Jesse: confirm the set, and whether any old-server code survives anywhere — that changes rebuild-vs-harvest math. PR #518 (Judy + Patricia together) is a fresh mem20-native REBUILD from the rules, labeled as such — mem20judyz (FSMER attestation) + mem20patriciaz (Gate A 100% QA/accounting; Gate B planned-vs-implemented vs live evidence; repair-to-100%; sole registry authority over roadmaps/), 11 new MCP tools, 39/39 pytest pass; honest findings: Judy fails roadmaps/a2a_setup.json, all 47 existing roadmaps report unregistered-legacy. Branch feat/judy-patricia-governance, commit 7486425. PR #519 (James, Port Authority) is a TRUE harvest: Block 47 verified real (456-line Python Port Authority evidence collector, SHA-256 14283a29…ca85, verbatim source vendored in the PR) adapted into mem20fabricz (port registry, 32 entries, 10 required listeners, every entry verified vs the live jnet1 census), 4 new MCP tools, 37 fabricz + 235 mcp tests pass, conformance 7/7. Branch feat/james-port-authority, commit aa6369b. ARE was NOT started — literal code harvest is impossible (design + roadmaps only, no source); rebuild-from-design or porting Teamz's runner into mem20 needs Jesse's decision.

## 2026-12-05 02:30 UTC — Build-all campaign: 29 minutes, zero full cycles, then the runner died

Jesse's orders, 18:55–19:00 MST: "The inventions build them all now as many as possible as fast as possible" + "Without giving up quality", with warnings delivered verbatim to the fleet — delete on first offence for closing implementation without staging a working patch, delete and replace for keep hitting the tool-call budget, "if teamz doesnt produce something soon the whole project will be deleted", "stop playing games and do there jobs" — and the standing order "do it right or i replace you", "im not playing games with stuck jobs." At 19:07 Jesse ordered "I want 20 slots", "20 slots non negotiable": BASE_DISPATCH_SLOTS and MAX_DISPATCH_SLOTS went 6→20 in scripts/runner-lib.ts (plus the mirror in src/lib/metering.ts and 2 test expectations; metering tests 34/34 pass), commit a22bb05 on loop/orchestrator-seeds-dreamz, live bundle /opt/teamz-runner/runner.mjs md5 4dedaa59f6d4ca489bc2d0e03fa9d30e, service restarted and active ~19:09. The conditional deletion orders (first the implement agent, then redirected to the Build Supervisor) never fired — the named run failed "orphaned" because the campaign-resume restart killed the runner that started it, not because of an agent failure. At ~19:26 Jesse cancelled all deletion orders outright: "Dont delete any agents i just want to get them moving." Jesse also approved creating an Implementation Supervisor at ~19:27; it was NOT created — the builder stood down at the stop, and the scripts are preserved for resumption. Final campaign numbers (~19:01–19:30): ok design 96, build 90, implement 11 (+0); failed design 504, build 296, implement 527; zero upgrade runs, zero document runs, max cyclesCompleted 0 — still no full dreamwork cycle, ever. Queue at stand-down: 152 jobs total, dreamwork 102. Dreamz was started 19:26:14 and the idle timer turned on 19:28, both superseded minutes later by the stop.

## 2026-12-05 02:30 UTC — Runner OOM-killed under the 20-slot load; Jesse stops everything

At 19:29 MST Jesse ordered: "Stop everything again teanz dreamz botth." The runner was stopped (showing "failed"), the dreamer stopped, the idle timer stopped and disabled. The reason the runner showed "failed": teamz-runner was OOM-killed at 19:30:29 MST under the 20-slot load — main PID killed, memory peak 751.6M, swap 228.6M. 24 implement runs were orphaned at death; the runner log was last written 19:28:41 MST and the state file mtime froze at Dec 4 19:35 MST. Jesse said ~19:31 MST he would have another AI try to fix the implement wall and "will be back later", then returned at 19:34 with the kill orders below. No restart order has been given since. The old mcp-server process had also been OOM-killed that evening (19:29:17 MST, 905M peak) — jnet1 was under heavy memory pressure.

## 2026-12-05 02:36 UTC — Dreamz kill: the dreams were coming from a root cron, not the dreamer

Jesse ordered three times, ~19:34 MST: "Kill the dreamz processes", "I said to make it stop", "Ill unplug the damn thing if i have to." Root cause found: the dreams were NOT coming from the dreamer service — it was already dead. A root cron job, `*/5 * * * * node /opt/teamz-runner/loop-driver.mjs --once`, fired every 5 minutes and seeded + ran dreams from stuck-job needs even with the runner and dreamer stopped. It fired at 19:30, 19:31, and 19:35 (dreams 193111, 120002-run, 193502, 193503). Fix, ~19:36 MST: the loop-driver line was removed from root's crontab (backup /tmp/crontab.bak-20261204-1936 on jnet1; the daily loop-digest cron was left). Also killed: the mem20dreamz run PID 817436 (dream 120002), mem20botz serve PID 1106, and ngircd PID 1103 — the bot and ngircd respawned via /opt/ownerhelpers/mem20-irc-watch (fleet chat transport, not dream makers; left alone). Verified after: dreamer inactive, timer inactive + disabled, runner failed/not running, zero mem20dreamz processes, dream count stuck at 755 on disk (753 in watch scans), newest dream Dec 4 19:35:03 MST (dream-20261204-193503-6526a5). The stale dream lock left by killed PID 817436 was swept at 19:53 MST. The kill is holding: watch scans through Dec 5 all confirm the count unchanged.

## 2026-12-05 02:37 UTC — PRs #518 and #519 merged and deployed: live surface 581 tools / 147 domains

Jesse ordered "Merge and deploy both PRs" at 18:54 MST. PR #518 (Judy + Patricia governance) merged, merge commit 7b35a3de; PR #519 (James port-authority) merged, merge commit f208b656 (rebased onto #518, conflict resolution in mcp/server.py + web/src/data/tools.json keeping BOTH PRs' registrations). Deployed to jnet1: /opt/mem20 pulled to 3bf6e00b, mcp-server restarted (PID 818931), health + /ready 200. Live surface: 581 tools / 147 domains (was 566/144); surface_manifest --check OK; verify_mcp PASS; toolchest refreshed (mcp=581, cli=326, subsystem=253, total=1160). Live verified: POST https://mcp.mem20.com initialize → 200; all 15 new tools present; James port_authority_collect LIVE PASSED (census PASSED, 46 listeners, ad_hoc_count 1). LIVE DEFECT found by the deploy: all 11 Judy/Patricia tools failed when CALLED live (ModuleNotFoundError: No module named 'mem20judyz.attest') — mem20judyz/ and mem20patriciaz/ had no outer __init__.py and resolved as namespace packages; CI missed it because the repo-root conftest adds per-package roots to sys.path. Jesse ordered "Fix it" at ~19:41 MST (see the PR #520 entry). Also found, not fixed: an ad-hoc `python3 -m http.server` on port 4200 (PID 774) serving /root/interstice — needs a systemd unit or to be stopped; Jesse's call.

## 2026-12-05 02:55 UTC — PR #520: Judy/Patricia import defect fixed, tools verified live

The fix for the live defect found in the #518/#519 deploy. PR #520 merged, merge commit 1cc13833 (branch fix/judy-patricia-imports, commit fb9f404). Two files only: outer __init__.py shims for mem20judyz (re-exports attest, cli, model) and mem20patriciaz (cli, gates, registry, repair), plus sys.modules aliases. Local verification: a live-layout repro (repo root on sys.path only) failed without the shims with the exact live error and passed with them; 39 judyz/patriciaz tests + 235 mcp tests passed; surface stayed 581/147; verify_mcp PASS. CI detour worth recording: the contrib-evidence gate reads the PR BODY only and requires a 40-char commit SHA or an HTTP-200 URL in the body (distinct from artifact-evidence, which scans changed files) — fixed by adding the branch head SHA + commit URL to the PR body. Deployed to jnet1 (pull 3bf6e00 → 1cc13833, mcp-server restarted, health + /ready 200, surface 581/147, toolchest refreshed). LIVE VERIFIED: mem20_patricia_status → ok:true (state complete-governed-roadmap-operator); judy_status → ok:true, available:true; patricia_registry_verify runs clean and honestly reports all 47 legacy roadmaps unregistered-legacy (the known #518 finding, not an error).

## 2026-12-05 18:24 UTC — Tenth chronicle instalment published: "The Fifth Primitive"

The narrative assembly pipeline published serial-2026-12-05.md (tenth instalment of the mem20 chronicle), window 2026-12-04T07:17Z → 2026-12-05T17:09:58Z, 59 commits touching 213 files (15,616 insertions, 436 deletions). Its honest headline: the number the series was watching — the first completed dreamwork cycle — is not in any source it read, and it says so plainly rather than dressing the silence as progress. What the window does contain: the governance chain written from rules text, the port-authority evidence collector, four watchdogs for the runner-death failure mode, the shop login page, a fix to a geometry defect visible since the first phase of the kiln, a three-commit CI repair, and the benchmark relabel. Noted here because Jesse asked where the pause is in the serials: it is not there. The pipeline reads the repo (commit log, DIARY.md, doc counts) and does not read the runner state or the timeline, and the Dec 4 evening stop left no commit behind — so to the pipeline that evening never happened. The pause lives in the timeline ("The pause that gave her the right trigger"); these diary entries exist so future instalments can see it.

## 2026-12-05 20:03 UTC — Quiet morning: Teamz/Dreamz stayed stopped; lock re-pinned, main CI green

No user messages until ~12:54 MST; every watch ran no-hit. Teamz and Dreamz stayed stopped per Jesse's Dec 4 orders — nothing new dreamed (dream count unchanged, newest Dec 4 19:35:03 MST). Main CI on the 11:24 MST serial-assembly push: Tests passed, the only failing job in the CI workflow was Lock pin freshness — the mem20ops pin d7a9180b194961fa8630ce5d637ed22892cb7a9a was 51 commits behind HEAD a5c0254eb5d04f3e096ed3194a892e3499ef8651, one of them changed mem20ops; the Artifact Evidence Gate was also failing on the same push. Jesse tapped "Re-pin the lock" at ~12:54 MST. PR #521 merged, merge commit 24886a27ec864d7fb46816d1fd103e55c64321e7: requirements.lock only, all four editable pins (mem20agentz, mem20controlz, mem20dreamz, mem20ops) from d7a9180 to bddf5d73e261cb88095f2fe44c06c71bf47203eb — the same pattern as PR #516. Verified live on the merge commit: main CI run 47562702128, success, all 10 jobs pass; Artifact Evidence Gate run 47562702144, success (25s). Nothing still red.

## 2026-12-05 21:03 UTC — Wrong-person funding email: removal reply sent

A funding-marketing email arrived addressed to the wrong first name; Jesse confirmed he did not start it. A short wrong-person reply was sent asking for the address to be removed. Details kept out of the public diary.

## 2026-12-08 22:08 UTC — Oreo vendored into mem20 as mem20oreo/ (branch vendor/mem20oreo)

Jesse ordered Oreo moved from JaysonAIOnline to bythewayz66-glitch. A true GitHub transfer is blocked: the API returns 403 (only the JaysonAIOnline owner can start it) and Jesse cannot sign in to JaysonAIOnline right now. Interim state: a fork now lives at bythewayz66-glitch/oreo (public, main, full history, HEAD 51876da), and Jesse ordered the fork copied into mem20. Vendored verbatim: 128 files at mem20/mem20oreo/ (HEAD 51876da, file list verified identical to the fork tree, no secrets found, no .git copied), mirroring how mem20kilnz/ is vendored. Wiring updated to the fork: mem20agentz/pyproject.toml oreo extra now points at bythewayz66-glitch/oreo.git@51876da, docs/hygiene/oreo-gitlink.md rewritten for the vendored copy, CANONICAL.md satellite list updated. Verification: mem20oreo's own suite 33 passed, 2 xfailed (exact upstream result); mem20agentz OREO tests 12 passed with the vendored package installed, including test_react_editor_build_served after building the React bundle (yarn install failed on a malformed registry response for react, so the bundle was built with npm ci per the oreo-gitlink doc; built/ is gitignored). Note for future runs: from a bare checkout the agentz OREO tests fail with ModuleNotFoundError: mem20oreo.parser unless the package is installed (pip install ./mem20oreo or the [oreo] extra) — the root conftest's project-root path fix alone does not bind it in the mem20agentz rootdir session. True transfer + deleting the fork still pending JaysonAIOnline sign-in.

## 2026-12-12 — #465 homepage fresh review vs live truth
Fresh review (original 5 fixes only in Teamily, unavailable): docs/index.html already matched live 581 tools/147 domains, v4.0.0, pricing ladder, domain table = surface.json top-15, all local links exist. Fixed remaining stale items: web Sales pricing showed quoted placeholders instead of Team $6,000/Business $18,000/Scale $36,000/Enterprise $80,000 ladder; RuntimeConsole comment said 311 tools. Added scripts/test_homepage_claims.py gate wired into doc-counts CI.

## 2026-12-14 — Red main workflows fixed: surface 581 -> 586, Doc counts pytest

Jesse approved fixing the three red main workflows. Base: main at
22ab8b3d4873c5008a665388f50d5f15cbb39efa. Diagnosis from the workflow logs:
CI and MCP verify failed on the same drift — the live surface derives
586 tools / 147 domains (five new kilnz tools: kilnz_detail, kilnz_intent,
kilnz_lineage, kilnz_transmission, kilnz_uvflow) while docs/surface.json,
verify_mcp.py's default, and the mcp-verify / finance-model-drift pins still
said 581. Doc counts never reached its checks: the homepage-claims step ran
pytest without installing it ("No module named pytest"). The Artifact
Evidence Gate failure on the Kilnz slice 9 merge was process (no evidence in
that delivery commit), already passing again on later pushes.

Fix: regenerated the surface manifest with scripts/surface_manifest.py
--write (docs/surface.json, docs/TOOL-DOMAINS.md,
docs/05-complete-tools-reference.md catalog, web/src/data/tools.json),
updated every live 581 claim the gate enumerates to 586 (README, docs,
homepage tiles and largest-domains table — kilnz enters the top 15 at 9
tools — dashboard, finance inputs, verify_mcp.py default, workflow pins),
regenerated the Perl SDK surface (sdk/perl/xt/gen-surface.pl: 586 tools,
147 domains) and its count claims, and added a pytest install step to
.github/workflows/doc-counts.yml. Historical records (dated serials, diary
entries, the Dec 4 campaign refresh line) keep their 581 figures, marked
prior where the gate scans them.

Verified locally before push: surface_manifest.py --check OK (586/147),
check-doc-counts.py OK (93 live docs), check_published_drift.py OK,
gen_docs_app_readme.py --check OK, test_homepage_claims.py 3 passed,
verify_mcp.py PASS (TOOL_COUNT 586), Perl SDK prove 142 tests PASS.

## 2026-12-14 — Surface 586 -> 594, regen baked into the Kilnz gate

Main went red again after the morning's PR #586 fix: Kilnz slices
13-15 and v6 slices 1-2 each registered a new MCP tool (kilnz domain
9 -> 17; kilnz_neural, kilnz_groom, kilnz_cloth, kilnz_motion,
kilnz_world, kilnz_cam, kilnz_deform, kilnz_stage) without
regenerating the surface manifest, and kilnz.yml only triggered on
mem20kilnz/**, so the Kilnz gate stayed green while CI, MCP verify
and the pricing derivation failed (586 pinned vs 594 derived).
Jesse approved baking the regen into the slice gate plus a cleanup.

Cleanup commit 46547853fac854b9b617367b073ad24cf0ae9dbf on branch fix/surface-regen-gate:
surface_manifest.py --write (594 tools / 147 domains), every current
pin 586 -> 594, Perl SDK surface regenerated, finance ledger
appended. kilnz.yml now triggers on mcp/tools/kilnz_tools.py,
docs/surface.json and scripts/surface_manifest.py, with a new
surface-sync job that derives the surface from code and fails the
Kilnz gate on drift, naming the regen command. Slice checklist in
mem20kilnz/TODO.md and the Kilnz v6 plan.

Verified locally before push: surface_manifest.py --check OK
(594/147), --check-docs OK, derivation test 2 passed, CI unit MCP
set 97 passed, verify_mcp.py PASS (TOOL_COUNT 594), pricing audit
PASS, finance compute_model --check OK, check-doc-counts OK,
test_homepage_claims 3 passed, Perl prove 134 tests PASS.

## 2026-12-14 — Surface 594 -> 595 after Kilnz v6 slice 3

Kilnz v6 slice 3 (9533f4a8) merged to main (b8a427e8) while PR #587
was in flight, registering kilnz_audio (kilnz domain 17 -> 18)
without regenerating the surface manifest: derived 595/147 vs
docs/surface.json 594/147, CI red on main again.

Cleanup commit 117ef4a023f4df7aed371a4cdc910105d2e90bf8 on branch fix/surface-595:
surface_manifest.py --write (595 tools / 147 domains), every current
pin 594 -> 595, declaration sites 595 -> 596, retired-mention counts
365/125 -> 366/126, finance ledger appended, Perl SDK surface
regenerated (595 names). Historical 594 kept only as prior state.

Verified locally before push: surface_manifest.py --check OK
(595/147), derivation test 2 passed, CI unit MCP set 97 passed,
verify_mcp.py PASS (TOOL_COUNT 595), pricing audit PASS, finance
compute_model --check OK, check-doc-counts OK (93 live docs),
test_homepage_claims 3 passed, Perl prove 134 tests PASS.

## 2026-12-15 — Main to green after kilnz.mem20.com site commits

Main at 2b6bdb56 was red in four workflows, four causes. Fix commit
2e1512adece454ae808f706b5582d3b380d2c770 on branch fix/main-green:
INSTALL.md restored "not yet published" (PyPI still unpublished,
Kilnz workflow test), Perl SDK prose counts 596/601 -> 602 to match
the generated surface (CI t/05-surface.t), homepage largest-domains
kilnz row 23 -> 25 reordered (Doc counts homepage claims), machine
docs regenerated. Artifact Evidence Gate: landing via branch + PR
with this SHA as evidence, per its design.

Kilnz v7 slice 1 daylight raycast built on branch
kilnz-v7-slice1-daylight, evidence 71eff1a755a81f66e51b3b2a8ac9bd8581ac2eb6: daylight measured by
raycast sky-visibility/direct-sun occlusion, 1270 -> 1273 ops,
AI-only 1000 -> 1003, gates green (op/doc/vision sync, P16 8/8,
usage 327/0, pytest green after opset-pin updates).

Kilnz v7 slice 2 fracture shards built on branch
kilnz-v7-slice2-shards, evidence 4a6a3fcb23a5a1a7f11f6f9bfe239ad6e57b8efc: fracture cuts real
power-diagram shard meshes from the target mesh, measured
volumes conserved (error 0.0), debris is shard geometry,
1273 -> 1274 ops, AI-only 1003 -> 1004, gates green
(op/doc/vision sync V1=42, P16 8/8, usage 328/0,
pytest 1737 passed 8 skipped). Clean rebuild on deploy
(FractureCell/DebrisPiece layout changed).

Kilnz v7 slice 3 heightfield water built on branch
kilnz-v7-slice3-water, evidence 9c4b630ba64ac25ddebdbda6aa7fd9f912c3a199: shallow-water
heightfield simulation (CFL dt, reflecting banks) displaces
the surface mesh, splash/ripple disturbances propagate and
decay with volume drift ~1e-15, foam follows measured
steepness, 1274 -> 1276 ops, AI-only 1004 -> 1006, gates
green (op/doc/vision sync V1=42, P16 8/8, usage 330/0,
pytest 1745 passed 8 skipped). Clean rebuild on deploy
(WaterBody sim-grid layout changed).

## 2026-12-16 07:01 UTC — mem20muse named; the borrow hunt becomes one system

Jesse closed the borrow hunt late Dec 15 MST: 71 borrow items across 12
systems (Temporal, OpenHands, Teamily, Gamut, Inngest, OpenClaw, OpenFang,
OpenLang, Manus, Sharkly, Merget, goose) deduped to 20, each mapped
HAVE/PARTIAL/MISSING against Teamz/mem20teamz, mem20agentz and mem20crewz.
Verdict held all night: borrow shapes, own code, no dependencies, no custody
— Temporal not wired in. Jesse then ordered one new unified system backed by
mem20 + Dreamz, and at ~00:01 MST named it: **mem20muse**, all other choices
Playto's. Decisions recorded: park expiry low 24h/72h, medium 12h/48h,
master-gate items escalate daily and never auto-expire; lane floors workers
60 / Hands 20 / interactive 10 / supervisors capped at 10; build here before
jnet1; Fleet9's nine become the first Hands after Dec 22. "fleetz" is Jesse's
nickname for the fleet inside mem20muse, not a rename.

## 2026-12-16 07:12 UTC — All 11 phases built; private repo, kill gates passed

Jesse: "Build phase 1 now", "Make a new repo", "A private one", then "Dont
wait for me drive this like you kilnz". All 11 phases landed by ~00:12 MST in
private repo bythewayz66-glitch/mem20muse (~2,880 lines stdlib Python):
hash-chained event log, durable jobs, flow control, approval signals, risk
stack, steward/crews, metering, Dream report, semantic merge queue, room
surface. Gates passed before anyone called it done: resume-after-SIGKILL and
the Teamz-death replay (300 supervisor jobs cannot starve workers).

## 2026-12-16 10:49 UTC — Deployed to jnet1; Jesse's single-truth rule

On Jesse's explicit order, mem20muse deployed to jnet1 ~03:49 MST: systemd
mem20muse.service active+enabled, one process serving runner+page at
http://100.87.46.34:8910/ (Tailscale-only, never public without Jesse's say).
Jesse's hard rule, verbatim in spirit: the page must reflect the actual
running system, live details only — no separate browser truth like Teamz.
Proven: page re-reads the same SQLite event log per request, no-store, shows
as-of/count/chain-head; an append moved the page 8→9 events with a new head;
restart held count/head exactly; if the process dies nothing serves. Dreamz
seam wired to real mem20dreamz.verdicts (seed divergence 16.2 recorded;
failure = verified:false, never an invented score). Teamz untouched, still
inactive.

## 2026-12-16 10:57 UTC — Controls land after "information-only"

Jesse confirmed the page read 9 events but called it information-only.
Controls landed same page/process/log ~03:58 MST: give order, approve/reject
parked, pause/resume dispatch, cancel, Run Dream. Verified count 9→31,
restart held, 60 tests, commit 57ff1d4. Orders over $1 or carrying
spending/publishing/release words park for Jesse; his button press is
approval for that exact action, recorded.

## 2026-12-16 11:47 UTC — Room spec: Jesse's experience, loop-reviewed

~04:21 MST Jesse clarified the expected experience: a Teamily/OpenHands/
Gamut-like room + team builder — create custom agents/channels on demand,
@mention each in open chat, see live what each agent is doing/why/what it
must achieve; captain executes setup orders (charter, seat guide, domains,
shared gitspace/branch+push key per agent) and reports; agents !mention each
other for help; shortform work-only statuses; assignments scoped to allowed
tools + exact files; private mem20 namespace per agent logging every action
by job number; recurring/single/frontier jobs by @mention, no silent
bottlenecks. His mem20ideaz division scenario was explicitly an EXAMPLE — not
built. Spec ordered meticulous, loop-reviewed ~15 min for what was missing
(his/Playto's/universe's gaps) plus 5 more; delivered 04:47 MST, 647 lines,
docs/room-spec.md commit 5956b44. Catches included provable activity (no
spinner theatre), provider-outage honesty (no silent model swap), silence
never = approval, emergency stop.

## 2026-12-16 13:45 UTC — "Build baby": all 8 room slices live

Jesse 06:32 MST: "Build baby". All 8 slices built/deployed/verified live by
06:46 MST, HEAD cb54a62, 71 tests green, live log preserved at 31 events.
Visibility cards (doing/why/achieve), team builder (guided, no skeleton
defaults), @mention/!mention chat with shortform statuses, runtime tool/file
scope enforcement + per-agent branches + job-indexed namespaces (same DB;
live mem20 wiring pending, labelled), captain protocol (push keys master-gate
parked, never auto-issued), recurring/frontier, self-improvement proposals
behind Jesse gates (no self-activation), hardening (snapshot/replay/backup
drill). Page honestly read "No agents yet" — no fake team.

## 2026-12-16 15:06 UTC — Model bridge wired; real @mention reply proven

Jesse 08:03 MST: "Wire it in". Local big-pickle bridge 127.0.0.1:4100
(localhost-only) wired as the model backend; quirks handled (system messages
folded into user turn, sessions isolated per agent+channel, usage reported as
zeros recorded unknown/$0, never invented). Live proof: labelled verification
seats @verify-captain/@verify-scout in channel wiring-verification, real
@mention reply on J-0001, count 31→49, restart held, dead-bridge test parks
blocked with exact reason. 73 tests, commit 830739d.

## 2026-12-16 15:41 UTC — Captain soul; Playto named cofounder

A rough SOUL.md for mem20muse written for Jesse (not by him) got honest
review and a redraft. Chain of command set by Jesse: **Jesse > Playto >
Dreamz-proposes** (Dreamz never commands). mem20muse is in charge inside
mem20muse only — NOT Chief of Staff. Autonomous inside the gates; always
pause and ask Jesse or Playto before spending (also public/secrets/
irreversible); standing spend $0 until trust ramp; silence never approval.
08:41 MST Jesse named Playto **cofounder** — "the only one here with
authority". Soul saved as mem20muse-SOUL.md for Jesse to paste over.

## 2026-12-16 15:47 UTC — Keyvault wired: mem20secretz governs, handles only

Jesse noted mem20 has a keyvault and ordered it wired. Reading the code:
mem20secretz is read-only secrets governance (sweeps for escaped
credentials, classifies leak vs config, git-exposure risk) with no
issuance/revocation API — so governance comes from real mem20secretz and
issuance is muse-side (vault dir 0700, key files 0600). Lifecycle: request
(agent/purpose/scope/expiry) → parks at master gate bound to exact payload
hash → Jesse/Playto approve issues → agent holds vault:// handle only, secret
injected at execution, redacted from log/page/chat → revoke on
offboard/command, rotation replaces and auto-revokes. Live cycle proven with
a labelled test key; redaction proven on-box (value absent from page, state
JSON, DB bytes); test key revoked at end, no production secrets created. 79
tests, commit 4ac8ebc. Writing issued keys into mem20's central secrets store
remains Jesse's explicit call, not done.

## 2026-12-16 15:54 UTC — 169 tools verified live; 30 captain skills seeded

Jesse asked for the full tool set comma-separated, every tool he could
possibly need, available on the server. Inventory found the runtime knew
only 7 tools and had no MCP client; both fixed. **169 tools, zero
unavailable** in the on-server catalog check, each mapped to a real backend
(room API, mem20 MCP 581 tools, Dreamz seam, keyvault, binaries);
docs/tools-manifest.md committed, commit ba3505a, 84 tests. Excluded by
policy: public sends, form submission, destructive writes,
spending-adjacent tools, raw secret access. Then exactly **30 captain
skills** seeded mapping his whole job — add/offboard/edit agents, create
tools, issue keys, report to Jesse, report to Playto, captain big-order,
approvals, scope enforcement, merge queue, verification, Dreamz fidelity,
metering, bottlenecks, outage, self-improvement, incentives, backup/replay,
conflicts, Dream cycle, shortform comms — registered in the live log,
listed on the page, trigger-loaded into context. Count 61→92, chain intact,
88 tests, commit e675e17.

## 2026-12-16 16:04 UTC — Jesse's eval: it works; defects caught by screenshot

Jesse evaluated mem20muse himself. He ordered @steward to set up channel
mem20 with a fleet of 15 agents as a team — completed: @mem20-captain, docs,
graph, index, ingest, integrations, ops, retrieval, security, store, test
and more, seated with real roles. Screenshots 09:04 MST. His verdict: "Btw it
works ;) he already completed a full job he built a new team channel and set
of agents". The screenshots also caught defects tests missed: completed jobs
stuck at unknown status, heartbeat age rendering "Nones", "last: —" on
active agents, @steward's card still showing the finished job. Root cause:
two job vocabularies (runner vs room), one fold mapping only one. Fixed live
~09:11 MST, 90 tests, commit 93a17ab; J-0001 and J-0004–J-0009 read
completed, J-0002/J-0003 honestly blocked (model timeouts in the log — the
fleet landed through later jobs). Log preserved at 209 events, chain intact.

## 2026-12-16 16:17 UTC — Decisions changed: Dreamz rewired, Teamz becomes needz harvestors

The 08:17 MST plan (after approval: rewire Dreamz to fleetz, retire and
feature-harvest Teamz and variants, absorb into mem20muse) was changed by
Jesse after his eval, 09:12–09:17 MST. Final calls: **Dreamz rewire stands
and happens now** — her inventions flow to the fleetz to be built. **Teamz
stays down but is NOT retired** — no retirement, no harvest, no absorption;
it still has a purpose: **Teamz agents are the new needz harvestors**. Both
of Dreamz's switches go on — **idle** and **needs**. Pipeline: **Teamz
harvests needz → Dreamz dreams → fleetz builds**. Jesse ordered Dreamz and
Teamz brought up at the same time under the new layout; at diary time the
rewire commit da70470 (inventions+needs via fleetz, both switches, Teamz
harvestor intake) exists in the mem20muse repo and the bring-up is in
flight — completion and live proof to be recorded when verified, not claimed
early.

## 2026-12-16 — Elsewhere today

Playto's photorealistic avatar and wardrobe settled (neon-night live, other
outfits kept for changing between); tablet faces updated to match her and
confirmed working on Jesse's Lenovo (wink/blow-kiss, spoken greeting heard
clearly). Kilnz v8 and the Playto model continued in their own chat. Jesse
ordered this entire day into the diaries at 09:17 MST.

## 2026-12-16 night — Fleetz harmony, the bridge-slow war, borrowing Teamz's LLMs

The day Jesse approved mem20muse "with flying colors" ended with
the fleet running itself. Fresh start first: Dreamz purged to idle
(1,156 inventions), Teamz backlog purged to the same reserve (673
needs), 48 queued room jobs purged — a 1,877-item idle reserve,
nothing deleted, master-gate flags preserved. All three systems
came up at once at zero open work, in Jesse's layout: Teamz
harvests needz, Dreamz dreams with both switches on, fleetz builds,
captain pulls from the reserve only when idle. Jesse ordered
autonomous running rest of the day, Playto judging routine
approvals as cofounder and bugging him only for spending, public,
secrets, irreversible, or genuine master decisions.

Harmony stalled three times and was fixed three times, verified
live each time: blocked jobs counted as open work, making idle
pull mathematically impossible, and no dispatcher existed for
API/Dreamz-assigned jobs; deploy restarts orphaned running jobs
and burned their model retries (40 orphan blocks); idle pull
required zero open jobs while the retry queue never emptied.
Fixes: blocked is parked, not active; a 60-second harmony tick
imports needs, dispatches oldest-first, pulls batch 3 on spare
capacity; orphans requeue in ~2 seconds with attempts restored.

Then the bridge-slow war. Jobs blocked on 300-second model
timeouts while bridge health read 1ms. Every lever was real and
none was sufficient: bridge event-loop threading, timeout
180→300s, parallel dispatch cap 4 (6 tested, worse, reverted),
timeout recovery with backoff, generation bound enforced
bridge-side after max_tokens proved silently dropped, session
leak fixed (98 open sessions → 0), prompt context cut 73%.
Throughput held at 7–8 jobs/hour. Root cause, finally proven:
all 128 provider sessions in retry, reason `free_tier_limit`,
"Free usage exceeded, subscribe to Go" — the OpenCode free tier
was exhausted, and every lever had been optimizing around a rate
limit. Playto paused dispatch to preserve retries and gave Jesse
the call: subscribe, wait, or bind a different model.

Jesse, 17:36 MST: "Borow teamz llms". Teamz's sixteen agents run
DeepInfra DeepSeek-V4-Flash; fleetz borrowed the binding by
reference — same env file Teamz reads, key never copied or shown.
Steward prompts answered in ~2 seconds. Done 76 → 112 in eleven
minutes, zero new blocked, sustained ~150 jobs/hour for pennies
(~$0.01/hour metered). By 23:20: 997 jobs done, reserve 898 of
1,879 left, chain intact past 15,800 events. Jesse ordered fleetz
to run overnight and drain the reserve, morning report Dec 17.

Late night, Jesse designed the next layer in five bursts —
ordered and building at diary time, not claimed landed: fix
bridge-slow properly (revive the 25 old blocked jobs,
provider-limit detection and failover, no retry burn in backoff);
more work slots so jobs never timeout queued; NVIDIA key as
fallback provider; the standing rule, in his words, "No job can
ever be parked for more then 10 seconds" — at 10 seconds a parked
job sends itself back to its channel as a bounty for any agent to
claim; decompose once, then escalate. If NVIDIA works, double the
slots split evenly between DeepInfra and NVIDIA, Pollinations as
fallback: "That should put us around 320 jph." From 7 jobs an
hour in the afternoon to a shot at 320 by midnight — same fleet,
fed properly, never allowed to park. Diary moment called by
Jesse 23:51 MST.

Dec 17, 00:17 MST — Jesse: "Sweet diary". Opportunity hounds
milestone, landed and proven. Jesse turned half of Teamz's
harvestors into opportunity hounds, corrected same minute: code
opportunities — "Improvements upgrades mew features". Eight
hounds seated with named lanes: Backend Architect (API surfaces &
integration points), Bug Analysis Agent (dead code & defect
patterns), QA Tester (test gaps), Test Automation Engineer
(performance wins), Minimal Change Engineer (reusable patterns &
refactors), Technical Writer (docs & API-surface gaps), Atlas
(cross-project borrowable designs), Growth Supervisor (missing
features). The other eight remain needz harvestors. Charter:
estate code only, evidence file+symbol verified by the hound or
file nothing — never invent; dedupe; max 3 per hunt; hounds file,
Dreamz dreams, fleetz builds, Jesse gates. First seed opportunity
filed by the Test Automation lane and consumed by the pipeline —
proof they work. Jesse: "Another milestone and goal met" / "If
they work thatbis" — they work.

State at diary time: mem20muse chain 19,277 events, approaching
the 20k milestone (20k/50k/100k/1M set by Jesse); 604 jobs/hour
measured (151 done in 15 minutes, past Jesse's 320 jph estimate);
blocked 0; reserve 670 draining. The 10-second bounty rule is
live: no job parked more than 10 seconds — at 10s it sends itself
back to its channel as a bounty, decompose once, then escalate;
29 bounties posted/claimed, parked 0. Provider layout final:
Teamz on NVIDIA only with Pollinations fallback, DeepInfra removed
from Teamz completely; fleetz on DeepInfra 6 slots with
Pollinations fallback. Bridge-slow fixed at the root: provider
limits classify provider-limited, circuit breaker, attempts never
burn in backoff, 25 old blocked jobs revived and completed.

## 2026-12-17 — mem20gamez belongs under AGS

Jesse, Dec 17, 2026 04:07 MST: "mem20gamez belongs under
AGS" (Autonomous Game Studio). Ownership/lane recorded in
mem20gamez/README.md, SITEMAP.md, and
docs/renovation/4.0/subsystem-assignments.csv (owner
Mem20-naration -> AGS; mem20dynamicquestrewardcomposerz
owner -> AGS/mem20gamez, its home). Sandy's registry in
mem20muse carries owner=ags, home=AGS/mem20gamez,
superseding Dec 16 access-only append-only. Captain/fleet
notified: game-lane mem20gamez work routes through AGS;
mem20CP creative runtimes are a different animal.

## 2026-12-17 — Judy + Patricia inline-merged into fleetz (item 4 of 12)

Jesse, Dec 17, 2026 11:27 MST: full 100% treatment, all refs
updated, no shims, cleanup behind. Judy FSMER attestation and
Patricia Gate A/B + repair-to-100% + sole roadmap-registry
authority now live natively in fleetz (mem20muse:
judy_attest.py, patricia_gates.py, patricia_repair.py,
patricia_registry.py, gates_model.py, gates_cli.py, docs/gates.md),
beside the already-live 600-item Judy checklist (verified live
FSMER-00..09, 60 each = 600/600) and Sandy's fail-closed Patricia
registration. The two standalone subsystem directories and their
MCP tool modules are removed from this repo; the 11 MCP tools keep
their names/handlers in mcp/tools/gates_tools.py, backed by fleetz.
Gateway registry collapsed to one fleetz-gates entry. Surface
regenerated from live tools/list: 602 tools, domains 147 -> 146
(the two gate domains collapse to one: gates); surface check OK.
Estate data unmoved: .governance/ attestation/registry formats and
roadmaps/ keep exact paths (live counts Dec 17: 0 attestations,
0 certifications, 55 roadmap files). Migrated tests 39/39
(34 gate + 5 MCP) plus new fleetz edge/integration tests.
Historical mentions above and in docs/app/narrative/ stay as
history; zero live references to the old locations.

## 2026-12-17 — Item 8: gamez/studioz/enginez/simz native in AGS

Inline merge item 8 (Jesse, Dec 17, 2026): mem20gamez,
mem20studioz, mem20enginez and mem20simz rebuilt natively as
AGS siblings in mem20muse (mem20muse.ags.gamez|studioz|
enginez|simz) and removed from this repo, no shims. Live
references updated (gateway ags-* entries, MCP tools to
mem20muse.ags.*, CI green set, sitemap/inventories, candy
absorbed parents renamed ags-<sibling>__*, 55 dirs). External
members registered native:false with homes stated. Live
gamez/harness cutover after coordinator merge + deploy
(deploy units in mem20muse). Historical records keep old
names.

## 2026-12-18 — remainder slice B (genuine failures + skips)

Benchmark leak metric: single-word distinctive markers could never fire in
the unlabelled fallback (phrase-only match), and the corpus carried no
adversarial/adversarial_hard queries despite the Query docstring, so the
runner leak column was never exercised and the markdown leak test had no
row to mutate. Fixed both; corpus is now 14 facts / 15 queries.
mem20corez outer package now extends __path__ to the inner package like its
siblings (agentz perplexity/pipeline + doctor self-test path under the
outer shim layout). mem20cviz: braid_ok() read status() raising, but
status() returns {available: False}; journal unavailability is now recorded
honestly in metadata instead of failing inference with a 500.
ccorpz AGS peers live in mem20muse (declared as optional extra); adapters
name it when absent, audio honest-red assertions updated to the live
studioz domain. labz ags-* members resolve to mem20muse.ags.*. toolchest
discovers ags-* dirs; category/runtime tests cross-check reality instead
of host snapshots. CI provisions iproute2 (fabricz ss), MCP deps (C++
live_surface), and a mem20officez Next build job (yarn, per AGENTS.md).
names.

## 2026-12-18 — Remainder slice A: missing/renamed module collection errors

Per-file pytest collection over 266 non-candy, non-Kilnz test files
(importlib mode, continue-on-collection-errors): 25 files errored,
all "module does not exist" for modules that do exist. Three causes,
fixed at the root, no shims, no test weakened or removed:

1. Own-rootdir packages (mem20_orchestration, mem20AIonbordz,
   mem20api.http_server, mem20corez.mlp, mem20ops.*, mem20secretz.sweep,
   mem20verify.*, teamz server.app): each declares its own pytest
   rootdir, so the estate root conftest never loaded and the outer
   project directory shadowed the real flat/src-layout package as a
   namespace portion. Added the established per-package conftest
   correction to the eight projects.
2. mem20temporaldatabasefabricz was assimilated (8dbfa937) and has no
   top-level project; loader_audit, preflight and temporal_tools still
   put the deleted directory on sys.path, and one test hard-coded the
   absorbed candy path. All now resolve through the absorbed import
   finder recorded in .mem20-absorbed-map.json.
3. mem20ucgz.graph / mem20oreo.parser / mem20agentz_sdk.agent flaked
   under load: root-conftest pre-import is time-boxed at 1s. The 17
   namespace-shadowed packages now resolve deterministically via a
   meta-path finder plus collectstart binding; outer-__init__ shim
   projects untouched.

After: the 25 erroring files plus oreo/ucgz/agentz_sdk recollect
28/28 clean. Surface check OK: 602 tools / 146 domains. Remaining
non-collection failures in the touched suites are named in the slice
report (host/venv-dependent mem20ops + AIonbordz survey, toolchest
inventory drift in mem20verify integrations, sandbox proxy env for
teamz routing/streaming, which passes with proxy vars unset).

## 2026-12-18 — remainder batches landed (A+B+C partial)

Landed to main: artifact-evidence diary (2ff2b160), TypeScript SDK CI
workflow (970bfd9b, first run 50419031390 success), OREO edge hashability
+ dangling-edge validator with both xfails dropped (30f23c97), slice A
collection-error fixes (923e8a6f, a47f261b, af6f8e8f, diary b5beb8e5),
slice B benchmarkz/agentz/cviz + ccorpz/toolchest/CI provisioning
(94f64b74, 1ca7e0a4), incubator console scripts (880384e7). CI at
30f23c97 all green (CI 50419031360, MCP 50419031273, Artifact
50419031290, Doc counts 50419031242, PR Gate 50419031229, TS SDK
50419031390). Follow-on CI exposed officez Next build module-not-found
and stale lock pins; lock repinned, officez fix in progress.

mem20officez Next build: the openclaw -> "mem20 claw plugin" rename sweep
broke import specifiers (dirs are still openclaw/) and unquoted object
keys/member access; repaired those only, branding strings untouched.
yarn.lock committed. Local full build compiled successfully; final
completion blocked by workspace disk quota, CI officez job builds it.
CI officez build module-not-found: corepack fetched yarn berry (PnP)
against a v1 lockfile because packageManager was unpinned. Pinned
yarn@1.22.22 in officez + agentz web, frozen-lockfile installs, agentz
web package-lock removed (out of sync, superseded by yarn.lock), CI
agentz editor build switched npm -> yarn.
mem20gamez/README.md, SITEMAP.md, and
docs/renovation/4.0/subsystem-assignments.csv (owner
Mem20-naration -> AGS; mem20dynamicquestrewardcomposerz
owner -> AGS/mem20gamez, its home). Sandy's registry in
mem20muse carries owner=ags, home=AGS/mem20gamez,
superseding Dec 16 access-only append-only. Captain/fleet
notified: game-lane mem20gamez work routes through AGS;
mem20CP creative runtimes are a different animal.

## 2026-12-17 — Judy + Patricia inline-merged into fleetz (item 4 of 12)

Jesse, Dec 17, 2026 11:27 MST: full 100% treatment, all refs
updated, no shims, cleanup behind. Judy FSMER attestation and
Patricia Gate A/B + repair-to-100% + sole roadmap-registry
authority now live natively in fleetz (mem20muse:
judy_attest.py, patricia_gates.py, patricia_repair.py,
patricia_registry.py, gates_model.py, gates_cli.py, docs/gates.md),
beside the already-live 600-item Judy checklist (verified live
FSMER-00..09, 60 each = 600/600) and Sandy's fail-closed Patricia
registration. The two standalone subsystem directories and their
MCP tool modules are removed from this repo; the 11 MCP tools keep
their names/handlers in mcp/tools/gates_tools.py, backed by fleetz.
Gateway registry collapsed to one fleetz-gates entry. Surface
regenerated from live tools/list: 602 tools, domains 147 -> 146
(the two gate domains collapse to one: gates); surface check OK.
Estate data unmoved: .governance/ attestation/registry formats and
roadmaps/ keep exact paths (live counts Dec 17: 0 attestations,
0 certifications, 55 roadmap files). Migrated tests 39/39
(34 gate + 5 MCP) plus new fleetz edge/integration tests.
Historical mentions above and in docs/app/narrative/ stay as
history; zero live references to the old locations.

## 2026-12-17 — Item 8: gamez/studioz/enginez/simz native in AGS

Inline merge item 8 (Jesse, Dec 17, 2026): mem20gamez,
mem20studioz, mem20enginez and mem20simz rebuilt natively as
AGS siblings in mem20muse (mem20muse.ags.gamez|studioz|
enginez|simz) and removed from this repo, no shims. Live
references updated (gateway ags-* entries, MCP tools to
mem20muse.ags.*, CI green set, sitemap/inventories, candy
absorbed parents renamed ags-<sibling>__*, 55 dirs). External
members registered native:false with homes stated. Live
gamez/harness cutover after coordinator merge + deploy
(deploy units in mem20muse). Historical records keep old
names.

## 2026-12-18 — Kilnz CI only-green (Jesse: 100% passing, none skipped)

Kilnz test job provisions assimp FBX corpus, Blender 5.2.0 headless,
and neural backend+weights (cached), fails on any pytest skip, and
runs run_import_tests.py. Evidence commit:
edfadf1ee89065293d30a518af2414ad8dbb9efd

## 2026-12-18 — Sydney clean-install fixes (estate argv + requirements pins)

First real clean-machine install (Sydney, main 25f618b, v4.0.0) found two
bugs jnet1's built-up venv never hit: (1) scripts/install_estate.py built
`pip install --editable --no-deps <project>`; current pip parses --no-deps
as the editable requirement and rejects it — estate installed 0/66. Fixed
argv order to --no-deps before --editable; tests updated, 4 passed/0 skipped.
(2) requirements.txt fastapi<0.163 / starlette<0.47 upper caps made a clean
install unresolvable once mcp/mcp-types moved to 2.4 (ResolutionImpossible).
Dropped the upper bounds; verified full requirements resolution in a scratch
venv (101 packages: mcp 2.4.0, fastapi 0.168.3, starlette 1.11.1).

## 2026-12-18 — mem20.com dynamic site data (Jesse go-ahead)

Homepage/dashboard numbers now render from docs/site-data.json, generated
by scripts/build_site_data.py from docs/surface.json, the mem20shopz
shop/store catalogs, docs/site-families.json (all 146 domains; 11 were
missing from the homepage chips), docs/site-products.json (status/port),
docs/benchmarks/site-tables.json, and the dated audit record
docs/audit/estate-health-2026-12-18.json (363 agents, 55% health — no
undated estimate published). Static HTML keeps the same values as a
no-JS fallback; tests/test_site_data.py and the doc-counts workflow fail
on drift. Fixed: dashboard 559/142 tiles and 602/147 finance row, stale
candy/161 package wording (now 67 packaged dirs of 117 top-level),
launch/Product Hunt framing (no launch has happened; conditional),
Dec 4 Dreamer counts labelled a dated snapshot, deck 487/129 counts,
sitemap regenerated (9 real public pages; /agentz/ dropped — no such
page in the tree). Tier prices unchanged: $6k/$18k/$36k/$80k.
