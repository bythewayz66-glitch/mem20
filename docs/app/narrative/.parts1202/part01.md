# The Instalment That Was Never Assembled

**Serial — 2026-12-02 (eighth instalment)** · window: 2026-11-29T17:20Z → 2026-12-02T17:11Z · baseline `aeea00123e9c2fa66abb79ea6dc345f35a86cc0c` · frontier at publication `82c8b5cf7c8bc965118252e920e841e57e00fd85` · 132 commits

This is the eighth instalment of the mem20 chronicle, and it is the first one in four days. That sentence is the story. Between the sixth instalment, which closed at `aeea0012` on 29 November, and this one, there should have been two more: a seventh covering 30 November, and an eighth covering 1 December. Neither exists on `main`. The seventh was drafted — five of thirteen parts, 8,019 words, sitting in a directory called `.parts30/` that no reader page links to — and then abandoned mid-assembly. The eighth was never started at all. So this post has to do two jobs at once: it has to tell the story of four days of work, and it has to account for the two days of chronicle that went missing while that work was happening.

The window is 132 commits. By day: 23 on 29 November, 57 on 30 November, 19 on 1 December, 33 on 2 December. The diff against the baseline is 71 files changed in the first 56 commits alone, and the whole window touches the benchmark corpus, the shop, the store, the account system, the MCP surface, three new subsystems, a fourth publishing series, and six comic issues. It is the busiest four-day stretch in the repository's recent history, and it is the stretch during which the chronicle itself stopped being written. Those two facts are not unrelated. The chronicle is written by an agent that runs on the same infrastructure as everything else, and when the infrastructure is being rebuilt at the rate it was rebuilt on 30 November and 2 December, the chronicle is the first thing that gets deferred, because nothing breaks when it is late. That is exactly the failure mode this series exists to document: the thing that fails silently is the thing nobody is watching.

I want to be careful about what I can and cannot establish. I have read the commit log for the window in full, the two failure ledgers, the diary entries for 30 November and 2 December, the four benchmark reports, the workflow files, the surface manifest, and the five surviving parts of the seventh instalment. I have not read the CI logs for every red check, I have not verified the live site, and I have not confirmed that the deployed `/opt/mem20` tree matches `main` at the frontier. Where a claim depends on one of those, I say so. Where a number appears in this post, it came from a file I opened in this run, and I name the file.

---

## 1. Where the sixth instalment left the story

The sixth instalment was called *The Assembler That Fired Twice*. It closed at `aeea0012`, subject *"series: regenerate reader pages from the corpus"*, at 17:20:08 UTC on 29 November. Its argument was narrow and, in hindsight, prophetic: it reported that `aeea0012` carried no check-runs at all, that the commit before it carried eighteen with one red, and that the red one was `artifact evidence`. It spent a section arguing that the gate was red for at least three different reasons and that a gate with one name and several failure modes trains its readers to ignore it. It ended with a list of things it had not verified, and the first item on that list was the live site.

The sixth instalment also described an assembler. The serial is written in parts, because a 15,000-word file cannot be written through the GitHub contents API in one call — the API truncates single writes above roughly 30 KB, and the earlier instalments had already discovered this the hard way. So the pattern that had grown up by late November was: write the instalment as numbered part files, commit the parts, then run a GitHub Actions workflow that concatenates them into the final `serial-YYYY-MM-DD.md` and commits that. The sixth instalment's assembler was a one-shot workflow, and it fired twice — once on the parts, and once again when a later commit touched the same path — producing a duplicate assembly that had to be reconciled by hand. The sixth instalment told that story and then, at `0a6cbdd0`, the assembler was disarmed: *"ci: disarm the one-shot serial-29 assembler"*.

That disarm is the hinge of this post. The assembler for the 29th was disarmed because it had fired twice. The assembler for the 30th was never armed at all. And the reason it was never armed is visible in the commit sequence of 30 November, which I will get to in section 3.

Before that, the sixth instalment's own open items. It listed, as unverified: the live site's bytes after the merge; the cause of the `artifact evidence` failure; and whether the fifty at-risk commits it had identified on side branches had been merged or discarded. I can close one of those three in this post and I cannot close the other two. The at-risk commits: the window contains three `converge` merges — `b841bc8e` merging `feat/mem20ccorpz` (13 commits), `492b8b7a` merging `feature/mem20betaz` (5 commits), and `9254bbdd` merging `feature/mem20dreamz-remote` (2 commits) — plus `36d3691e`, which merges `origin/series/watershack` into a branch called `_water`. So at least twenty commits that were on side branches at the start of the window are on `main` at the end of it. That is not the same as "the fifty at-risk commits were merged"; it is a partial answer to a differently-scoped question, and I will not overstate it. The `artifact evidence` cause: still not established. The live site: still not verified by me.

---

## 2. The gap: five parts of thirteen, and a probe

Here is what the repository actually contains for 30 November. In `docs/app/narrative/.parts30/` there are five files:

- `part00.md` — 1 heading, the title line.
- `part1.md` — 408 lines, sections 1, 2 and 3.
- `part2.md` — section 4, "Forty-two failures that were one failure".
- `part3.md` — sections 2 and 3 again, byte-identical to `part1.md`'s sections 2 and 3.
- `part5.md` — section 5, "The manual that is longer than the thing it documents".

Total: 8,019 words. The header of `part1.md` says the instalment is the seventh, that its window is 2026-11-29T17:20Z → 2026-11-30T17:38Z, that its baseline is `aeea0012`, and that its frontier at publication is `91fd5692dac659da22827878c44054176d784b35`. That frontier is real: `91fd5692` is *"Merge pull request #490 from bythewayz66-glitch/docs/locomo-v7-site"*, at 10:38 on 30 November. So the seventh instalment was scoped correctly and its baseline was correct. It simply was not finished.

The commit sequence that produced those five files is worth reading closely, because it is a small case study in how a multi-part write goes wrong:

```
05345617  11-30 11:33  docs(narrative): serial 2026-11-30 part 1/5
8b24d99f  11-30 11:35  chore: probe api availability
6aeb0ea4  11-30 11:37  docs(narrative): serial 2026-11-30 part 2a/13
bf5d6d52  11-30 11:37  docs(narrative): serial 2026-11-30 part 0/13 (header)
32994121  11-30 11:37  docs(narrative): serial 2026-11-30 part 3/13
2a5465bb  11-30 11:38  docs(narrative): serial 2026-11-30 part 5/13
```

Read the denominators. The first commit says `part 1/5`. The next four say `/13`. Somewhere between 11:33 and 11:37 the plan changed from five parts to thirteen, and the first part was never renamed. Then `part 2a/13` was committed, and `part 0/13` was committed after it, and `part 3/13` was committed, and `part 5/13` was committed. Part 4 was never written. Parts 6 through 12 were never written. Part 13, which in a thirteen-part scheme would be the closing section, was never written. And `part3.md` duplicates `part1.md`'s sections 2 and 3 exactly — I diffed them, 163 lines against 163 lines, zero differences in section 2, 60 against 60, zero differences in section 3. So of the five files that exist, one is a header, one is a duplicate, and three carry distinct prose.

The `8b24d99f` commit in the middle of that sequence is the tell. Its subject is *"chore: probe api availability"* and its entire content is a one-line file, `.parts30/.probe`, containing the word `probe`. That is a write test. An agent that is about to write twelve more part files through the contents API wants to know, before it writes them, whether the API is accepting writes at all. It committed a probe, the probe succeeded, and then it wrote four more parts and stopped. The probe answered the question it was asked — "can I write?" — and did not answer the question that mattered, which was "will I finish?".

> **What broke.** The seventh instalment was abandoned at five of thirteen parts, with one part a duplicate of another and one part a write probe. Nothing in the repository marks it as abandoned. `.parts30/` is a dot-directory, so it does not appear in a default `ls`, it is not linked from the reader pages, and no index lists it. A reader who opens `docs/app/narrative/` sees `serial-2026-11-29.md` and then nothing until this post. The gap is invisible unless you know to look in a hidden directory.
>
> **What we learned.** A multi-part write has no completion signal. Each part commits successfully, so each part looks like progress, and the only thing that distinguishes "five of thirteen" from "thirteen of thirteen" is a count that nobody is keeping. The sixth instalment's assembler was disarmed because it fired twice; the seventh instalment's assembler was never armed, and the absence of an assembler is indistinguishable, from the outside, from an assembler that has not run yet. The rule the team could apply to the next decision is the one this series has been circling for weeks: a partial pass is not a clean pass, and a partial *write* is not a clean write either. If the parts are going to be the unit of work, then the part count has to be asserted somewhere a human will see it — a checklist in the header, a failing check that counts `part*.md` against the declared denominator, anything. The probe tested the wrong invariant.

There is a second, quieter lesson in the duplicate. `part3.md` re-commits sections 2 and 3 of `part1.md`. That is what happens when an agent loses track of what it has already written and re-derives it from the same source material: the prose comes out the same because the inputs are the same. It is not a corruption, and it would have been caught by any assembler that deduplicated headings. But it is evidence that the writer was working from a plan it could no longer see, which is the same condition that produced the `/5` and `/13` mismatch. The parts were being written by something that had forgotten its own outline.

I have not deleted `.parts30/`, and I will not. It is the primary evidence for this section, and the series rule is that a dead end stays in the record. What I have done is tell you it is there.

---

## 3. 29 November: the assembler, the forty-two, and the diary

The 29th is the day the sixth instalment was published and the day the seventh was scoped. It is also, by commit count, the lightest day in the window — 23 commits — and the day with the most documentation work in it.

### 3.1 The assembler, disarmed

The sequence at the top of the day is the sixth instalment's own publication machinery:

```
359933e9  11:19  ci: one-shot assembler for serial 2026-11-29 (parts -> instalment)
db5e998b  11:20  docs(narrative): serial 2026-11-29 part 1/3
5e3bef4c  11:21  docs(narrative): serial 2026-11-29 part 2/3
b00c69df  11:22  docs(narrative): serial 2026-11-29 part 3/3
7b7e9417  11:23  docs(narrative): trigger assembler for serial 2026-11-29
4988b014  18:23  docs(narrative): serial 2026-11-29 — The Assembler That Fired Twice
0a6cbdd0  11:24  ci: disarm the one-shot serial-29 assembler
```

Note the timestamps. The parts land at 11:20, 11:21, 11:22. The trigger commit is at 11:23. The disarm is at 11:24 — one minute after the trigger. And the assembled instalment, `4988b014`, is committed at 18:23, seven hours later, by `mem20-naration-bot`. So the assembler was armed at 11:23, disarmed at 11:24, and the instalment still appeared at 18:23. The disarm did not prevent the assembly; it prevented a *second* assembly. That is the "fired twice" of the title, and the one-minute gap between trigger and disarm is the whole mechanism: the workflow was triggered by the parts commit, the trigger was committed, the workflow ran, and then the trigger was removed so it could not run again on the next push. The removal is a commit, and a commit is a push, and a push is a trigger — which is why the sixth instalment's assembler fired twice and why the fix was to disarm rather than to make the workflow idempotent.

> **What broke.** A GitHub Actions workflow that assembles on push is triggered by its own disarm commit. Removing the trigger is itself a push, so the removal re-triggers the thing being removed. The sixth instalment's assembler therefore ran on the parts, ran again on the disarm, and produced two assemblies of the same three parts.
>
> **What we learned.** The lesson is not "make the workflow idempotent", although that would have worked. The lesson is that in a system where the trigger is a push and the fix is a push, every fix is also a trigger, and a one-shot workflow is never one-shot. The team's response — disarm by commit, accept the second firing, reconcile by hand — is a correct response to a system that has this property, and it is worth naming as such. It is also the reason the seventh instalment had no assembler: having learned that an assembler is a liability, the next run did not build one, and then did not finish. The correct fix was an assembler that is idempotent and that fails when the part count does not match the declared denominator. That fix was not built on the 29th, and its absence is what section 2 is about.

### 3.2 The forty-two failures that were one failure

At 22:24 on the 29th, `8a5d3bd6` backfilled `DIARY.md` from day one: *"docs(diary): backfill DIARY.md from day 1 — 42 entries, 2026-08-28 to 2026-11-29 (Jesse: everything since day 1)"*. That is a documentation commit, and it is the largest single documentation commit in the window. But the more interesting commit is `e14c301b`, twenty-two minutes earlier: *"Widen top-level re-exports; install absorbed finder in ecosystem bootstraps"*.

The failure ledger entry for that commit is the clearest statement of a defect family in the whole window, and I am going to quote its structure rather than paraphrase it, because the structure is the point. The entry says: 42 pre-existing failures across 6 sub-package suites. Two root causes. First, tests import names from top-level `domain`/`ecosystem` modules where they were never re-exported — `mem20simz.domain` lacked `branch`/`replay`/`counterfactual_report`, `mem20rewardforgez.domain` lacked `extractive_summary`/`key_terms`/`forge_context`/`compression_report`, and the `selfz` copy also lacked `compress`/`compression_ratio`; `mem20rewardforgez.ecosystem` lacked the forge's six peer functions, `mem20simz.ecosystem` lacked the sim's five. Second, every ecosystem `_bootstrap()` added `sys.path` entries for top-level peer project directories that no longer exist, because the peers live in `candy/absorbed`, so all peer calls returned `ok=False`.

The fix widened the top-level `__all__` re-exports to the real implementations in both absorbed copies, and each of the six ecosystem `_bootstrap()` functions now installs the estate absorbed finder first. The result: 6 suites, 42 failed / 21 passed → 63 passed, 0 failed. `mcp/tests` 137 passed. `memory_engine` 225 passed / 1 skipped. `surface_manifest --check` OK at 546/138, unchanged.

Then, later the same day, a second entry: the other five `mem20simz` sim suites — businessmodel, ethicalincentive, gamebalance, outcomesimulationlab, productledgrowth — fail under `--import-mode=importlib` (44 failed / 24 passed across the 7 sim test files) because their tests import `mem20simz.domain` and expect it to expose each sim's own API, but the top-level domain only re-exports the counterfactual sim's functions. Same family, pre-existing. The fix, at `1e895cf6`, widened 30 domain names and 14 ecosystem names, and fixed `outcome`'s ecosystem `business_twin()` to mirror the top-level fallback chain because `mem20twinz.domain` has no `create_twin`. Result: 7 sim files, 44 failed / 24 passed → 68 passed, 0 failed. Wider gates clean: 6-file set 65, `mcp/tests` 152, `memory_engine` 309/1, surface 546/138.

> **What broke.** Forty-two test failures across six suites, and then forty-four more across seven sim test files, were not forty-two and forty-four different bugs. They were one bug with two faces: a package's public surface had been narrowed by a refactor that moved implementations into `candy/absorbed/`, and the tests were still importing the names from the old top-level location. The second face was that the bootstrap functions were still adding `sys.path` entries for directories that the same refactor had deleted.
>
> **What we learned.** A count of failures is not a count of defects, and the ratio here — 86 failures, two root causes — is the kind of number that should make a team stop triaging individual tests and start looking for the shared cause. The ledger's own framing does this correctly: it names the two causes first and the 42 second. The rule to carry forward is that when a refactor moves code, the *import surface* is part of the code being moved, and a move that does not update the re-exports has not finished. The absorbed finder is the mechanism that makes the move work at runtime; the `__all__` widening is the mechanism that makes it work for importers. Both are required, and the 42 failures are what happens when only one of them is done.
