# mem20 DIARY

Traceability log: what changed, when, and the evidence for it.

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

## 2026-11-29 01:57 UTC — Z Corps Episode 1 v2 cut swapped in (playable)

The 18 MB episode-01.mp4 live on mem20.com/series/cartoon/ was a truncated
encode (ffprobe: moov atom not found) and could not play. Replaced it in
place with the verified v2 cut: 1320.07s, 640x360 h264 + AAC, 84,090,504
bytes, faststart, sha256
231e1ad0a361c155b50812c36f74451f73ddbba9d78168e4b7e0c07d23f5b349. Download label
updated 18 MB -> 84 MB to match. Jesse ordered the swap directly Nov 28,
2026 (Reviewer approval bypassed on his order); closes mem20 #472. Evidence
for the swap commit: e33359914b38c035b52fbb65d45acff4f43b7f53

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
