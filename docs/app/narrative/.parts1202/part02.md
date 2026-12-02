There is a third thing in that entry that deserves to be kept, because it is a refusal. The entry says: *"jnet1 sync intentionally NOT done here — syncing /opt/mem20 now would also ship the BEAM Fix A/B engine changes sitting beneath this commit, and that deploy belongs to the BEAM coordinator."* That is a deploy that was deliberately not performed, by an agent that had the ability to perform it, because performing it would have shipped someone else's unreviewed work. It was overruled later the same day — the entry records *"Jesse: 'go ahead and fix it' — overruled the BEAM-coordinator deferral"* — but the refusal itself is the correct default, and the overrule is a human decision, not a defect. The series keeps refusals, and this is one.

### 3.3 The diary backfill, and the arithmetic it changed

`8a5d3bd6` backfilled `DIARY.md` from 2026-08-28 to 2026-11-29, 42 entries. The seventh instalment's surviving part 1 has a section on this, and its observation is worth carrying forward because it is a correction of a kind the series cares about: a backfilled record and a contemporaneous record look identical once they are in the same file. The commit subject preserves the distinction — "backfill", "42 entries", the date range — and the file itself does not. If the diary is going to be cited as evidence, and this serial cites it constantly, then the entries that were reconstructed three months later should say so in the entry, not only in the commit that added them.

The arithmetic point is sharper. Before `8a5d3bd6`, a diary entry that said "42 entries" would have been a count of the file. After it, the file has fifty-four, and the commit subject still says forty-two, because forty-two is what was added. Both numbers are correct and they are about different things. That is exactly the class of ambiguity `PROOF.md`'s rule — *"a partial pass is not a clean pass"* — exists to prevent, and it is the same class of ambiguity as the `/5` versus `/13` in section 2. The repository is full of numbers that are correct about a scope nobody wrote down.

### 3.4 The rest of the 29th

The remaining commits on the 29th are a mix of benchmark work, site work, and one small, instructive bug.

`f5a0ea6e` fixed stale counts on the site: *"docs(site): fix stale 527/135 counts to 546/138, update Benchmarks to latest runs"*, merged as PR #481. The 527/135 figure had been the house number for the tool surface; the real number, measured by `scripts/surface_manifest.py --check`, was 546 tools across 138 domains. That is a 19-tool and 3-domain drift, and it had been sitting in the site copy. The same day, `f98047da` moved the Benchmarks page to LoCoMo v4 (53.5) and `7020e503` merged it as PR #482.

`bfd2a951` added standing instructions at ingest plus recall by type, for BEAM's `instruction_following` ability. `c7d34f83` added a chronological recall mode for event ordering. `99655679` added `EMPLOYEE-MANUAL.md`, merged as PR #483. `c5109bad` fixed `mem20simz`'s sibling `src`-layout imports in standalone runs. `2ca43c72` gave `mem20schoolz` a purpose — onboarding course, corrupt-state quarantine, full re-exports, real CLI, tests — merged as `5eca4b72`.

And then `afa5315d`: *"fix(mcp): chronological recall header terminator was a doubled backslash (issue #485)"*. This is the best small bug in the window, and the ledger entry tells it exactly. The header terminator in `mcp/memory_tools.py:1150` was a doubled backslash — `\\n\\n` in source — so the header emitted the literal text `\n` and the first, oldest fact was glued onto the header line. A naive blank-line parser silently lost the oldest fact. The BEAM v2 smoke test parsed 39 of 40 facts, missing turn 4. The cause was one wrong escape in the Fix B rendering; every neighbouring rendering used a single backslash. The fix was one line, plus a regression test that parses the rendering with a v1-style parser and asserts all facts are recovered oldest first — 13 blocks: a seq-0 namespace-meta record plus T0 through T11 — with no literal `\n` in the output. The test was verified failing on the unfixed code and passing with the fix.

> **What broke.** A doubled backslash in a header terminator made the oldest fact in a chronological recall result parse as part of the header. The recall was correct; the rendering was correct except for one character; the parser was correct. The defect lived in the seam between them, and it was found by a smoke test that counted facts, not by any test that checked the header.
>
> **What we learned.** The ledger's own framing is the lesson: *"one wrong escape in the Fix B rendering; the neighbouring renderings all use a single backslash."* A single character that differs from its neighbours is a defect waiting to be found, and the way to find it is a test that asserts a *count* of recovered items rather than the presence of a header. The regression test does exactly that — it parses with the old parser and asserts 13 blocks — and it was verified to fail before the fix, which is the only way to know a regression test is a regression test. The broader rule: when a new mode is added to an existing renderer, the new mode's output must be parsed by the *old* parser in a test, because that is the parser that will meet it in production.

The 29th ends with the sixth instalment published at 18:23 and the seventh instalment's parts beginning at 11:33 the next morning. Between them, the diary was backfilled, the sims were widened, the school got a purpose, and the chronological header was fixed. It was a productive day that produced no chronicle, which is the pattern the whole window follows.

---
## 4. 30 November: fifty-seven commits, and the ladder

The 30th is the largest day in the window: 57 commits, and the day on which the seventh instalment was started and abandoned. It is also the day the benchmark ladder was climbed — four LoCoMo revisions, a BEAM full run, a MemBench run, and a LongMemEval re-ingest — and the day the second shop went live. I am going to take the benchmark work first, because it is the part of the day that produced numbers, and numbers are what this series is for.

### 4.1 The LoCoMo ladder: 53.5 → 55.7 → 56.5 → 58.6 → 64.9

Five LoCoMo commits on the 30th, each one a new best, each one merged as its own PR:

```
f98047da  11-29 16:02  docs(site): Benchmarks to LoCoMo v4 (53.5) — re-chunk worked
7020e503  11-29 16:02  Merge pull request #482 ... site/benchmarks-locomo-v4
6320550c  11-30 01:58  docs(benchmarks): LoCoMo v5 numbers on mem20.com (new best 55.7)
6a94a1da  11-29 19:02  Merge pull request #487 ... docs/locomo-v5-site
1845b278  11-30 05:03  docs(benchmarks): LoCoMo v6 numbers on mem20.com (new best 56.5)
d2173d0b  11-29 22:08  Merge pull request #488 ... docs/locomo-v6-site
4d143a8f  11-30 15:28  docs(benchmarks): LoCoMo v6b numbers on mem20.com (new best 58.6)
abfeb2b0  11-30 08:31  Merge pull request #489 ... docs/locomo-v6b-site
1d1495f1  11-30 17:34  docs(benchmarks): LoCoMo v7 numbers on mem20.com (new best 64.9) + judge restatement
91fd5692  11-30 10:38  Merge pull request #490 ... docs/locomo-v7-site
```

The commit timestamps are in two timezones — the author's local time and the merge time — which is why the sequence looks out of order. Read the PR numbers instead: #482, #487, #488, #489, #490. Five revisions in one day, each a new best, each merged. The score went 53.5 → 55.7 → 56.5 → 58.6 → 64.9. That is an 11.4-point climb in a single day, and the last step is the largest: 58.6 to 64.9 is 6.3 points, more than the first three steps combined.

The benchmark report for LoCoMo, `docs/benchmarks/locomo-2026-11-29.md`, gives the protocol and the numbers I can verify. All 10 conversations, 5,882 turns ingested, all 1,986 questions scored. The reader is DeepSeek V4 Flash. The overall row is:

| | n | F1 | judge | accuracy |
|---|---|---|---|---|
| **OVERALL** | **1,986** | **0.492** | **0.574** | **46.5%** |

with per-category rows: multi-hop 282 questions at 38.7%, temporal 321 at 42.4%, open-domain 96 at 74.0%, single-hop 841 at 25.0%, adversarial 446 at 89.0%. Judge accuracy for categories 1–4 is 0.482. Retrieval, which is the mem20 score and is unchanged by the reader, is recall@10 0.572.

The report also records the first run, and why it scored 7.1. It scored F1 0.071 overall and 0 on 73% of questions. A human reading the *same* retrieved facts scored 0.94 F1 on a 10-question spot check. That is the single most important number in the report, and it is the one the ladder is built on: the retrieval was fine, the reader was the problem, and the gap between 0.071 and 0.94 on identical inputs is the measure of how much of the score was reader, not memory.

The report's own version history is: v2 → v3 → v4 overall F1 0.496 → 0.457 → 0.535, judge 0.583 → 0.539 → (v4). So the ladder did not climb monotonically — v3 was *worse* than v2, by 0.039 F1 and 0.044 judge — and the report keeps both numbers. That is the correction-in-place discipline the series asks for, and it is in the source, not added by me.

> **What broke.** LoCoMo v3 scored lower than v2: overall F1 0.457 against 0.496, judge 0.539 against 0.583. A change that was supposed to improve the benchmark made it worse, and the report says so in its own version line rather than quietly dropping v3.
>
> **What we learned.** A benchmark ladder that only records the new best is not a ladder, it is a highlight reel. The value of the v2 → v3 → v4 line is that it shows the shape of the search: a regression, then a recovery that overshoots the original. Without v3 in the record, v4's 0.535 looks like a single step from 0.496, and the fact that the team went backwards once before going forwards is lost. The rule: keep the regressions in the version line, because the regression is the evidence that the improvement was found by search and not by luck.

The 64.9 figure at `1d1495f1` carries a qualifier in its own subject: *"+ judge restatement"*. That is a change to how the judge was prompted, not only to the system, and it is the kind of change that can move a score without moving the thing being scored. The commit is honest about it in the subject line. I have not read the diff of the judge restatement, so I cannot tell you how much of the 58.6 → 64.9 step is system and how much is judge. That is a "not established" and I am flagging it rather than smoothing it over. The later `356d3f44` commit — *"docs(benchmarks): LoCoMo v8combo probe note on mem20.com (Pro + prompt C, 66.6 slice)"* — is explicitly labelled a *probe* and a *slice*, which is the correct way to publish a number that is not a full run.

### 4.2 BEAM: the full run, and the two nulls

`a4e6df48` posted BEAM scores: *"full run 28.4, 100K subset 36.9, instruction 62.5"*, merged as PR #492. The report, `docs/benchmarks/beam-2026-11-30.md`, gives the full table:

| tier | n | nugget | F1-LLM | evidence_recall@10 |
|---|---|---|---|---|
| 100K | 400 | **30.4** | 20.4 | 42.8 |
| 500K | 700 | **29.5** | 18.1 | 37.4 |
| 1M | 700 | **26.1** | 18.8 | 25.2 |
| **ALL** | **1,800** | **28.4** | 18.9 | 33.9 |

The headline metric is the nugget score, 0–1, where the judge scores each nugget 0 / 0.5 / 1.0 and the question score is the mean nugget score. The judge is DeepSeek, *not* the official GPT-4o judge, and the report says so in the protocol section — these numbers are comparable to each other and to the earlier BEAM runs, but not directly to the official leaderboard. That is the same honesty the LongMemEval report applies, and it is the right way to publish a number you cannot compare to the published one.

The per-ability table is where the story is:

| ability | 100K | 500K | 1M | ALL |
|---|---|---|---|---|
| abstention | 87.5 | 91.4 | 95.7 | 92.2 |
| contradiction_resolution | 15.3 | 15.7 | 15.7 | 15.6 |
| event_ordering | 7.7 | 10.3 | 9.0 | 9.2 |
| information_extraction | 32.6 | 39.8 | 28.7 | 33.9 |
| instruction_following | 11.3 | 14.5 | 12.7 | 13.1 |
| knowledge_update | 20.0 | 27.6 | 40.0 | 30.7 |
| multi_session_reasoning | 35.0 | 27.3 | 17.0 | 25.0 |
| preference_following | 56.7 | 35.1 | 19.2 | 33.8 |
| summarization | 19.4 | 21.1 | 15.1 | 18.4 |
| temporal_reasoning | 18.8 | 12.5 | 7.9 | 12.1 |

Abstention is 92.2 and everything else is between 9.2 and 33.9. The system is very good at knowing when it does not know, and poor at almost everything else. Event ordering is 9.2 — the worst ability — and that is the ability the 29th's chronological recall mode was built for. The report's own analysis says the main score limiter is not the reader but the retrieval: *"the main score limiter, not the reader. Preference following collapses"* and *"the constraint is the top-10 budget, not the missing 2.3% of turns"*.

The two nulls are the detail I want to keep. The report says: *"Nugget scores are means over 1,798 of 1,800 questions — 2 rows have a null nugget (one rubric nugget is an empty string; one judge null on an empty gold). Both are excluded from the means."* And later: *"Two judge nulls (2/1,800 rows)."* So the published 28.4 is a mean over 1,798, not 1,800, and the report says which two rows are missing and why. That is a partial pass, and it is labelled as one. The alternative — silently averaging over the 1,798 and calling it 1,800 — would have been a 0.1% lie that nobody would ever catch. The report does not tell it.

> **What broke.** Two of 1,800 BEAM rows produced a null nugget: one because a rubric nugget was an empty string, one because the judge returned null on an empty gold. Neither is a system failure; both are harness edge cases. But they mean the headline 28.4 is a mean over 1,798 rows, not 1,800.
>
> **What we learned.** The report's handling is the lesson: it states the denominator, names the two excluded rows, and gives the reason for each. A benchmark number without its denominator is not a measurement, it is a claim. The rule to carry forward is the one `PROOF.md` already states in a different form — publish the count you actually computed over, and if it is not the count you intended, say so in the same sentence as the number.

### 4.3 MemBench: 68.6, and the 30 error rows

`963c07ac` posted MemBench: *"overall 68.6, Sub-1 71.2, Sub-2 58.9, recall@10 83.7"*, merged as PR #493. The report, `docs/benchmarks/membench-2026-11-30.md`:

| | n | accuracy (LLM reader) | extractive reader | recall@10 |
|---|---|---|---|---|
| **OVERALL** | **1,039** | **68.6** | **42.6** | **83.7** |
| Sub-1 (ordinary size) | 820 | 71.2 | 44.3 | 88.9 |
| Sub-2 (~100K tokens) | 219 | 58.9 | 36.5 | 64.4 |

Also measured: target_recall@10 64.6, has_answer 37.3, F1 80.5, mean recall latency 0.518 s, mean write latency 0.350 s.

The number I want is in the defects section: *"The first-pass score with the 30 error rows counted wrong was 67.2; the final score with all rows answered was 68.6."* So the published 68.6 is 1.4 points higher than the first pass, and the difference is thirty rows that errored on the first pass and were answered on the second. The report keeps both numbers. It also says: *"No scored data was affected by either"* — referring to two incidents in the run — and gives the timeline: recall done 22:40 UTC, reader done ~23:11 UTC, scored after.

The report's own analysis is unusually blunt about where the score comes from: *"The reader scores without the evidence: accuracy when the target turn was NOT retrieved is 58.6 (n=169) vs chance 25 — manual"*. That is a 58.6% accuracy on questions where the evidence was not retrieved, against a 25% chance baseline. It means a substantial part of the 68.6 is the reader guessing well from the question and the distractors, not the memory returning the answer. The report says this plainly, and it is the kind of sentence that a marketing page would delete.

> **What broke.** Thirty rows errored on the first MemBench pass. Counted as wrong, they gave 67.2; answered on a second pass, they gave 68.6. The published number is the second, and the first is kept beside it.
>
> **What we learned.** An error row is not a wrong answer, and scoring it as wrong understates the system while scoring it as right overstates it. The only honest treatment is to answer it and report both numbers, which is what the report does. The deeper lesson is in the 58.6-without-evidence figure: a benchmark score is a joint measurement of retrieval and reader, and a high score on questions where retrieval failed is a reader score wearing a memory score's clothes. The rule: report accuracy conditioned on whether the evidence was retrieved, because the unconditional number hides which half of the system is doing the work.

### 4.4 LongMemEval: the cap that did not help

`8d958337` on 1 December posted LongMemEval v5 alongside the v4.1 baseline, merged as PR #495. The report is `docs/benchmarks/longmemeval-2026-11-29.md`, and its v5 section is the best example in the window of a negative result published in full.

What changed: all 100 histories were re-ingested from scratch into fresh stores with the loader cap raised from 500 to 5000, so every history is complete. Then the exact same pipeline as the v4.1 baseline was re-run: recall at k=30, the same v4.1 reader (DeepSeek-V4-Flash-0731 via DeepInfra, temp 0), the same scorer. Ingest took 29–30 November and survived fourteen VM reboots; the final history finished 19:33 MST on 30 November.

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
