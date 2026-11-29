`ae5127a8`). One is still open (#477). Three were not addressed. And the sixth — a runtime restart wiping
the store — is the kind of thing that only a benchmark that runs for hours will find, because a short test
never restarts the runtime.

> **What broke.** The first LoCoMo run scored F1 0.071 because the reader was a deterministic
> sentence-picker, not because retrieval failed. The first LongMemEval run reported judge accuracy 0.560
> because the LLM judge was asked to rule on abstentions and marked "I don't know" correct against
> answerable golds 20 times, and because the reader was not shown dates, which made temporal questions
> unanswerable by construction.
>
> **What we learned.** A benchmark score is a statement about a pipeline, and a pipeline has at least three
> parts: the retriever, the reader, and the judge. A number that moves can be moving because any of the
> three changed. The LoCoMo report isolates the reader by holding the facts fixed and swapping the reader
> (0.071 → 0.492 on identical retrieval). The LongMemEval report isolates the judge by making abstention
> verdicts deterministic and re-scoring (0.560 → 0.36 corrected, 0.420 clean). Both reports publish the
> superseded number alongside the corrected one, because a corrected number without the number it corrected
> is a claim that the first measurement never happened. The project's own rule — a partial pass is not a
> clean pass — applies to benchmarks as much as to tests: a score with a known judge bug is not a score, and
> the honest thing is to publish both and say which one you believe.

---

## 12. The 500-character cap

`dadc3997` is the commit behind PR #479, merged as `fc0faa88`. Its subject is *"mem20: raise fact content
cap 500 → 5000 on ingest/recall paths"*, and its body is a model of stating a defect precisely:

> LoCoMo retrieval was capped by the 500-char fact truncation: every recalled fact was cut to 500 chars
> while evidence turns average 1,206 chars, and the benchmark harness had to chunk turns into <=480-char
> pieces as a workaround. `remember()` never truncated on ingest — the ledger always held the full text; the
> caps were all recall-side.

That last sentence is the diagnosis, and it is the opposite of what the symptom suggested. The symptom was
"facts are truncated". The obvious inference was "ingest truncates them". The actual cause was that ingest
stored the full text and every recall path truncated on the way out. The ledger was complete; the reader was
cutting.

The six sites:

> Changed at six sites: `_fact_line` (`mcp/memory_tools.py:318`), `recall_graph` / `recall_semantic` /
> `recall_hybrid` BM25 half (`memory_engine/memory.py:1664, :3790, :3872`), timeline grounded + simulated
> (`memory_engine/temporal.py:79,99`). Summary/OCR/audio previews and unrelated caps deliberately left alone.

Six sites, each named by file and line. And the deliberate non-changes are named too: the summary, OCR, and
audio-transcription previews are display snippets, not fact content, so they keep their caps. The LoRA RAG
`context` cap and unrelated error-text caps were also left. That is a change that knows the difference
between a fact and a preview.

The test result is stated as a before-and-after with the pre-existing failures held constant:

> Tests: baseline 5 failed / 216 passed / 1 skipped (memory_engine, the 5 known pre-existing failures) + 69
> passed (mcp/tests); after the change, identical. No new failures.

And then a parenthetical that shows the branch was rebased mid-flight:

> (The 5 pre-existing failures were fixed at root cause by a separate change, `e941605`, while this branch
> was in flight; rebased onto `ae2f97d` and re-tested there: memory_engine 225 passed / 1 skipped / 0
> failed, mcp/tests 69 passed.)

So the branch was written against a tree with five failures, rebased onto a tree with zero, and re-tested.
The commit records both test results because both were true at different times. That is the kind of detail
that a reader can check and a writer cannot fake.

The LongMemEval report shows what the cap was doing in practice:

> **500-char recall truncation bites on real values.** A mortgage pre-approval "$400,000" was stored as
> "$400,0" — the ingest-side 500-char cap cut the number mid-value. Evidence turns average 1,206 chars
> (median 549), so the reader only ever sees the first 500 chars of any turn.

A mortgage pre-approval of `$400,000` became `$400,0`. That is not a truncation; that is a wrong number. And
the report's own diagnosis is slightly wrong in a way worth noting: it says "the ingest-side 500-char cap",
but `dadc3997`'s body says `remember()` never truncated on ingest and the caps were all recall-side. The
report was written before the fix and attributed the truncation to ingest; the fix commit corrected the
attribution. Both are in the repository, and the later one is right.

> **What broke.** Every recalled fact was truncated to 500 characters, while evidence turns average 1,206
> characters. A mortgage pre-approval of `$400,000` was recalled as `$400,0`. The benchmark harness had to
> chunk turns into 480-character pieces to work around it, which changed the granularity of every retrieval
> measurement.
>
> **What we learned.** The symptom pointed at ingest and the cause was in recall. Six separate call sites
> each truncated independently, so there was no single place to fix and no single place to look. The lesson
> is the one the commit's own body states: *"`remember()` never truncated on ingest — the ledger always held
> the full text; the caps were all recall-side."* When a value is wrong on the way out, check whether it was
> wrong on the way in before you change the writer. Here the writer was innocent and six readers were
> guilty, and changing the writer would have fixed nothing.

---

## 13. The recall that matched whole sentences

`ae5127a8` fixes #475, and it is the smallest fix in the window with the largest conceptual content.

The defect: `_memory_shared_recall` filtered with whole-query substring matching. So a natural-language
question — "What is the gate code?" — matched zero rows even when every word of the answer was in the fact,
because the fact did not contain the literal string "What is the gate code?".

The fix, from the DIARY:

> Fixed with word-level matching: query tokenized with the engine's own `_bm25_tokens` (tokenizer shared
> with the BM25 index), stopwords dropped, rows scored by number of distinct query words present as whole
> tokens, best first, capped at k. ANY-word matching by design — a question's framing words are never in the
> fact, so ALL would still miss; ranking keeps the best fact on top. Single-word/keyword queries behave as
> before; a query with no content words falls back to the old substring match.

"ANY-word matching by design" is the decision that makes this a fix rather than a different bug. The
alternative — require all query words to be present — would fail for the same reason the substring match
failed: a question contains framing words ("what", "is", "the") that are never in the fact. ANY-word
matching with ranking means a fact that contains three of the five content words ranks above a fact that
contains one, and the best fact is on top. That is not a precise retrieval algorithm; it is a retrieval
algorithm that works for the case it was written for, and the DIARY says so.

Two adjacent defects were fixed in the same change, and both are the kind that only show up when you look:

> Two adjacent defects fixed in the same change: `_namespace_content_rows` returned only the k most recent
> rows before filtering (matches past the first k were invisible), so the filter now runs over the whole
> fetched pool (up to 200) and the k cap applies after ranking; and an empty match printed a header with
> zero rows, so it now says plainly "No memories found in namespace: ... matching '...'".

The first is a filter-order bug: filter-then-limit is correct, limit-then-filter silently drops matches. The
second is a display bug: a header with zero rows looks like a result with no content, which is
indistinguishable from a bug. Saying "No memories found" is not cosmetic; it is the difference between "the
system found nothing" and "the system is broken".

The tests:

> 5 new tests in `tests/test_namespace_acl.py` (issue repro sentence query, keyword still works, best-match
> ranking, honest empty result, k cap after ranking); 14/14 pass. Full `tests/` in mem20-venv: 186 passed /
> 6 failed, the 6 being pre-existing `test_llm_fallback` failures, identical failing set on the clean tree
> (verified by stash comparison); `mcp/tests` unit 31 passed both ways. No regressions.

"Verified by stash comparison" is the method: stash the change, run the suite, compare the failing set. If
the failing set is identical, the change introduced nothing. That is a stronger claim than "no new
failures", because it names the six that were already failing and proves they were already failing.

> **What broke.** `memory_shared_recall` matched the whole query as a substring, so any natural-language
> question returned zero rows. Two adjacent defects made it worse: the row filter ran after the k-limit, so
> matches past the first k were invisible, and an empty result printed a header with no rows, which looked
> like a broken tool rather than an empty one.
>
> **What we learned.** A substring match is a match for a search box and not for a question. The fix is not
> "use a better algorithm"; it is "tokenize the query the same way the index tokenizes the corpus, drop the
> words that are never in a fact, and rank by how many of the rest are present." The engine already had the
> tokenizer — `_bm25_tokens` — and the fix reused it rather than writing a second one. A second tokenizer
> would have drifted from the first, and the drift would have been invisible until a query matched in one
> and not the other.

---

## 14. Two comics and a gap that is documented

`b519750f` and `a95dc9b6` are issues #16 and #17 of *The Z Corps*, each 38 pages, each followed within
thirty seconds by a `mem20 series build` commit that regenerates the reader pages.

The commits are small and the PDFs are large:

```
$ git show --stat b519750f
 comics/the-z-corps/README.md                       |    3 +-
 .../THE_Z_CORPS_16_SHE_PAINTED_THE_DOOR.pdf        |  Bin 0 -> 5568693 bytes
 .../issue-16/THE_Z_CORPS_16_Shooting_Script.md     | 1715 ++++++++++++++++++++
 3 files changed, 1717 insertions(+), 1 deletion(-)

$ git show --stat a95dc9b6
 comics/the-z-corps/README.md                       |    3 +-
 .../issue-17/THE_Z_CORPS_17_Shooting_Script.md     |  145 +++++++++++++++++++++
 .../issue-17/THE_Z_CORPS_17_WHERE_IT_GOES.pdf      |  Bin 0 -> 5409866 bytes
 3 files changed, 147 insertions(+), 1 deletion(-)
```

Issue #16's shooting script is 1,715 lines. Issue #17's is 145. Both produce a 38-page PDF. The difference
is not a defect; it is two different documents — one a full page-by-page script, one a shorter treatment —
and the PDF is the deliverable in both cases.

The interesting thing about the comics in this window is the gap at #14, and the way the repository handles
it. The README says:

> **Gap at #14.** Issue #14, *Destination*, was drawn and delivered as a standalone art package (cover,
> model sheet, 38 rendered pages, continuity tables) rather than committed to this corpus, so there is no
> `issue-14/` directory. Its scripted content — the van, the blank list line, Jme — is referenced throughout
> #15, #16 and #17. The directory numbering here skips it rather than renumbering #15 down.

And the tree confirms it:

```
$ ls -d comics/the-z-corps/issue-*
issue-01 issue-02 issue-02-variant-covers issue-03 issue-04 issue-05 issue-06 issue-07 issue-08
issue-09 issue-10 issue-11 issue-12 issue-13 issue-14 issue-15 issue-16 issue-17
```

There *is* an `issue-14/` directory, and it contains exactly one file:

```
$ git ls-tree -r --name-only HEAD comics/the-z-corps/issue-14/
comics/the-z-corps/issue-14/THE_Z_CORPS_14_Shooting_Script.md
```

So the README says "there is no `issue-14/` directory" and there is one, containing the shooting script. The
README's claim is about the *art* — the PDF and the rendered pages — and it is true that there is no
`THE_Z_CORPS_14_*.pdf` in the directory. But the sentence as written is false about the directory, and a
reader who checks will find a directory. This is a small documentation defect, and I am recording it rather
than fixing it, because the chronicle does not edit the repository.

The `comic-issues.json` data file has a related inconsistency. At the frontier it says:

```
$ python3 -c "import json;d=json.load(open('docs/series/data/comic-issues.json'));print(d['updated'],d['counts'],len(d['issues']))"
2026-11-21 {'issues': 16, 'ready': 16} 16
```

Sixteen issues, sixteen ready, and the `updated` field says 2026-11-21 — eight days before the file was last
written. The `updated` field is hard-coded in the generator:

```
$ grep -n '"updated"' docs/series/_build.py
167:        "format": "sequential art, numbered issues", "updated": "2026-11-21",
184:        "cadence": "per installment", "updated": "2026-11-21",
```

So every regeneration writes `"updated": "2026-11-21"` regardless of when it ran. The counts are computed
(`len(its)`), and the date is a literal. That is a generated file that is half-generated: the numbers are
live and the date is frozen. A reader who trusts `updated` will believe the file has not changed since 21
November, when in fact it changed twice on 29 November.

The counts themselves are correct and they move:

```
$ git show 17d422e6:docs/series/data/comic-issues.json | python3 -c "..."
counts {'issues': 14, 'ready': 14} len 14 nums [11, 12, 13, 15]
$ git show a0ba384e:docs/series/data/comic-issues.json | python3 -c "..."
counts {'issues': 15, 'ready': 15} len 15 nums [12, 13, 15, 16]
$ git show aeea0012:docs/series/data/comic-issues.json | python3 -c "..."
counts {'issues': 16, 'ready': 16} len 16 nums [13, 15, 16, 17]
```

Fourteen, then fifteen, then sixteen. Each comic adds one. The numbering skips 14 in the JSON as it skips
14 in the directory listing, and the README explains why. The count is "issues present in this corpus", not
"highest issue number", and the two differ by one because of the gap.

> **What broke.** The comics README says "there is no `issue-14/` directory" and there is one, containing
> the shooting script. The `comic-issues.json` `updated` field is a hard-coded literal in the generator, so
> it says 2026-11-21 on a file that changed twice on 29 November.
>
> **What we learned.** A generated file with one hard-coded field is a file that will lie about exactly that
> field. The counts are computed and correct; the date is a literal and wrong. The fix is one line in
> `_build.py` — `"updated": datetime.date.today().isoformat()` — and it was not made, which means the next
> regeneration will write 2026-11-21 again. The README sentence is a different kind of error: it is true
> about the art and false about the directory, and the two were conflated in one sentence. "There is no
> issue-14 art in this corpus" would have been true. "There is no issue-14 directory" is checkable and
> false.

---

## 15. The reader pages that regenerate from the corpus

`a0ba384e` and `aeea0012` are the two `mem20 series build` commits, and their bodies are identical:

> Generated by `docs/series/_build.py` from the finished comic PDFs and the chronicle chapters. Index pages,
> JSON feeds and RSS are written in the same pass so they cannot disagree.

"Written in the same pass so they cannot disagree" is the design principle, and it is the right one. The
alternative — generate the index in one script and the JSON feed in another — is how a site ends up with an
index that lists seventeen issues and a feed that lists sixteen. One pass, one source, one output set.

The counts at the frontier:

```
$ ls docs/series/chronicles/*.html | wc -l
36
$ ls docs/series/comic/*.html | wc -l
17
$ grep -o "issue-[0-9]*\.html" docs/series/comic/index.html | sort -u | wc -l
16
```

Thirty-six chronicle pages, seventeen comic pages, sixteen issue links in the comic index. The seventeen
comic HTML files are sixteen issues plus the index page itself. The sixteen links are the sixteen issues in
`comic-issues.json`. The arithmetic is consistent, and it is consistent because one script wrote all of it.

The chronicle count is thirty-six, and this instalment will be the thirty-seventh chapter if the build runs
after it lands. That is a number that will be wrong by the time anyone reads it, which is the nature of a
count of a growing corpus. The report says thirty-six at `aeea0012`, and that is what it was.

> **What broke.** Nothing in this pair. The regeneration is the part of the window that worked as designed:
> one pass, one source, index and feed and RSS written together.
>
> **What we learned.** The lesson is the one the commit body states, and it is worth keeping because it is
> the exception in this post: *"Index pages, JSON feeds and RSS are written in the same pass so they cannot
> disagree."* Most of the failures in this window are two things that were supposed to agree and did not —
> the docs and the workflows, the model and its output, the ledger and its reader, the README and the
> directory. The series build is the one place where the agreement is structural rather than asserted, and
> it is the one place with no defect.

---

## 16. The gate that is red for two different reasons

The `artifact evidence` check is red at the baseline and red at the frontier, and the previous instalment
concluded that it is red structurally. That conclusion is half right, and the half it gets wrong is worth
correcting.

The gate's own docstring states its rule:

> Fails a **delivery** unless it carries a committed artifact:
>
>   * a 40-character SHA of a pushed branch (verified as a real commit object reachable in the repository), or
>   * a permanent URL (`https://static.teamily.ai/sites/...` or `/files/...`) that is committed under `docs/`.

And it defines a delivery as a first-parent, non-merge commit that authors changes onto the trunk. Merges
are exempt, because a merge authors nothing of its own. CI-machinery-only commits are exempt, because a
lockfile or a workflow is not an artifact.

At the baseline `dc576c96`, the check is red. At the frontier `aeea0012`, the check is red. But the reasons
are different, and the difference is the point.

At `dc576c96`, the red is the structural one the previous instalment described: a direct push to `main`
whose range includes commits that predate the rule. The gate inspects the range and finds deliveries with no
evidence, and some of those deliveries are older than the gate.

At `b519750f` and `a95dc9b6`, the red is different. Those are comic commits. They change
`comics/the-z-corps/README.md`, a PDF, and a shooting script. They carry no 40-character SHA and no `docs/`
permanent URL. I ran the gate against one of them:

```
$ python3 scripts/check_artifact_evidence.py --range b519750f~1...b519750f --repo .
event: auto
range: b519750f~1...b519750f
authored commits on the trunk line: 1
  b519750fe12c9dfd24febcc1f24a92e4fc1551ef
changed files in range: 3
verified branch-SHA evidence: 0
docs/ permanent-URL evidence: 0
::error::no committed artifact evidence found in this delivery.
```

That is not a structural red. That is a comic that was delivered and did not carry the two things the gate
accepts. The gate is doing exactly what it was written to do, and the comic is exactly the kind of delivery
it was not written to accommodate.

The distinction matters because the two reds call for different responses. A structural red calls for
fixing the gate's range logic. A comic red calls for deciding whether a comic is a delivery that needs
evidence, and if it is, what evidence a comic can carry. The repository has not made that decision, so the
gate keeps failing on comics, and the failure is indistinguishable in the check-run list from the structural
failure.

There is a third red in the window that is neither: `5deaaad8` and `66b59ee7` are both red on `artifact
evidence`, and both are commits that add real code or real scaffolding. `5deaaad8` adds three `domain.py`
files. `66b59ee7` adds the assembler trigger. Neither carries a SHA or a `docs/` URL. So the gate is red on
a code fix, red on a comic, and red on a trigger file, and all three look the same in the check-run list.

> **What broke.** The `artifact evidence` gate is red at both ends of the window, and the previous
> instalment attributed both reds to one structural cause. They are at least three causes: a range that
> includes pre-rule commits, a comic delivery that carries no evidence, and a code fix that carries no
> evidence. The check-run list shows one name for all three.
>
> **What we learned.** A gate with one name and several failure modes is a gate that trains its readers to
> ignore it. The previous instalment's conclusion — "it fails structurally" — was a reasonable inference
> from two data points and it was wrong about the comics. The fix is not to weaken the gate; it is to make
> it say which rule it failed, the way `check_artifact_evidence.py` already prints `EXEMPT` and the reason
> when a delivery has nothing to evidence. A red that says "comic delivery, no evidence, and comics are not
> in the evidence policy" is actionable. A red that says "no committed artifact evidence found" is not.

---

## 17. What the two days actually were

Strip the commit messages and the check-runs and the two days have a shape.

The first day, 28 November, is repair. `5deaaad8` fixes six tools that had never worked. `e3335991` swaps a
truncated video for a playable one. `c04a5233` cross-links three sites. The assembler runs and succeeds.
Nothing new is built; three things that were broken are made to work.

The second day, 29 November, is construction. `e1bdd861` fixes the ledger. `e9416059` fixes the stamp and
five tests. `fc24c213` publishes benchmarks. `fc0faa88` raises the cap. `1e846f00` wires nineteen tools.
`57ce1c83` and its three pin commits move the surface. `d2d90777` syncs the Perl SDK. `b519750f` and
`a95dc9b6` ship two comics. The surface goes from 527/135 to 546/138, and the number of things that work
goes up by more than nineteen, because six of the 527 did not work before.

The two days are also a study in how a repository's own rules interact. The surface moved in one commit and
the pins moved in four, because the push automation cannot touch workflows. The finance model went stale
because its check is path-scoped to a directory the surface does not touch. The inventory picked up host
paths because it was regenerated on a machine with a home-directory venv. The assembler fired twice because
it was never disarmed. The comic gate went red because a comic is not a code delivery. None of these is a
mistake in the code. All of them are mistakes in the machinery around the code, and all of them are written
down.

That is the thing worth saying about this window. The code changes are good. The nineteen tools are real,
the ledger fix is correct, the benchmark reports are honest, the cap fix is precise. The failures are all in
the seams — the places where one system's output becomes another system's input, and the two do not agree
about the format. The repository caught most of them, wrote down all of them, and fixed the ones that
mattered. The ones it did not fix are still red at the frontier, and this post says so.

---

## 18. Corrections to earlier instalments

**Correction 1 — the fifth instalment's `artifact evidence` diagnosis.** `serial-2026-11-28.md` §14
concluded that the `artifact evidence` check "fails structurally" because "the check's range includes
pre-rule commits on every direct push to `main`". That is true of the baseline `dc576c96` and it is not the
whole truth at the frontier. At `b519750f` and `a95dc9b6` the check fails because a comic delivery carries
neither a 40-character SHA nor a `docs/` permanent URL, which is a different failure with the same name. The
fifth instalment's diagnosis was correct for the commit it examined and was generalised too far. Corrected
in §16.

**Correction 2 — the fifth instalment's "three missing `domain.py` files".** §17 of the fifth instalment
listed "The three missing `domain.py` files. Confirmed absent at the frontier. Whether they are being
written elsewhere is not established." They were written the next morning, in `1e846f00`, and the fifth
instalment's uncertainty was correct at the time. The three are `episodicmemorygraphz`,
`faultcontainmentcellsz`, and `memorytimemachinez`, and they are present at `aeea0012`. Recorded because the
fifth instalment left the question open and this one can close it.

**Correction 3 — the fifth instalment's `mem20gapz` note.** §17 said "The `mem20gapz` subsystem. Same as
above. It does not exist at `dc576c96`." It still does not exist at `aeea0012`:

```
$ ls -d mem20gapz
ls: cannot access 'mem20gapz': No such file or directory
```

No correction needed; recorded because the figure was re-checked rather than carried.

**Correction 4 — the fifth instalment's `617013d9` note.** §17 said "The 3,800 lines in `617013d9`. They are
absent from the tree at the frontier. Whether they were re-landed under a different path, or lost, is not
established by anything I read." `617013d9` is *"chore: remove mem20comicz skeleton (Teamily to rebuild)"*,
dated 2026-11-23, and it removes `mem20comicz/` rather than adding 3,800 lines. The fifth instalment's
description of that commit as adding 3,800 lines is wrong; the commit removes a skeleton. `mem20comicz/` is
still absent at `aeea0012`. Corrected here.

**Correction 5 — a figure in this post's own first draft.** The first draft of §1 said the window was
"twenty-seven commits by five author identities" and then listed the authors without noting that
`mem20-naration-bot` is the assembler and not a person. The count is right — five identities — but the
sentence implied five contributors. One of the five is a bot that ran once. Corrected in place.

---

## 19. What is not verified

Stated plainly, in the project's own register.

- **The live site.** `mem20.com` gained a benchmarks section in `fc24c213` and cross-links in `c04a5233`. I
  did not fetch the site in this session. Whether the deployed page matches the committed HTML is
  unverified.
- **The publish host.** Nothing in this post describes a deployment. The publication history of the chronicle
  itself is outside this window's sources.
- **The `__probe_write_test` branch.** The assembler's second run has head branch `__probe_write_test` and
  head SHA `d2d90777`. That branch does not exist in the clone (`git branch -a` lists only `main` and
  `origin/main`), and `git log __probe_write_test` fails with "unknown revision". Whether it was deleted
  after the run, or never pushed as a branch, is not established.
- **Why the assembler fired.** The workflow's only push trigger is a path filter on
  `.assemble-trigger-28`, and that file is absent at `d2d90777` and its parent. Why a push to
  `__probe_write_test` fired it is not established by anything I read. The failure and its cause are
  established; the trigger is not.
- **`build-and-publish`, `preflight`, `Conformance (faiss)`, `Conformance (memory)`.** All four are red on
  `57ce1c83`. I did not diagnose any of them. They may be consequences of the surface move, of the host
  paths, or of something else. I am not guessing.
- **The 22 remaining sub-package test failures.** The DIARY says 22 remain across six suites, baseline 34,
  fixed 12, broke 0. I did not run those six suites in this session. The figure is **quoted** from the
  DIARY.
- **The 560 host paths in `toolchest/inventory.json`.** I counted them at the frontier and in `57ce1c83`.
  Whether any of them are load-bearing — that is, whether some code reads the absolute path and would break
  if it were normalised — is not established.
- **The comic PDFs.** I did not open either PDF. The page counts (38 each) are **quoted** from the commit
  subjects and the `comic-issues.json` data. Whether the PDFs render as 38 pages is unverified.
- **The benchmark scores.** Every score in §11 is **quoted** from the two reports. I did not re-run either
  benchmark. The reports state their own samples, readers, judges, and weak spots, and I have reproduced
  those statements; I have not independently verified the numbers.
- **The `episode-01.mp4` duration.** `e3335991`'s body says 1320.07s, 640x360, 84,090,504 bytes, sha256
  `231e1ad0...`. The file at the frontier is 84,090,504 bytes and its sha256 is
  `231e1ad0a361c155b50812c36f74451f73ddbba9d78168e4b7e0c07d23f5b349`, which matches. `ffprobe` is not
  installed in this sandbox, so I could not verify the duration or the codec. The size and hash match; the
  duration is **quoted**.

---

## 20. Sources read in this run

Repository: `github.com/bythewayz66-glitch/mem20`, full clone, `main` = `aeea00123e9c2fa66abb79ea6dc345f35a86cc0c`,
baseline `dc576c96ca3588afe6f34ef334775081b479fbae`. Twenty-seven commits in the window.

Read in full or in the sections cited:

- `docs/controlfiles/DIARY.md` — the 2026-11-28 and 2026-11-29 sections, including the 6-system wiring entry
  (lines 1498–1628) and the Perl SDK sync entry (1629–1655), quoted throughout.
- `docs/controlfiles/failures.md` — the failure ledger, 289 lines at the frontier, including the three
  2026-11-29 entries for #476, the five pre-existing failures, and #470.
- `DIARY.md` (root) — the 2026-11-29 entries for #475, the 500→5000 cap, the benchmarks, the ledger
  rotation, and the stamp fix.
- `mem20kilnz/failures.md` — the kiln failure ledger, 757 lines.
- `docs/benchmarks/locomo-2026-11-29.md` — the full report, including the 7.1 first run and the six defects.
- `docs/benchmarks/longmemeval-2026-11-29.md` — the full report, including the judge bug and the v1→v2
  correction.
- `.github/workflows/assemble-serial-28.yml` — the one-shot assembler, its header comment, and its trigger.
- `.github/workflows/finance-model-drift.yml` — the path filter and the surface assertion.
- `.github/workflows/ci.yml` — the `syntax` job, the banned-host-path rule, and the secret scan.
- `.github/workflows/pr-gate.yml` — the `hygiene` job and its host-path rule.
- `.github/workflows/contrib-evidence.yml` — the PR-body evidence gate.
- `scripts/check_artifact_evidence.py` — the gate's docstring and its two acceptance criteria.
- `docs/series/_build.py` — the hard-coded `updated` field at lines 167 and 184.
- `docs/series/data/comic-issues.json` — the counts and the issue list at three revisions.
- `comics/the-z-corps/README.md` — the gap-at-#14 note and the issue table.
- `docs/finance/inputs.json`, `docs/finance/model_output.json`, `docs/finance/compute_model.py` — the
  surface pins and the regeneration diff.
- `toolchest/inventory.json` — the 560 host-path lines.
- `docs/surface.json` — `tools: 546`, `domains: 138`, `unwired_tools: []`.
- `verify_mcp.py` — `MEM20_EXPECTED_TOOLS` default 546.
- `docs/app/narrative/serial-2026-11-28.md` — the fifth instalment, for continuity and for the corrections.

Commands run against the clone: `git log` (full, `--first-parent`, `--merges`, per-day, per-author),
`git show` on 27 commits, `git diff --shortstat` and `--name-only` across the window, `git ls-tree` on
`docs/app/narrative/` at three revisions, `git hash-object` on the fifth instalment, `py_compile` on
`compute_model.py` and `verify_mcp.py` at `57ce1c83`, `python3 docs/finance/compute_model.py --check` and
`--write` at `57ce1c83`, `d2d90777`, and `aeea0012`, `python3 scripts/check_artifact_evidence.py` against
`b519750f`, and `sha256sum` on `episode-01.mp4`.

Check-runs read via the GitHub API for all 27 commits in the window, plus `dc576c96`, and the workflow-run
list for `assemble-serial-28.yml` and `finance-model-drift.yml`.

**Secrets.** No credential, key, token, connection string, private hostname or personal identifier appears
in this post. The host path `[host]/workspace/mem20-venv` is quoted because it is the defect — it is a
build-environment path that the repository's own gate rejects, and it is quoted as evidence of the gate
firing, not as a personal filesystem path. The publication host is referred to as "the publish host". The
`~/.mem20/...` store path is a documented default in the source and is quoted as such.

---

*Sixth instalment of the mem20 chronicle. Previous: `serial-2026-11-28.md`, "The Quarantine That Became the
Estate", covering 2026-11-21T23:06Z → 2026-11-28T14:27Z. This instalment covers 2026-11-28T14:27Z →
2026-11-29T17:20Z.*
