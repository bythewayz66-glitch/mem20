| Retrieval has_answer | 0.350 (35/100) | 0.260 (26/100) |

The report's conclusion, in its own words: *"The honest conclusion: raising the cap did not help. The score went slightly down — judge 0.51 against 0.53, F1 0.43 against 0.47. Most per-ability moves are within noise for 20 questions each (the multi-session number alone wobbles by ±1/20 between identical runs), but nothing moved up in a way that matters, and retrieval actually found the answer in fewer questions (26 of 100, against 35). The bottleneck is the reader, not how much is stored."*

And: *"mem20 issue #480 stays open — Jesse decides next steps after seeing these numbers. The v5 numbers are posted here alongside the v4.1 baseline, not instead of it."*

> **What broke.** Raising the ingest cap from 500 to 5,000 — a change that cost two days of ingest and fourteen VM reboots — made LongMemEval slightly worse: judge 0.510 against 0.530, F1 0.434 against 0.471, and retrieval found the answer in 26 of 100 questions instead of 35.
>
> **What we learned.** This is the most valuable entry in the window, because it is a hypothesis that was tested properly and failed, and the failure was published next to the baseline rather than instead of it. The mechanism is worth naming: giving the same reader the same 30 retrieved facts from bigger, complete stores changed nothing, which isolates the bottleneck to the reader. A team that had only published the v4.1 baseline would still believe storage was the constraint. The rule: when a change is expensive and does not help, the negative result is the deliverable, and it must be published with the same care as a positive one — including the baseline it failed to beat, in the same table.

The report also records a scorer bug found on the pilot and fixed in the harness: *"Scorer bug found on the pilot (fixed in the harness): ... the LoCoMo scorer and may have understated LoCoMo's has_answer."* So a defect in the LongMemEval harness was found to affect the LoCoMo scorer too, and the report says the LoCoMo `has_answer` figure may have been understated. That is a cross-benchmark correction, and it is the kind of thing that only surfaces when two benchmarks share a scorer. I have not re-run LoCoMo to see the corrected figure, so the size of the understatement is not established here.

### 4.5 The store, and the four small bugs

At 08:47 on the 30th, `05807215`: *"Second shop: store.mem20.com for small buyers (Jesse, Nov 30, 2026)"*. What follows is four commits in four minutes, each one a bug found while bringing the store up:

```
1969a12e  08:48  Store prices script: use the Stripe SDK v1 namespace
ad546c2b  08:48  Store prices script: StripeObject metadata is not a dict
c543effe  08:49  Store catalog: 27 real Stripe Prices (store.mem20.com)
3cf96617  08:50  Store service: use port 8893 (8892 is a scoreboard service)
9ed84d51  08:51  Store service: quote env values with spaces (systemd splits unquoted)
fc484005  08:57  DIARY: store.mem20.com live
```

Five fixes in four minutes, then live. The subjects are a small catalogue of integration defects: the Stripe SDK's v1 namespace (the import path changed), `StripeObject` not being a dict (it is a mapping-like object, so `metadata["x"]` and `metadata.get("x")` behave differently), a port collision with a scoreboard service on 8892, and systemd splitting unquoted environment values that contain spaces. None of these is deep. All of them are the kind of thing that only appears when you actually run the thing, and the commit log is the record of running it.

> **What broke.** Four separate defects in the first ten minutes of the store's life: a wrong SDK namespace, a `StripeObject` treated as a dict, a port already taken by a scoreboard service, and an unquoted systemd environment value split on its spaces.
>
> **What we learned.** The port collision is the instructive one, because it is a *shared-resource* defect: 8892 was not free, and nothing in the store's own configuration said so. The fix — move to 8893 — is correct and local, but the class of defect is that a service's port is a global namespace and the allocation is not written down anywhere the next service can read. The systemd quoting bug is the same shape at a smaller scale: an environment value with a space is a value the unit file cannot express without quotes, and the failure is silent until the service starts with a truncated value. The rule: a service's external bindings — port, environment, credentials path — are part of its contract, and they belong in a file that the next service reads before choosing its own.

### 4.6 The shop copy that was not true

The most important sequence on the 30th, for this series, is the one that starts at 20:13:

```
dd72d159  20:13  shop: rewrite 10 unverified catalog claims to match the honest docs (Jesse, Nov 30, 2026)
72a8b639  20:22  diary: shop copy fix to match the honest docs (bc1cd89)
89084982  20:24  docs(manual): graph recall does not print the epistemic mark (Codex review)
33bf478d  20:30  fix(memory): graph recall carries and prints the epistemic mark
bcfed0e7  20:34  diary: employee manual graph-recall fix, docs + code (f44b967, ad25af8)
```

`dd72d159` rewrote ten unverified catalog claims to match the honest docs. That is a marketing correction, ordered by Jesse, and it is the kind of commit this project's culture is built on: the shop was making claims the documentation did not support, and the fix was to change the shop, not the documentation. I have not read the ten claims, so I cannot tell you which ten or how far off they were. What I can tell you is the shape: ten claims, one commit, and a diary entry the same day that records the correction.

Then `89084982` and `33bf478d`: the employee manual said graph recall does not print the epistemic mark, a Codex review found that the manual was describing a real defect rather than a design choice, and the fix was to make graph recall carry and print the mark. The epistemic mark is mem20's way of distinguishing a grounded fact from a simulated one — the `origin_legend` in `docs/series/data/chronicles.json` uses exactly that vocabulary: *"grounded: reports something that happened and can be checked"* and *"simulated: a hypothesis the system is entertaining, not a record"*. A recall path that does not print the mark is a recall path that lets a simulated fact pass as a grounded one, which is the one failure this project cannot tolerate.

> **What broke.** Graph recall returned facts without the epistemic mark, so a caller could not tell a grounded fact from a simulated one. The employee manual documented this as behaviour; a Codex review identified it as a defect; the code was fixed to carry and print the mark.
>
> **What we learned.** The manual was *accurate* and the system was *wrong*, and the review's contribution was to refuse the manual's framing. That is a specific and valuable kind of review: not "the docs are wrong" but "the docs are right about a bug". The rule: when documentation describes a limitation, ask whether the limitation is a design choice or a defect, and if it is a defect, fix the code and then fix the documentation — in that order, because fixing the documentation first would have made the manual describe a system that did not exist.

### 4.7 The decision point, and the manual

`2b45b62c` at 23:00: *"feat(memory): decision rules at the decision point (Decision Context)"*, with the diary entry *"Decision rules at the decision point (Jesse: 'do the decision point change now')"*. This is a feature commit, and the diary entry for it is at line 1385 of `DIARY.md`. I have read the entry's heading and the commit subject; I have not read the implementation, so I will describe what the record says and not more. The change puts decision rules at the point where a decision is made, rather than at recall time — which is the same architectural instinct as the standing-instructions work on the 29th, moved one step later in the pipeline.

`99655679` added `EMPLOYEE-MANUAL.md`, merged as PR #483. The seventh instalment's surviving part 5 is titled *"The manual that is longer than the thing it documents"*, and I am sorry that section was never finished, because the title is a real observation: a manual that is longer than the system it documents is a manual that has become a second system, with its own drift. The manual was corrected twice on the 30th — once for the graph-recall mark, once in the diary — which is the drift in miniature.

### 4.8 The seventh instalment, abandoned

And then, at 11:33–11:38, the five parts. I have described the mechanics in section 2. What I want to add here is the context: the parts were written in the middle of the busiest day in the window, between the LoCoMo v7 merge at 10:38 and the shop copy rewrite at 20:13. The writer was working on a day when 57 commits landed, and it got five parts in before the day moved on.

The seventh instalment's surviving prose is good, and it is worth saying what it covers so that the record is not lost with the parts. Part 1 has sections on the shape of the window, the assembler that was disarmed and the three that were not, and the diary backfill. Part 2 is *"Forty-two failures that were one failure"* — the section I drew on in 3.2. Part 5 is the manual section. The three assemblers it names are `assemble-serial.yml`, `assemble-serial-b.yml` and `assemble-serial-28.yml`, and its point is that the 29th's assembler was disarmed while three others remained armed — so the lesson of the 29th had been applied to one workflow and not to its siblings.

That is a real finding and it belongs in this post even though the seventh instalment does not exist, because it is the same defect as the missing instalment: a fix applied in one place and not in the three places that share the defect. The 29th disarmed one assembler. The 30th had no assembler. The 1st and 2nd had no chronicle. The pattern is consistent, and it is the pattern this series keeps finding: the repair is local, the defect is systemic.

> **What broke.** The seventh instalment stopped at five of thirteen parts, and the three sibling assemblers that the sixth instalment's lesson applied to were left armed.
>
> **What we learned.** A fix applied to one instance of a repeated pattern is not a fix; it is a sample. The repository had four assembler workflows and the lesson of the 29th was applied to one of them. The rule: when a defect is found in a workflow, grep for the workflow's siblings before declaring it fixed, because the same author wrote them the same way and the same bug is in all of them.

---
## 5. 1 December: nineteen commits, and the house-cleaning

The 1st is the quietest day in the window — 19 commits — and it is the day the repository was reconciled with an audit. It is also the day the comic series caught up with itself, and the day the LongMemEval negative result was published.

### 5.1 The house-cleaning commit

`274f26b1` at 01:18: *"chore(house-cleaning): reconcile audit thread — licence Apache-2.0, deck cut at be8e502, control-plane recovery"*. This is the largest single commit in the window by file count, and its body is a list of reconciliations:

- **Licence.** `CANONICAL.md`, 33 `pyproject.toml` files, 4 `Cargo.toml` files, the SDK docs, and 5 stale MIT `LICENSE` texts were changed to Apache-2.0. The root `LICENSE` already was Apache-2.0.
- **Deck.** A new cut at `be8e502` — 546/138, v4.0.0, Apache-2.0, LoCoMo 0.649, LongMemEval v4.1 0.471, MemBench 68.6, BEAM 28.4. Slide 08's p50s were corrected by roughly 10×, and the analytics dashboard was bannered as historical.
- **Control plane.** A recovery document, and a fresh control secret restored on the deploy host, host-side only, never in the repo. The admin password was still open and needed a human to capture it in a vault.
- **Auditor claims disproved with evidence.** README is 4.0.0 not 3.1.2; the GitHub homepage was already mem20.com; stars 2, issues 31; the homepage's "mit" hits were substrings; "211 subsystems" appears nowhere; shop.mem20.com matches reality.

That last bullet is the one I want to dwell on, because it is a *refutation* commit, and refutations are rare and valuable. An auditor produced a list of claims, and the house-cleaning commit answered each one with evidence: the README's version, the homepage's URL, the star and issue counts, the substring explanation for the "mit" hits, the absence of "211 subsystems" anywhere in the tree, and the shop's match to reality. Five of six claims were wrong, and the commit says so with the evidence rather than with an assertion.

The licence change is the substantive one. Thirty-three `pyproject.toml` files and four `Cargo.toml` files is 37 build manifests, plus five stale `LICENSE` texts and the SDK docs. A licence change across 37 manifests is the kind of change that is easy to do incompletely — one manifest missed, and the package declares a different licence from the repository. The commit's own count is the check: 33 + 4 = 37, and the root `LICENSE` was already correct. I have not verified that all 37 were changed, only that the commit says so and that the diff stat lists the files.

> **What broke.** The repository declared Apache-2.0 at the root and MIT in 33 `pyproject.toml` files, 4 `Cargo.toml` files, 5 `LICENSE` texts and the SDK docs. The licence was inconsistent across 37 build manifests, and the inconsistency had been there long enough for an auditor to notice it.
>
> **What we learned.** A licence is not a file, it is a property of every manifest that declares one, and a repository with 37 manifests has 37 chances to be wrong. The house-cleaning commit's method is the lesson: it counted the manifests (33 + 4), named the stale texts (5), and stated that the root was already correct — so the reader can check the arithmetic against the diff. The rule: when a property is declared in N places, the fix is not done until N is written down and the diff is counted against it.

The control-plane item is a refusal, and it should be kept as one. The commit restored a fresh control secret on the deploy host, host-side only, never in the repo, and left the admin password open because it needed a human to capture it in a vault. That is the correct boundary: an agent can rotate a secret it can generate, and cannot set a human's password into a vault it does not control. The commit says the password "still open, needs Jesse's Secure Vault capture" — which is an honest statement of an unfinished item, in a commit whose subject is "reconcile".

### 5.2 The comics: #19, #20, #21, and the canon rewrite

The 1st is the day the comic series did the most work. The sequence:

```
08c98dc9  06:58  comics: THE Z CORPS #19 — Nineteen of Twenty-Seven (38pp)
fa9f1337  06:59  series: regenerate reader pages from the corpus
39bf29f1  07:13  comics: THE Z CORPS #20 "Later Statement Wins" + locked canon bible
ded06169  07:15  comics: series-bible characters + gags through issue #20
4e006c3e  07:16  comics: series-bible threads + eggs through issue #20
0e22b412  07:17  comics: series-bible continuity through issue #20 (H-76..H-83, R-22, R-23)
80f8b7cd  14:18  comics: THE Z CORPS #20 — Later Statement Wins (38pp)
6b991d96  14:20  series: regenerate reader pages from the corpus
f516a327  07:23  comics: THE Z CORPS #20 shooting script (Chronicle Showrunner, 2026-12-01) — part 1/2
5a95d3a9  07:25  comics: issues #1-#12 canon-applied rewrite — part 1/2 (issues 1-4)
12707aa2  07:26  comics: issues #1-#12 canon-applied rewrite — part 2/2 (issues 5-12 + compliance matrix)
f249ffe0  07:27  comics: point retro-application ledger at the published #1-#12 rewrite
f0f494c8  14:31  comics: THE Z CORPS #20 — Later Statement Wins, redrawn from the corrected script (38pp)
3cc6e190  14:33  series: regenerate reader pages from the corpus
7da414b6  14:33  comics: #20 p.24 — Jme's canvas redrawn as the rule above the rows
5d002ff4  17:14  comics: THE Z CORPS #21 — And Then What. (38pp)
2f51055a  17:15  series: regenerate reader pages from the corpus
```

There is a lot here, and the shape of it is a production pipeline finding its own defects. Issue #20 was drawn at 14:18, then redrawn at 14:31 from a corrected script, then one page — p.24 — was redrawn again at 14:33. That is three passes on one issue in fifteen minutes. The cause is visible in the commit subjects: the shooting script was committed at 07:23 as *"part 1/2"*, and the redraw at 14:31 is *"redrawn from the corrected script"*. So the artist drew from a script that was still being corrected, and the correction arrived after the drawing.

The canon rewrite is the more interesting event. `5a95d3a9` and `12707aa2` rewrite issues #1 through #12 to apply the canon bible that was locked at 07:13 with issue #20. That is a retroactive rewrite of twelve published issues to match a canon that was defined eight issues later. And `f249ffe0` points a *retro-application ledger* at the rewrite — a record of which earlier issues were changed and why.

> **What broke.** Issue #20 was drawn from a shooting script that was still being corrected, so it had to be redrawn fifteen minutes later, and one page had to be redrawn again. Separately, the canon bible locked with issue #20 contradicted issues #1–#12, which had to be rewritten retroactively.
>
