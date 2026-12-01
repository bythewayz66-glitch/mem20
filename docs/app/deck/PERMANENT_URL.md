# Permanent URL Record — mem20 Investor & Board Deck

> **Correction — 2026-11-30.** This record is rebased to `be8e502` (main head,
> 30 Nov 2026), superseding the `2ea44922` cut. The current figures are
> **546 tools / 138 domains** (up from 487 / 129; read from
> `docs/surface.json`, cross-checked against the AST catalog with 0 symmetric
> difference), **VERSION 4.0.0**, licence **Apache-2.0** (the old cover said
> MIT, copied from the stale `docs/finance/inputs.json` repo snapshot of
> 2026-10-14), **11,841 tracked files**, **0 open PRs / 31 open issues**.
> The last cut's adversarial p50 latencies were understated roughly tenfold
> (hybrid 168.5 ms → **1,694.7 ms**, rerank-off 25.6 ms → **25.4 ms**, so the
> rerank penalty is **66.7×**, not 6.6×) and are corrected from
> `benchmarks/results/latest.json` in this cut. LoCoMo has landed since the
> last cut (F1 **0.649**, 30 Nov 2026); LongMemEval v4.1 is **0.471** (29 Nov),
> MemBench **68.6** and BEAM **28.4** (both 30 Nov). The slide URLs below are
> still the `2ea44922` cut's live copies — this cut has no live copies yet;
> the coordinator deploys and re-asserts the 200s. The dated tables below
> are left as written on 2026-11-01 so the record of what was published
> then is not falsified.

> **Correction — 2026-11-07.** (Superseded by the 2026-11-30 correction
> above; kept as the record of what was published on 2026-11-07.) The
> tool-surface figure in this record and on
> slides 01, 02, 04 and 13 was **270 tools / 27 domains**. That was the live
> surface at the `2ea44922` cut; it is now **487 tools / 129 domains**, read from
> `docs/surface.json` (generated from the live JSON-RPC `tools/list` response)
> and cross-checked against the AST catalog with 0 symmetric difference. The
> slides and the deck index have been corrected in place; the dated tables
> below are left as written on 2026-11-01 so the record of what was published
> then is not falsified. `docs/TOOL-DOMAINS.md` is the authoritative mapping.

**Recorded:** 2026-11-30
**Baseline commit:** `be8e502478ccdb3f4c45646d8eccfe1c6d7c792e` (main head, 2026-11-30T17:04:04-07:00)
**Deck source (this directory):** `docs/app/deck/`
**Branch:** none — recorded against HEAD `be8e502` in the working tree (uncommitted); no new branch was created for this cut
**Supersedes:** the `2ea44922` cut recorded 2026-11-01 (1,165 commits behind)

> **Why this record was rebuilt.** The previous cut was pinned to `2ea44922`
> and three of its figures are now wrong. The tree has moved 1,165 commits:
> VERSION went 3.1.0 → 4.0.0, the surface grew 487 / 129 → 546 / 138, and
> the cover licence (MIT) was wrong — the repo is Apache-2.0. The last cut's
> adversarial p50 latencies were understated roughly tenfold (hybrid 168.5 ms
> against 1,694.7 ms measured), so the rerank penalty it quoted as 6.6× is
> really 66.7×. And the deck's "no LoCoMo result is claimed" line is now
> false: LoCoMo has landed at F1 0.649 (30 Nov 2026), with LongMemEval v4.1
> at 0.471 (29 Nov), MemBench 68.6 and BEAM 28.4 (both 30 Nov). Every figure
> below was re-read at `be8e502`, not carried over. The Nov 1 cut's "known
> gap" flag (roster commit `06fa1220…` does not exist) is dropped in this
> cut: the baseline here is verified HEAD, so the gap no longer bears on
> the deck's provenance.

Every slide below was published to permanent storage and asserted `HTTP 200`
before this record was written. These `static.teamily.ai` URLs are the live
copies; the `docs/app/deck/` files are the reviewable source.

## Slide URLs

| # | Slide title | Permanent URL | HTTP |
|---|---|---|---|
| 01 | Cover | https://static.teamily.ai/sites/bed58ebd-3d4c-4874-9214-6a02240b268d/presentations/mem20-investor-board-deck/slide_01.html | 200 |
| 02 | The rebuild — what moved | https://static.teamily.ai/sites/bed58ebd-3d4c-4874-9214-6a02240b268d/presentations/mem20-investor-board-deck/slide_02.html | 200 |
| 03 | What mem20 is | https://static.teamily.ai/sites/bed58ebd-3d4c-4874-9214-6a02240b268d/presentations/mem20-investor-board-deck/slide_03.html | 200 |
| 04 | The tool surface | https://static.teamily.ai/sites/bed58ebd-3d4c-4874-9214-6a02240b268d/presentations/mem20-investor-board-deck/slide_04.html | 200 |
| 05 | Market sizing | https://static.teamily.ai/sites/bed58ebd-3d4c-4874-9214-6a02240b268d/presentations/mem20-investor-board-deck/slide_05.html | 200 |
| 06 | The SOM arithmetic | https://static.teamily.ai/sites/bed58ebd-3d4c-4874-9214-6a02240b268d/presentations/mem20-investor-board-deck/slide_06.html | 200 |
| 07 | Business model | https://static.teamily.ai/sites/bed58ebd-3d4c-4874-9214-6a02240b268d/presentations/mem20-investor-board-deck/slide_07.html | 200 |
| 08 | The adversarial row, shown | https://static.teamily.ai/sites/bed58ebd-3d4c-4874-9214-6a02240b268d/presentations/mem20-investor-board-deck/slide_08.html | 200 |
| 09 | The rerank inversion | https://static.teamily.ai/sites/bed58ebd-3d4c-4874-9214-6a02240b268d/presentations/mem20-investor-board-deck/slide_09.html | 200 |
| 10 | Trust surface | https://static.teamily.ai/sites/bed58ebd-3d4c-4874-9214-6a02240b268d/presentations/mem20-investor-board-deck/slide_10.html | 200 |
| 11 | Our own audit findings | https://static.teamily.ai/sites/bed58ebd-3d4c-4874-9214-6a02240b268d/presentations/mem20-investor-board-deck/slide_11.html | 200 |
| 12 | The ask | https://static.teamily.ai/sites/bed58ebd-3d4c-4874-9214-6a02240b268d/presentations/mem20-investor-board-deck/slide_12.html | 200 |
| 13 | Source register | https://static.teamily.ai/sites/bed58ebd-3d4c-4874-9214-6a02240b268d/presentations/mem20-investor-board-deck/slide_13.html | 200 |

**Entry point:** slide_01.html (the deck presentation card renders the rest automatically).

> **Live-copy status at this cut (2026-11-30).** The `static.teamily.ai` URLs
> above are the `2ea44922` cut's live copies; they still serve that cut until
> the coordinator redeploys. The deck is also served at
> `https://mem20.com/app/deck/` (HTTP 200, checked 2026-11-30) — that copy
> is likewise still the `2ea44922` cut. This `be8e502` cut has no live copies
> yet and no 200s are asserted for it here.

## How the 200s were asserted

```bash
for i in 01 02 03 04 05 06 07 08 09 10 11 12 13; do
  curl -sL -o /dev/null -w "slide_$i %{http_code} %{size_download}b\n" \
    "https://static.teamily.ai/sites/bed58ebd-3d4c-4874-9214-6a02240b268d/presentations/mem20-investor-board-deck/slide_$i.html"
done
```

Result: all thirteen returned `200`. The deck is text-only (no images, no
charts), so every slide is a single self-contained HTML document with Google
Fonts as its only external asset.

## Baseline numbers used in this deck — and nothing else

| Fact | Value | Source at `be8e502478ccdb3f4c45646d8eccfe1c6d7c792e` |
|---|---|---|
| Main / baseline commit | `be8e502478ccdb3f4c45646d8eccfe1c6d7c792e` | `git rev-parse HEAD` (main) |
| Tracked files | **11,841** | `git ls-files \| wc -l` |
| VERSION | **4.0.0** | `cat VERSION` |
| Licence | **Apache-2.0** | `LICENSE` + `pyproject.toml` `license.text` |
| Tool surface | **546 tools / 138 domains** | `docs/surface.json` (live `tools/list` cross-checked vs AST catalog, 0 symmetric difference), `docs/TOOL-DOMAINS.md`, `web/src/data/tools.json` (count 546) |
| Open PRs / issues | **0 / 31** | GitHub API `pulls?state=open` + `search/issues?is:issue+is:open` (authenticated, 2026-11-30) |
| Blended ACV | **$14,000** | `docs/finance/inputs.json` → `house_numbers.blended_acv_usd` |
| TAM | **$1.28B** | `docs/finance/inputs.json` (carried input) |
| SAM | **$282M** | `docs/finance/inputs.json` (carried input) |
| SOM | **$1.68M** | `docs/finance/inputs.json` → 120 accounts × $14,000, $0 variance |
| Retrieval corpus | **2,000 records / 250 queries** | `benchmarks/results/latest.json` → `facts` 700, `simulated` 1300, `queries` 250 |
| LoCoMo F1 | **0.649** (judge 0.817) | `docs/benchmarks/locomo-2026-11-29.md` — v7prompt-C full, n=1,986, 30 Nov 2026 |
| LongMemEval F1 | **0.471** (judge 0.530) | `docs/benchmarks/longmemeval-2026-11-29.md` — v4.1, n=100, 29 Nov 2026 |
| MemBench accuracy | **68.6** | `docs/benchmarks/membench-2026-11-30.md` — overall, n=1,039, 30 Nov 2026 |
| BEAM nugget | **28.4** | `docs/benchmarks/beam-2026-11-30.md` — overall, n=1,800, 30 Nov 2026 |

No other figure was invented. Secondary numbers on the slides (churn 12%,
NRR 1.15, $1,880 hosting, 40/80/120 ramp, tier ladder, retrieval table,
trust checks, corpus scale, latency) are each attributed on-slide to
`docs/finance/inputs.json` or `benchmarks/results/latest.md`.

## What changed from the `2ea44922` cut

| Fact | At `2ea44922` | At `be8e502` | Direction |
|---|---:|---:|---|
| Commits since baseline | — | 1,165 | — |
| Tracked files | 8,536 | 11,841 | +3,305 |
| VERSION | 3.1.0 | 4.0.0 | released |
| Licence | MIT (cover) | Apache-2.0 | corrected |
| Tool surface | 487 / 129 | 546 / 138 | +59 / +9 |
| Open PRs / issues | 0 / 0 | 0 / 31 | 31 issues opened |
| Retrieval corpus | 2,000 records, 250 queries | 2,000 records, 250 queries | unchanged |
| Adversarial hit rate | 0.167–0.767 (6 modes) | 0.167–0.767 (6 modes) | unchanged |
| Adversarial p50 (hybrid) | 168.5 ms (wrong) | 1,694.7 ms | corrected ~10× |
| Adversarial p50 (rerank-off) | 25.6 ms (wrong) | 25.4 ms | corrected |
| Rerank latency penalty | 6.6× (wrong) | 66.7× | corrected |
| LoCoMo | no result claimed | F1 0.649 (30 Nov 2026) | landed |
| LongMemEval | no result claimed | F1 0.471, v4.1 (29 Nov 2026) | landed |
| MemBench | no result claimed | 68.6 (30 Nov 2026) | landed |
| BEAM | no result claimed | 28.4 (30 Nov 2026) | landed |
| `inputs.json` snapshot staleness | 1,337 files | 1,968 files | gap grew |

## What changed from the `45445f48` cut

| Fact | At `45445f48` | At `2ea44922` | Direction |
|---|---:|---:|---|
| Commits since baseline | — | 171 | — |
| Tracked files | 7,975 | 8,536 | +561 |
| VERSION | 3.0.0 | 3.1.0 | released |
| Tool surface | 270 / 27 | 270 / 27 | unchanged |
| Open PRs / issues | 10 / 5 | 0 / 0 | cleared |
| Retrieval corpus | 17 records, 13 queries | 2,000 records, 250 queries | 118× |
| Adversarial `n` | 3 | 60 | 20× |
| Adversarial hit rate | 0.000 (all 3 modes) | 0.167–0.767 (6 modes) | measured |
| `aiohttp` in requirements | absent | `requirements.txt:13` | fixed |

## Deliberately shown, not hidden

- **The rerank inversion.** Production `hybrid` (reranker on) scores `0.167`
  adversarial hit rate at `1694.7 ms` p50. The same path with the reranker off
  scores `0.650` at `25.4 ms`. We are paying 66.7× latency for a 48-point
  regression. Slide 09. This is the most useful number in the report and it
  does not flatter the product. (The last cut quoted 168.5 ms / 25.6 ms /
  6.6× — those latencies were wrong and are corrected in this cut.)
- **That inversion is our reading, not the harness's claim.** The report's
  `trust.rerank_off_comparison` field is `null`; `hybrid-rerank-off` is scored
  as a standalone mode, not as an A/B. `rerank_off_note` says so explicitly.
  Slide 09 states this rather than presenting the contrast as a harness result.
- **Leak rate `0.000` on every row** — the system fails closed rather than
  answering from a stale record.
- **Not comparable to Mem0 92.5 / 94.4 or Zep 94.8** — different corpora, two
  of three private or vendor-defined, different metrics. Nothing here
  reproduces or refutes them. The LoCoMo / LongMemEval / MemBench / BEAM
  figures in this cut are mem20-only scores on the public benchmarks
  (DeepSeek reader/judge, not the papers' official judges) and are not a
  ranking against any other system.
- **LoCoMo has landed since the last cut.** F1 **0.649** (v7prompt-C full,
  judge 0.817 corrected, recall@20 0.880, n=1,986, 30 Nov 2026). LongMemEval
  v4.1 is F1 **0.471** (judge 0.530, n=100, 29 Nov 2026); the v5 re-ingest
  was still running when this cut was recorded, so no v5 score is claimed.
  MemBench **68.6** (n=1,039) and BEAM **28.4** (n=1,800), both 30 Nov 2026.
  Slide 10.
- **`docs/finance/inputs.json` records `tracked_files: 9873`** against a
  measured **11,841** — stale by 1,968. The gap grew from 1,337 only because
  the tree grew, not because the file was corrected. Its `repo_state`
  licence (`MIT`, captured 2026-10-14) is likewise stale: the repo is
  Apache-2.0. Slide 11, finding 01.
- **`lie_status` is registered twice** (`mcp/tools/lie_tools.py:74` and
  `:82`); the surface still exposes 546 tools. Recorded in
  `docs/ops/tool-count-270-27.md` as a deliberate, scheduled fix — removing it
  changes the exposed schema.
- **The trust table has no refusal-behaviour row.** The retrieval table does
  score an unanswerable kind (`n=20` per mode, `0.000` everywhere — the
  control holds), and contradiction is scored at `n=40`, but nothing on the
  trust table itself measures refusal behaviour — the product claim. Slide 11,
  finding 03.

## Closed since the `2ea44922` cut

- **The p50 latencies are corrected.** The last cut's slide 08 / 09 latencies
  (hybrid 168.5 ms, bm25 5.2 ms, vector 18.5 ms, keyword 173.5 ms,
  rerank-off 25.6 ms) did not match `benchmarks/results/latest.json`; the
  deck now reports the JSON's medians (1,694.7 / 102.0 / 203.5 / 1,800.1 /
  25.4 ms). Hit rates and MRRs were already right and are unchanged.
- **The licence is corrected.** MIT → Apache-2.0, per `LICENSE` and
  `pyproject.toml`. The wrong value came from the stale
  `docs/finance/inputs.json` repo snapshot (captured 2026-10-14); that file
  itself is untouched by this cut and still says MIT.
- **External benchmarks have landed.** LoCoMo, LongMemEval, MemBench and BEAM
  all have mem20-only scores dated 29–30 Nov 2026 (see the baseline table).
  The "no LoCoMo result is claimed" line is gone from slide 10.

## Closed since the previous cut

- **`aiohttp` is now declared.** `requirements.txt:13` pins `aiohttp>=3.14.5`,
  with a comment naming `mcp/tools/a2a_tools.py:19` as the module-scope
  importer. The clean-install boot defect the last deck raised is fixed.
- **The adversarial class is properly sized.** `n=3` → `n=60` on a
  2,000-record corpus. The `0.000` the last deck led with is gone from every
  real mode; it survives only on the `constant` baseline, where it belongs.

## Files in this directory

```
docs/app/deck/
  PERMANENT_URL.md   this record
  index.html         deck index: slide list, claims, sources, verification table
  slides/slide_01.html ... slide_13.html    the 13 slide documents
```
