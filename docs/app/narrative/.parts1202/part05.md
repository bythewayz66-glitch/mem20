> **What we learned.** Three rules, each earned. (1) A test that asserts a peer is green when the peer's dependency does not exist is a test that will be "fixed" by inventing the dependency; the honest fix is to assert the red and name the missing module. (2) An `except` clause naming a symbol that is only bound inside the `try` is a handler that can raise the very error it was meant to catch — the fix is to catch by type or by name, not by a symbol whose binding depends on the success path. (3) Dead code that imports nothing is not harmless; it is a claim that a module exists, and the next reader will believe it.

**The docstring bug** (`92e4f83d`, 10:27) is the day's best small failure. The Wave 2 docstring re-point dropped the closing triple-quote on three one-line module docstrings (rigging, planning, assetremix tools modules), leaving them unterminated — a `SyntaxError` that broke a fresh import of `mcp/server.py`. The running server was unaffected because it was not restarted, but the toolchest refresh on the deploy host caught it: `mcp=0` on the first refresh. The three lines were closed, all six tools modules compiled, the full Corps suite still passed (104), and the refresh then reported `mcp=559`.

The diary's lesson: *"compile-check any tools module after editing it; the suite never imports the tools modules, so it cannot catch this class of break."*

> **What broke.** A docstring edit dropped three closing triple-quotes, producing a `SyntaxError` in three MCP tools modules. The test suite passed because it never imports the tools modules; the running server was unaffected because it was not restarted; the defect was caught only by a toolchest refresh that reported `mcp=0`.
>
> **What we learned.** A test suite that does not import a module cannot test that module's syntax, and a running process that is not restarted cannot reveal a syntax error in code it has not loaded. The gap between "tests pass" and "the code compiles" is real, and it is exactly the width of the modules the tests do not import. The rule, in the diary's own words: compile-check any tools module after editing it. The general form: for every file the test suite does not import, add a compile check, because the suite's green is silent about it.

### 6.4 The dream ceiling, and the remote backend

`7c693f92` at 10:35: *"mem20dreamz: remote-provider backend (Gemini/DeepInfra/OpenRouter)"*. The motivation is in the diary: dreams are too slow locally, roughly an hour or more per iteration on a 2-core i5 with no GPU. The change moves inference to remote free providers, with the local transformers panel kept as the default and the fallback.

The design is careful in a way worth recording. `MEM20_DREAM_PROVIDER` selects the preset: local (default), gemini, deepinfra, openrouter, auto (first funded remote, else local). Unknown names raise; a named provider with no key falls back to local and `roster_status()` reports the reason. Remote rosters hold only models verified answering by a real completion on 2026-12-02 — Gemini 5/8, DeepInfra 8/8, OpenRouter 6/8. Roles whose remote model is not verified are filled by their local member and named in `roster_status()`. Writers are remote on every preset. Keys come from the secrets file only; none in code.

The "verified answering by a real completion" rule is the important one. A model list is a claim; a model that answered a real completion is a measurement. The roster holds only the measured ones, and the unmeasured roles fall back to local and are *named* in the status. That is the same discipline as the benchmark denominators: publish what you measured, name what you did not.

The live probe: `gemini-3.5-flash-lite` generated a 1,773-token design doc in 8.4 seconds (211 tok/s), so a full 16k generation is about 76 seconds, inside the engine's 180-second timeout. The local baseline is an hour or more per iteration.

And then the failure, which is the day's most instructive: `3d1986ae` added a failures entry for the `llm.chat` fallback chain. The entry:

> llm.chat fallback chain multiplies a hung primary's timeout — a single llm.chat call passes the SAME timeout to the primary AND to every fallback provider in turn, so one hung provider costs (1 + N fallbacks) x timeout before LLMError. Seen live on jnet1 while smoke-testing the dream-remote backend: Gemini 503'd fast, but the fallbacks (pollinations/llm7, both slow or dead for real work) each burned their full 120-300s, so a 5-call smoke test was still running after 6 minutes with zero results and zero CPU. Root cause: llm.chat's _post uses one httpx.Client(timeout=timeout) per attempt with no overall deadline, and the engine's ask() timeout (180s) is per-attempt, not per-call. NEXT ACTION: not fixed here (out of scope for the dream-remote branch) — but any caller that needs a bounded call should set a small timeout and/or pass a single-provider chain, and the dream engine's per-call budget should be understood as per-attempt. The remote backend itself is proven (writer probe: 1,773 tokens in 8.4s on gemini-3.5-flash-lite); the hang was the fallback chain, not the remote provider.

> **What broke.** A single `llm.chat` call passes the same timeout to the primary and to every fallback in turn, with no overall deadline. One hung provider therefore costs (1 + N) × timeout. A five-call smoke test was still running after six minutes with zero results and zero CPU, because Gemini 503'd fast and two dead fallbacks each burned their full 120–300 seconds.
>
> **What we learned.** A timeout is a per-attempt budget, not a per-call budget, and a fallback chain multiplies the former into the latter. The arithmetic is the lesson: with one primary and two fallbacks at 300 seconds, a single call can take 900 seconds, and the caller's 180-second expectation is wrong by a factor of five. The rule: any function that retries or falls back must take an overall deadline and divide it among attempts, or the caller must pass a single-provider chain. And the diagnostic detail is worth keeping: zero CPU and zero results is the signature of a wait, not a computation, and it is what a multiplied timeout looks like from outside.

The dream ceiling is the other half of the day's dream story, and it is a *loud* failure rather than a silent one. The diary entry for the parent's Wave 2 verification records: iteration 2 did not land; run `9ca075f9e548` was killed at 03:19:50 MST by the old 90-minute ceiling — control plane: failed, `timed_out true`, `exit_code -9`, `duration_s 5400.1`, "killed after 5400s". The entry is explicit that this is *not* a silent death: it was a loud timeout kill. Root cause: the 5-hour drop-in was installed and daemon-reloaded, but `mem20controlz` was never restarted, so the live ceiling was still 5,400 seconds. The restart had been held pending iteration 2 landing, and iteration 2 could not land because the ceiling killed it. Recovery: `mem20controlz` restarted, manifest now `timeout_s 18000.0`; the orphaned `.active-run.lock` (pid 154942, dead) cleared after confirming no dream process alive; iteration 2 resumed as `run-fe7142173755` (pid 188777, status running, 1 iteration).

> **What broke.** A 5-hour timeout was configured in a drop-in and the daemon was reloaded, but the service was never restarted, so the live ceiling stayed at 90 minutes and killed the dream at 5,400.1 seconds. The restart was waiting for the dream to finish; the dream could not finish because the ceiling killed it.
>
> **What we learned.** A configuration change that requires a restart is not applied until the restart, and a restart deferred until a dependent job completes is a restart that may never happen — because the job is waiting on the configuration. That is a deadlock between a change and its own precondition, and the only way out is to break the cycle deliberately: restart first, accept the interruption, then resume. The entry's distinction between a loud timeout kill and a silent death is also worth keeping: the control plane recorded `timed_out true` and `exit_code -9`, which is why the cause was diagnosable. A silent death would have left the same symptom with no evidence.

### 6.5 The fourth series, and the comics

`4c0db42e` at 04:17, by `Playto`: *"series(watershack): Gabe's WaterShack live-action as fourth series"*. A hand-written page at `docs/series/watershack/` following the cartoon page pattern: Episode 1 "Low Water" in production, a treatment (11pp) and a locked production pack (27pp, 87 shots) published as PDFs, plus a 30-second Scene 1 preview and a character sheet. The honest status is in the body: *"no full episode produced, no release date."* The hub is generated from `_idx.hub()` as a fourth card, "Four series", and `_verify.py` now checks the WaterShack page, its assets, its honest-status line, and the hub card.

Then `2e6dba7b` at 05:58: *"series(watershack): publish Episode 1 footage so far (16 min, Scenes 1-19)"*. A 301 MB merged episode compressed to 70 MB (CRF 32, 624×828, AAC 96k, faststart) so it fits in the repo like the cartoon's `episode-01.mp4`. The page gets a `<video controls>` player and a download link. And the honest status is kept: *"16 min 1 sec, 96 clips, 18 clips still missing, no full 30-minute episode yet, no release date."*

That is the pattern this project does well: publish the partial work, state exactly how partial it is, and do not call it an episode. "16 min 1 sec, 96 clips, 18 clips still missing" is a status line, not a marketing line, and it is on the page.

The comics on the 2nd: `793dd746` at 14:24, *"comics: THE Z CORPS #22 — No Such Person. (38pp)"*, and `75ee7c35` at 17:10, *"comics: THE Z CORPS #23 — THE TENTH NAME. (38pp)"*, each followed by a series rebuild. That is 23 issues, and the `comic-issues.json` data file at the frontier lists 22 entries with numbers 1–23 and no 14 — the file's `counts` says `{"issues": 22, "ready": 22}` and its `updated` field says `2026-11-21`. So the data file is eleven days stale relative to the issue directories, which number 24 (including a variant-covers directory). That is a generated-data drift of exactly the kind the window keeps producing: the content moved, the index did not.

> **What broke.** `docs/series/data/comic-issues.json` says 22 issues, updated 2026-11-21, while the repository contains issue directories through #23 plus a variant-covers directory. The index is stale by two issues and eleven days.
>
> **What we learned.** A generated index is only as current as its last regeneration, and the regeneration is a separate commit that is easy to skip when the content commit is the one being celebrated. The window shows the series rebuild ran after every comic commit — seven times — but the *data* file was not regenerated, only the reader pages. The rule: when a build step regenerates pages from a data file, the data file is the thing that must be regenerated first, and a build that reads a stale index produces stale pages that look fresh.

### 6.6 The merges

The day ends with four merges:

```
b841bc8e  06:18  converge: merge feat/mem20ccorpz (13 commits) into main
492b8b7a  13:20  converge: merge feature/mem20betaz (5 commits) into main
9254bbdd  13:23  converge: merge feature/mem20dreamz-remote (2 commits) into main
36d3691e  13:24  Merge remote-tracking branch 'origin/series/watershack' into _water
```

Three `converge-bot` merges and one manual merge of the watershack branch into a branch called `_water`. The `converge` merges are the mechanism by which the day's branch work reached `main`, and the counts in their subjects — 13, 5, 2 — are the commit counts of the branches. Twenty commits merged in three operations, plus the watershack merge.

The `_water` branch name is worth a note. `36d3691e` merges `origin/series/watershack` into `_water`, not into `main`. So the watershack series reached `main` through a branch called `_water`, and the merge commit's subject says so. That is a naming choice that makes the history harder to read — a reader looking for "when did watershack land on main" has to follow a merge into `_water` and then find where `_water` reached `main` — and it is the kind of small friction that the commit log accumulates. I have not traced `_water` to its merge into `main`, so I cannot tell you the exact commit by which the watershack series became part of `main`'s tree. What I can tell you is that the files are on `main` at the frontier, because `docs/series/watershack/index.html` and `episode-01.mp4` are in the tree.

---

## 7. The red checks: what the gate said while all this landed

The sixth instalment's open item was the `artifact evidence` failure. I can add to that, and I can add a second persistent red, but I cannot close either.

The check-run data I gathered for the window:

- `2a5465bb` (the seventh instalment's part 5/13) carries a red `artifact evidence`.
- `5d002ff4` (comics #21) carries a red `Lock pin freshness`.
- `08c98dc9` (comics #19) carries a red `Lock pin freshness`.
- `82c8b5cf` (the frontier, series rebuild) shows **zero** check-runs.

So the frontier commit — the one this post is published against — has no CI at all. That is the same condition the sixth instalment reported for `aeea0012`: a commit that carries no check-runs. It is a property of the `mem20 series build` bot's commits, which are generated-artifact rebuilds, and it means the last commit on `main` is always the one the gate has not seen.

The `Lock pin freshness` red is new to this post, and it is worth explaining because it is a *different* kind of red from `artifact evidence`. The workflow `mcp-verify.yml` installs from `requirements.txt` rather than a hand-written list, and its comment records why:

> Install from requirements.txt, not a hand-written list. The hand list drifted: it named four packages while requirements.txt declared eight, and the two it omitted (mcp-types, and aiohttp at the pinned floor) are imported at module scope by modules the server loads before it can answer a single request. Sixteen runs failed on that gap. The file is the source of truth; this step reads it.

Sixteen runs failed on a hand-written dependency list that had drifted from the real one. That is a *fixed* failure, and the fix is the right one: read the file, do not restate it. The `Lock pin freshness` check is a separate guard that the lock file matches the requirements, and it was red on two comic commits. I have not read the check's log, so I cannot tell you whether the red was a real drift or a flake. That is a "not established".

The `artifact evidence` red is the one the sixth instalment could not explain, and I still cannot. What I can say is that it is red on a narrative part commit, which is a commit that adds a Markdown file and nothing else. An artifact-evidence check failing on a commit that adds one Markdown file is either a check that is looking at the wrong artifact or a check whose evidence is not in the commit. Both are defects in the check, not in the commit, and the sixth instalment's argument — that a gate with one name and several failure modes trains its readers to ignore it — is the right frame.

> **What broke.** The frontier commit `82c8b5cf` carries zero check-runs, so the last commit on `main` is ungated. `artifact evidence` is red on a commit that adds one Markdown file. `Lock pin freshness` is red on two comic commits. Three different reds, one of them absent entirely.
>
> **What we learned.** A gate that is red for reasons unrelated to the change trains its readers to merge through it, and a gate that does not run at all trains them to forget it exists. The sixth instalment made this argument; this post supplies the evidence that it is still true four days later. The rule: a check must be able to say *why* it failed in a way that distinguishes "this change is bad" from "this check is broken", and a check that cannot make that distinction should be fixed or removed, not tolerated. The `requirements.txt` fix is the model — it removed a whole class of failure by making the file the source of truth — and the `artifact evidence` check has not had its equivalent fix.

---

## 8. Corrections and continuity

The series rule is that corrections are content. Here is what this post corrects, and what it inherits.

**The missing instalments.** The sixth instalment closed at `aeea0012` on 29 November and said the next post would cover the following day. It did not. There is no seventh instalment on `main`, and no eighth before this one. This post covers 29 November 17:20Z through 2 December 17:11Z in one instalment, which is a four-day window rather than the one-day window the cadence calls for. That is a compression, and it is the honest response to two missing days: the alternative — writing a 30 November post now and a 1 December post tomorrow — would put the serial further behind, not closer. The window is stated in the header so a reader can see the compression.

**The seventh instalment's frontier.** Its header claims `91fd5692` as the frontier at publication. That commit is real and is on `main`, but the instalment was never published, so the claim is a plan rather than a record. I have not edited `.parts30/`; the parts stand as they were committed, and this post is the record of why they were abandoned.

**The sixth instalment's open items.** Three were listed. The at-risk commits: partially answered — at least twenty side-branch commits reached `main` through the three `converge` merges and the watershack merge, but the fifty-commit figure is not confirmed. The `artifact evidence` cause: not established. The live site: not verified by me.
