# LongMemEval vs mem20 — 2026-11-29

Public memory benchmark, run against mem20 v4.0.0. Our numbers only.
Full protocol, raw recall and scored rows are kept with the benchmark run;
this file is the mem20-only record for the website.

## Sample — stratified subset, not the full 500

**100 questions, 20 per ability**, complete histories (no history ever
truncated), systematic every-k-th selection within each ability in
dataset order. The full 500 was not feasible in one pass: mem20's
`remember()` rebuilds the whole FAISS/BM25/graph index on every write,
so a full ingest was projected at ~25 hours serial. Per-ability n=20
gives wide confidence intervals (±~11% at 95% for a proportion near
0.5). Dataset: LongMemEval S, cleaned release (Sep 2025), 500
questions, ~48 sessions / ~494 turns per history. Ingest: 100/100
histories, all turns, zero store failures, ~2h36m wall (2 parallel
shards, including one runtime restart + resume from state files).

## Scores — mem20 + DeepSeek V4 Flash reader (v2, final)

Reader: `deepseek-ai/DeepSeek-V4-Flash-0731` via DeepInfra, answering
from the retrieved top-10 facts only (each fact labelled with its
session date; question date given). Judge: the same DeepSeek model on
answered predictions only; abstentions decided deterministically (see
"Judge bug found and fixed"). **The judge is DeepSeek, NOT the official
GPT-4o judge** — do not compare the judge column 1:1 with paper
numbers. F1 is the same normalized Porter-stemmed F1 as LoCoMo.

| ability | n | F1 | judge | session recall@10 | turn recall@10 | has_answer |
|---|---|---|---|---|---|---|
| information extraction | 20 | 0.353 | 0.400 | 0.850 | 0.450 | 0.400 |
| multi-session reasoning | 20 | 0.108 | 0.100 | 0.812 | 0.515 | 0.100 |
| temporal reasoning | 20 | 0.115 | 0.150 | 0.863 | 0.675 | 0.100 |
| knowledge update | 20 | 0.489 | 0.600 | 1.000 | 0.850 | 0.600 |
| abstention | 20 | 0.850 | 0.850 | 0.675 | 0.850 | — |
| **OVERALL** | **100** | **0.383** | **0.420** | **0.840** | **0.668** | **0.300** |

Overall excluding abstention (n=80): F1 **0.267**, judge **0.338**.
Retrieval: mean recall latency 0.169s, 10.00 facts/question,
0 empty recalls. The extractive sentence-picker (no LLM) scored F1
0.076 overall and is retained as a comparison column only — it cannot
do date arithmetic, combine facts, or infer an answer that is not
stated verbatim.

## Judge bug found and fixed (v1 → v2)

The v1 reader/judge run is superseded and preserved as an audit trail.
Its LLM judge was asked to rule on abstentions too, and it
systematically marked "I don't know" correct against answerable golds
— 11/19 times on temporal alone. v1's headline judge accuracy, 0.560,
was inflated by 20 false YES verdicts; audit-corrected v1 judge
accuracy is **0.36**. v2 fixes it two ways: (1) abstention verdicts
are deterministic — an abstention is correct iff the gold is an
abstention gold, no LLM call; the LLM judge only sees answered
predictions. (2) The reader now sees each fact's session date plus
the question date — v1 stripped the date prefix, which made temporal
questions unanswerable by construction (the reader abstained on 19/20
temporal). v2 overall judge **0.420** is clean: zero false
abstention-YES in any ability.

## What mem20 did well

- **Retrieval is fast and broad.** 0.169s mean latency, 10/10 facts
  every question, session recall@10 0.840 overall and 1.000 on
  knowledge update. Evidence sessions are usually found.
- **Abstention discipline.** With a real LLM reader, mem20's retrieved
  context lets the reader correctly abstain on 17/20 abstention
  questions (vs 4/20 for the extractive reader) — the "I don't know"
  behaviour works when the evidence really is absent.
- **Knowledge update is the strongest ability.** Judge 0.600,
  session recall 1.000, turn recall 0.850 — once the reader could
  see dates, it picked the updated value over the stale one in most
  cases (e.g. mortgage pre-approval "$400,000" over the stale
  "$350,000").
- **Ingest is reliable at this scale.** 100/100 histories, zero
  store failures, resumable across a runtime restart.

## What mem20 did badly

- **Multi-session reasoning is the weakest ability** (judge 0.100,
  F1 0.108): counting and adding up across sessions needs more than
  10 facts — turn recall 0.515 means half the countable items never
  reach the reader. k=10 is too small for aggregation questions.
- **Temporal reasoning stays weak even with dates** (judge 0.150):
  the reader still abstains on 15/20 — date arithmetic from 10 short
  facts is unreliable, and one answered case computed the wrong
  difference ("24 days ago" vs gold "19 days ago").
- **has_answer 0.300 overall** — the gold string is in the retrieved
  facts only 30% of the time (information extraction 0.400,
  multi-session 0.100, temporal 0.100). Part genuine retrieval miss,
  part the 500-char truncation (see defects), part golds that are
  computed, not quoted (only 29.1% of temporal golds appear verbatim
  anywhere in the evidence turns).

## Defects found in mem20 during this run

1. **`memory_import` is a dead end for retrieval.** It appends to
   `memories.json` only — no ledger, no FAISS, no BM25 — and
   `memory_recall_hybrid` returns "No hybrid matches" for imported
   facts. There is no bulk ingest path in mem20.
2. **500-char recall truncation bites on real values.** A mortgage
   pre-approval "$400,000" was stored as "$400,0" — the ingest-side
   500-char cap cut the number mid-value. Evidence turns average
   1,206 chars (median 549), so the reader only ever sees the first
   500 chars of any turn.
3. **Scorer bug found on the pilot (fixed in the harness):**
   `has_answer` tokenization did not strip punctuation, so a gold
   string followed by a comma never matched. The same bug exists in
   the LoCoMo scorer and may have understated LoCoMo's has_answer.
4. Carried over from LoCoMo: ledger rotation at 2,000 lines breaks
   the store (mem20 #476 — **FIXED during this run, Nov 29,
   mem20 e1bdd86**: limit 2,000 → 20,000 AND `_load_ledger` now reads
   archives; deployed to jnet1, verified live, issue closed); MCP
   tools return failures as plain text with `is_error=false`
   (mem20 #477, still open).
5. **Judge lesson (harness, not mem20):** an LLM judge asked to rule
   on abstentions will mark "I don't know" correct against
   answerable golds. Abstention verdicts must be deterministic; the
   LLM judge should only see answered predictions.

## Logged in mem20

Namespace **`benchmark_log`** (the LoCoMo benchmark-log store, reused),
owner `locomo-benchmark-runner`, tags `longmemeval,<section>`: protocol,
scores, comparison, defects, judge-fix. Verified retrievable via
`memory_recall_hybrid`.

## Update — 29 Nov 2026 (same day): abstention to 19/20, multi-session to 7/20

**Abstention (reader v3 / v3.1).** The best ability in the first run was abstention
(17/20), so the follow-up pushed it toward 20/20 without re-ingesting. v3 got 20/20
on abstention but broke everything else (overall LLM F1 excl. abstention 0.054, down
from 0.267) by answering too strictly. v3.1 recovered the balance: abstention
**19/20**, overall judge 0.410, overall LLM F1 0.381. The one failure is a role-title
substitution ("4" for a Software Engineer Manager when the facts say Senior Software
Engineer). A scorer bug was fixed along the way (`is_abstention_gold` strips a leading
"0. ").

**Multi-session reasoning (reader v4 / v4.1 at k=30).** Diagnosis: a retrieval failure,
not a reader failure — at k=10, session recall was 0.813 but turn recall only 0.515,
and the golds are computed sums/counts, almost never quoted. Recall re-run at k=20
then k=30 (same stores, no re-ingest): turn recall 0.515 → 0.790. Reader v4.1 adds an
aggregation instruction to v3.1's prompt (list each item/amount, then add them; a
computed total IS the answer when every component is present). Filed full-run result:
multi-session **7/20** (6/20 in the multi-only run — DeepInfra at temperature 0 is not
bit-deterministic; treat it as 6–7/20), overall judge **0.530**, overall LLM F1
**0.471**, abstention still 19/20. Per-ability LLM F1: extraction 0.375, multi-session
0.278, temporal 0.170, knowledge update 0.582, abstention 0.950. Retrieval at k=30:
session recall 0.933, turn recall 0.762.

**Still open:** the LongMemEval harness loader still chops turns at 500 chars on
ingest (evidence turns average 1,206 chars), so a re-ingest with the 5000 cap is still
needed before mem20 #480 can close.

## Update — 30 Nov 2026: v5 re-ingest with the 5000 cap (scores went slightly down)

**What changed.** All 100 histories were re-ingested from scratch into fresh
stores (`mem20-store-5000-*`) with the loader cap raised from 500 to 5000, so
every history is complete. Then the exact same pipeline as the v4.1 baseline
was re-run: recall at k=30, the same v4.1 reader (DeepSeek-V4-Flash-0731 via
DeepInfra, temp 0), and the same scorer. Ingest took Nov 29–30 and survived
fourteen VM reboots; the final history finished 19:33 MST Nov 30. Judge is
the same DeepSeek model as the baseline, **not the official GPT-4o judge** —
these numbers are comparable to v4.1 and to each other, but not directly to
the official LongMemEval leaderboard.

| | v4.1 baseline | v5 (5000 cap) |
|---|---|---|
| Overall judge | 0.530 | **0.510** |
| Overall LLM F1 | 0.471 | **0.434** |
| Information extraction (judge) | 0.450 | 0.450 |
| Multi-session reasoning (judge) | 0.350 (7/20) | 0.250 (5/20) |
| Temporal reasoning (judge) | 0.150 (3/20) | 0.200 (4/20) |
| Knowledge update (judge) | 0.750 (15/20) | 0.700 (14/20) |
| Abstention (judge) | 0.950 (19/20) | 0.950 (19/20) |
| Retrieval session recall | 0.933 | 0.926 |
| Retrieval turn recall | 0.762 | 0.712 |
| Retrieval has_answer | 0.350 (35/100) | 0.260 (26/100) |

Per-ability LLM F1 in v5: information extraction 0.358, multi-session
reasoning 0.185, temporal reasoning 0.192, knowledge update 0.486,
abstention 0.950. Overall LLM F1 excluding abstention: 0.305.

**The honest conclusion: raising the cap did not help.** The score went
slightly *down* — judge 0.51 against 0.53, F1 0.43 against 0.47. Most
per-ability moves are within noise for 20 questions each (the multi-session
number alone wobbles by ±1/20 between identical runs), but nothing moved up
in a way that matters, and retrieval actually found the answer in fewer
questions (26 of 100, against 35). **The bottleneck is the reader, not how
much is stored.** Giving the same reader the same 30 retrieved facts from
bigger, complete stores changed nothing — so the next lever is the reader
itself (better prompting, better use of the retrieved facts), not more
storage or a higher cap.

**Status:** mem20 issue **#480 stays open** — Jesse decides next steps after
seeing these numbers. The v5 numbers are posted here alongside the v4.1
baseline, not instead of it.

## Update — 2–3 Dec 2026: top-k sweep (k=5 / 30 / 50) and read-time validity — two misses, reported as misses

**What the sweep tested.** One lever at a time on the v5 stores
(cap-5000, complete histories), same 100 questions (20 per ability),
same v4.1 reader (aggregation prompt) and scorer, DeepSeek V4 Flash
reader + judge (the same model as the baseline, **not the official
GPT-4o judge** — these numbers are comparable to v4.1 and to each other,
but not directly to the official LongMemEval leaderboard). Recall at
k=5, k=30 (the v5 baseline), k=50; then a read-time validity variant at
k=30 (chronological sort by ledger position + decision_rules recency
rule + contradiction annotation over retrieved facts only, no
re-ingest), then an ablation of that variant with the rules stripped.
Full write-up: `~/workspace/benchmarks/topk-sweep-2026-12-02/REPORT.md`.

| | v4.1 baseline | v5 k=5 | v5 k=30 | v5 k=50 | validity k=30 | ablation k=30 | headers k=30 |
|---|---|---|---|---|---|---|---|
| Overall judge | 0.530 | 0.380 | **0.510** | 0.490 | 0.380 | 0.380 | 0.510 |
| Overall LLM F1 | 0.471 | 0.343 | **0.434** | 0.440 | 0.344 | 0.348 | 0.420 |
| Information extraction (judge) | 0.450 | 0.300 | 0.450 | 0.450 | 0.450 | 0.450 | 0.450 |
| Multi-session reasoning (judge) | 0.350 | 0.100 | 0.250 | 0.250 | 0.000 | 0.050 | 0.300 |
| Temporal reasoning (judge) | 0.150 | 0.150 | 0.200 | 0.250 | 0.050 | 0.050 | 0.200 |
| Knowledge update (judge) | 0.750 | 0.400 | 0.700 | 0.550 | 0.400 | 0.400 | 0.650 |
| Abstention (judge) | 0.950 | 0.950 | 0.950 | 0.950 | 1.000 | 0.950 | 0.950 |
| Retrieval session recall | 0.933 | 0.726 | 0.926 | 0.978 | — | — | 0.926 (same set as k=30) |
| Retrieval turn recall | 0.762 | 0.564 | 0.712 | 0.796 | — | — | 0.712 (same set as k=30) |
| Retrieval has_answer | 0.350 (35/100) | 0.210 (21/100) | 0.260 (26/100) | 0.310 (31/100) | — | — | 0.260 (26/100) |

Per-ability LLM F1: k=5 — information extraction 0.258,
multi-session 0.108, temporal 0.090, knowledge update 0.306; k=30 —
0.358 / 0.185 / 0.192 / 0.486; k=50 — 0.353 / 0.233 / 0.203 / 0.461;
validity — 0.370 / 0.000 / 0.021 / 0.331; ablation — 0.358 / 0.083 /
0.061 / 0.286; headers — 0.347 / 0.199 / 0.133 / 0.472. Abstention F1 is 0.950 in every run except validity
(1.000). Overall LLM F1 excluding abstention: k=30 0.305, k=50 0.324,
validity 0.181, ablation 0.185, headers 0.288.

**The headers test — neutral, and it clears the sort.** Relevance-ranked
retrieval (the normal hybrid order, NOT chrono-sorted) with explicit
`[YYYY-MM-DD]` inline date headers on every fact, same k=30 retrieval
set as the v5 baseline (session recall 0.926, turn recall 0.712,
has_answer 26/100 — identical): judge **0.510**, F1 0.420. Judge
identical to baseline, F1 −0.014 (noise). Multi-session judge 0.300
(best of the v5 runs), knowledge-update 0.650, temporal 0.200. Miss
split: 51 correct, 31 retrieval / 17 synthesis / 1 abstention failure
— retrieval misses unchanged from baseline, synthesis down by one.
Verdict: the chrono collapse (0.380) did **not** reproduce under
relevance order, so the sort — not the dates — was the poison; but the
headers recover nothing beyond baseline. `[YYYY-MM-DD]` inline headers
are recorded as the standard fact-date presentation going forward
(cost: nothing, it is a presentation change), not as a score lever.

**The honest read — k=30 is the flatten point, and the validity run is
a miss.** Raising k from 30 to 50 buys +0.006 F1 and loses 0.020 judge;
knowledge-update judge falls 0.700 → 0.550, because without
chronological ordering or a recency rule the extra 20 turns drag
stale, pre-update turns into the prompt and the reader hedges or picks
the older value. At k=5 the misses are retrieval (13–16 of 20 per
ability). The v5 stores did not help either: session recall 0.926 and
turn recall 0.712 at k=30, yet the gold answer is in the retrieved
context only 26 times in 100 — 5,000-char turns dilute both the
retrieval match and the reader's attention, which is the same finding
that motivated the atomic-fact work on LoCoMo.

**The validity variant collapsed — and the ablation proved why.**
Chronological sort + decision_rules at k=30 scored judge 0.380,
multi-session 0.000 (0 of 20), temporal 0.050, knowledge-update 0.400.
Abstention hit 1.000 only because the reader said "I don't know" to
nearly everything answerable. The ablation removed the superseded
markers and the strict-abstention rule and kept the chronological sort
— and nothing changed (judge 0.380 → 0.380, multi-session 0.000 →
0.050, temporal unchanged). The collapse **was the chronological sort
itself**: it buries high-relevance hits in the middle of 30 turns
instead of near the top or bottom of the context window, and the reader
gives up. Chronological reordering is dead as a read-time lever unless
a later variant proves otherwise. The next test is relevance-ranked
retrieval with explicit `[YYYY-MM-DD]` inline date headers, not
reordering.

**The miss split — where the 53.0 ceiling lives.** Correct / retrieval
miss / synthesis miss / abstention failure, out of 100: v4.1 baseline
53 / 23 / 23 / 1; v5 k=30 51 / 30 / 18 / 1; validity 38 / 31 / 31 / 0;
ablation 38 / 31 / 30 / 1. The v4.1 → v5 loss is a **retrieval** loss
(23 → 30, multi-session 7 → 11) — that validates atomic facts and
multi-query decomposition (splitting a multi-session question into
sub-queries per entity/event before retrieval). The validity collapse
is a **synthesis** collapse (18 → 31, knowledge-update 4 → 10) — that
points to parent-document expansion or query-focused fact extraction,
not more prompt rules. Information extraction is identical in every
run (9 correct, 8 retrieval / 3 synthesis): that ability is not moving
at all.

**What is next.** LongMemEval default stays k=30 (45–50 only on
multi-session or chronological routes). The relevance-ranked +
`[YYYY-MM-DD]` headers test is done and neutral (above) — headers are
now the standard presentation, not a lever. Still running: the
parent-document variant from the LoCoMo side; multi-query
decomposition for multi-session questions. The v8-atomic funnel result
on LoCoMo (retrieval regression, no judge run) is the caution that the
atomic store alone does not fix retrieval — see the LoCoMo report.

Cost: validity annotation $0.0154 (100 questions). The k=5/k=30/k=50
readers are small DeepInfra runs (100 questions each); totals were not
summed separately from the sweep's LoCoMo spend. Scores logged to
mem20 namespace `benchmark_log` and verified retrievable.
