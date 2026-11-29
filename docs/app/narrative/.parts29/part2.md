Nineteen files. Twelve of them are the CURRENT_DOCS set the doc-count gate scans. Two are the finance model.
Two are the generated manifests. One is `verify_mcp.py`, whose default expectation moved from 487 to 546 —
and note that it moved from 487, not from 527, because `verify_mcp.py` had been two surfaces behind.

`57ce1c83` carries twenty-three checks. Twelve are green. Eleven are not:

```
build-and-publish -> failure
Conformance Nightly (all backends) -> skipped
Conformance (faiss) -> failure
hygiene -> failure
preflight -> failure
Conformance (memory) -> failure
Tests -> failure
suite -> cancelled
finance model drift check -> failure
Syntax gate -> failure
MCP handshake (shallow clone) -> cancelled
```

That is the worst check-run census in the window, and it is worth being precise about what each red means,
because they are not the same kind of red.

`Tests` is the Perl SDK surface test, and it is a real, expected consequence: the 6-system wiring grew the
surface and did not regenerate `lib/Mem20/Surface.pm`. `d2d90777` fixes it, and I will come back to it.

`finance model drift check` is a real defect that `57ce1c83` introduced, and it is still red at the
frontier. That is section 7.

`hygiene` and `Syntax gate` are both consequences of one file, `toolchest/inventory.json`, and that is
section 8.

`build-and-publish`, `preflight`, `Conformance (faiss)`, and `Conformance (memory)` I did not diagnose. I
will say so in the unverified section rather than guess.

`suite` and `MCP handshake (shallow clone)` are `cancelled`, not `failed`. That distinction matters and the
previous instalment did not always make it. A cancelled job is not a pass. It is also not evidence of a
defect. It usually means a concurrency group cancelled it because a newer commit arrived, or a job that
depends on a failed job was skipped. Counting it as red is defensible; counting it as a failure is not.

> **What broke.** The surface moved in one commit and the pins moved in four, because the push automation
> cannot touch workflow files. For fourteen minutes the repository asserted two different tool counts in
> two different places, and every CI run in that window failed on the disagreement.
>
> **What we learned.** A number that appears in nineteen files is not one fact; it is nineteen facts that
> happen to agree. The only way to keep them agreeing is to make the check that enforces them run against
> the same source the generator writes from — which is what `scripts/surface_manifest.py --check` does, and
> why the commit could say "`--check` prints OK" while eleven CI jobs were red. The local check and the CI
> checks were asking different questions. The local check asked "do the docs match the manifest?" and the
> answer was yes. CI asked "does the Perl SDK match the manifest?" and "does the finance model regenerate
> cleanly?" and "does the inventory contain a host path?" and the answers were no, no, and yes.

---

## 7. The finance model that regenerates to a different answer

`57ce1c83` changed `docs/finance/inputs.json` from 527/135 to 546/138 and changed
`docs/finance/compute_model.py`'s assertion to match. It did not change `docs/finance/model_output.json`.
The finance drift workflow regenerates the model and fails if the committed artefacts differ from the
regenerated ones. So the workflow failed, and it is still failing at the frontier.

I reproduced it. At `57ce1c83`:

```
$ git checkout -q 57ce1c83
$ python3 docs/finance/compute_model.py --check
... (exit 0)
$ cp docs/finance/model_output.json /tmp/mo57.json
$ python3 docs/finance/compute_model.py
$ diff -q /tmp/mo57.json docs/finance/model_output.json
Files /tmp/mo57.json and docs/finance/model_output.json differ
```

`--check` passes. Regeneration produces a different file. That is the exact shape of the defect: the
checker validates the inputs, and the generator writes the outputs, and the two disagree about what the
outputs should be.

The diff is small and entirely about the tool surface:

```
102,103c102,103
<    "house_value": "487 / 129",
<    "implied_by_model": "487 / 129",
---
>    "house_value": "546 / 138",
>    "implied_by_model": "546 / 138",
212,213c212,213
<    "house_value": "487 / 129",
<    "implied_by_model": "487 / 129",
---
>    "house_value": "546 / 138",
>    "implied_by_model": "546 / 138",
231,232c231,232
<   "authority": "live JSON-RPC tools/list, generated into docs/surface.json by scripts/surface_manifest.py; CI .github/workflows/mcp-verify.yml pins 487; docs/TOOL-DOMAINS.md carries 487/129",
<   "domains": 129,
---
>   "authority": "live JSON-RPC tools/list, generated into docs/surface.json by scripts/surface_manifest.py; CI .github/workflows/mcp-verify.yml pins 487 (stale, predates the 546/138 surface); docs/TOOL-DOMAINS.md carries 546/138",
>   "domains": 138,
237c237
<   "tools": 487
```

The committed `model_output.json` said 487/129. The regenerated one says 546/138. And the committed one had
said 487/129 since `5d19a1dc`, *"fix(mcp): restore stdio server wiring and align live surface to 487/129"* —
a commit from well before this window. So `model_output.json` had been stale through the 487→527 move and
through the 527→546 move, and nobody noticed, because the finance drift workflow only runs on pushes that
touch `docs/finance/**`:

```yaml
on:
  push:
    paths:
      - "docs/finance/**"
  pull_request:
    paths:
      - "docs/finance/**"
  workflow_dispatch:
```

The 6-system wiring commit `1e846f00` did not touch `docs/finance/`. The docs commit `57ce1c83` did. So the
workflow ran for the first time in a long time on `57ce1c83`, and it found a file that had been wrong for
two surface generations.

This is the most interesting failure in the window, because it is a failure of *coverage*, not of code. The
model was correct. The inputs were correct. The generator was correct. The only thing wrong was that the
committed output had not been regenerated, and the only reason it had not been regenerated is that the
workflow that would have caught it is path-scoped to a directory that the surface changes do not touch.

> **What broke.** `docs/finance/model_output.json` carried 487/129 while the live surface was 546/138. The
> finance drift workflow regenerates the model and fails on any difference, so it went red the moment a
> commit touched `docs/finance/` — which was `57ce1c83`, the docs pin commit. The file had been stale
> through two surface generations because the workflow is path-scoped to `docs/finance/**` and the surface
> changes land elsewhere.
>
> **What we learned.** A drift check that only runs when the drifted file's own directory changes cannot
> detect drift caused by a change in another directory. The surface moved in `mcp/` and `docs/surface.json`;
> the finance model depends on the surface; the finance check watches `docs/finance/`. The dependency edge
> and the trigger edge pointed in different directions. The fix is either to add `docs/surface.json` to the
> workflow's path filter, or to make the finance model read the surface at check time rather than carrying a
> copy of it. Neither was done in this window, and the check is still red at `aeea0012`.

I should be precise about one thing: the check being red at the frontier does not mean the model is wrong.
`python3 docs/finance/compute_model.py --check` at `aeea0012` exits 0 and prints:

```
mem20 finance model - OK
  blended ACV        14000.0 USD        (house 14,000: EXACT)
  TAM                1280000000 USD  (house 1.28B: carried verbatim)
  SAM                282000000 USD  (house 282M: carried verbatim)
  SOM                1680000 USD    (house 1.68M: EXACT)
  accounts           91428 / 20142 / 120
  gross margin       69.43%   CAC 16800.0   payback 1.73 yr   3-yr LTV:CAC 2.01x
  tool surface       546 tools / 138 domains
  SOM arithmetic     120 accounts x 14,000 ACV = 1,680,000  (house 1,680,000: EXACT)
  (--check: no artefacts written)
```

The model is fine. The committed artefact is stale. Those are different statements, and the CI check is
about the second one.

---

## 8. The host path that the gate could not see

`57ce1c83` also regenerated `toolchest/inventory.json`, and the regenerated inventory contains 560 lines
matching the build user's home prefix. Thirty-seven of them are new in that commit:

```
$ git diff --unified=0 1e846f00 57ce1c83 | grep -E '^\+[^+]' | grep -cE '/(home|Users)/[A-Za-z0-9._-]+/'
37
$ git diff --name-only 1e846f00 57ce1c83 | while read f; do n=$(git diff --unified=0 1e846f00 57ce1c83 -- "$f" | grep -E '^\+[^+]' | grep -cE '/(home|Users)/[A-Za-z0-9._-]+/'); [ "$n" -gt 0 ] && echo "$f: $n"; done
toolchest/inventory.json: 37
```

Thirty-seven added lines, all in one file, all of the form:

```
+      "description": "fastapi · runs with [host]/workspace/mem20-venv/bin/python",
+        "resolved_target": "[host]/workspace/mem20-venv/bin/fastapi",
```

That is an absolute host path in a committed file. The repository has a gate for exactly this. The `hygiene`
job in `pr-gate.yml`:

```yaml
hits=$(grep -E '^\+[^+]' added.diff | grep -E '/(home|Users)/[A-Za-z0-9._-]+/|/root/\.venv' || true)
if [ -n "$hits" ]; then
  echo "::error::An ADDED line hard-codes an absolute host path (issues #79 / #80). Use a repo-relative default plus an env override."
  printf '%s\n' "$hits"
  fail=1
fi
```

And the `Syntax gate` job in `ci.yml` has the same rule, with the pattern assembled from fragments so the
workflow file does not fail its own scan:

```yaml
ROOT_UNIT=$(printf 'ro%s' 'ot')
HOME_UNIT=$(printf 'ho%s' 'me')
USER_UNIT=$(printf 'Us%s' 'ers')
BANNED_RE="/(${HOME_UNIT}|${USER_UNIT})/[A-Za-z0-9._-]+/|/${ROOT_UNIT}/[.]venv"
bad=$(grep -E '^\+[^+]' added.diff | grep -E "$BANNED_RE" || true)
```

Both jobs failed on `57ce1c83`. Both were right to fail. The gate worked.

So the interesting question is not why the gate failed. It is why the file was regenerated with host paths
in it at all, and why the paths are still there at the frontier. The answer to the second is easy: nothing
in the window removed them. `grep -c "<home-prefix>" toolchest/inventory.json` at `aeea0012` returns 560. The
answer to the first is that `toolchest/inventory.json` is generated by a refresh that records where each
console script actually lives on the machine that ran it, and the machine that ran it had a virtualenv at
`[host]/workspace/mem20-venv`. The DIARY entry for the 6-system wiring says so:

> `toolchest/inventory.json` regenerated with the repo's own refresh: `mcp=546 cli=26 subsystem=69 total=641`
> (cli 21->26 is 5 venv bins present on this box; 0 entries removed).

"5 venv bins present on this box" — the inventory is a record of a box, and the box's paths went into the
record. The previous instalment already noted this class of problem in a different file: the 28 November
DIARY records a *"Hygiene fix, host path out of launch copy (cb044883)"*. The same defect recurred one day
later in a generated file, and this time it was not fixed.

> **What broke.** Regenerating `toolchest/inventory.json` on a machine with a virtualenv at a home-directory
> path wrote 37 new absolute host paths into a committed file. The `hygiene` and `Syntax gate` jobs both
> caught it and both went red on `57ce1c83`. The paths are still in the file at the frontier.
>
> **What we learned.** A generated file inherits the environment that generated it. The inventory is
> supposed to describe the estate, and it described one developer's home directory instead. The gate is
> doing its job — it caught the addition on the commit that added it — but a gate that only fails is not a
> fix. The generator needs to normalise paths to repo-relative form before writing, the way the `hygiene`
> rule's own error message says: *"Use a repo-relative default plus an env override."* Until it does, every
> regeneration on a machine with a non-standard venv location will re-introduce the same 37 lines, and every
> such commit will be red for a reason that has nothing to do with its actual change.

There is a second-order lesson here that the repository has already learned once and did not apply. The
`Syntax gate`'s banned-path pattern is assembled from fragments *"on purpose: the `hygiene` gate scans added
lines in every changed file (YAML included), so writing the literal out here would fail the very gate this
job implements."* That is a gate that has been made self-consistent. The inventory generator has not been.
The gate knows it must not write the pattern; the generator does not know it must not write the path.

---

## 9. The ledger that forgot

`e1bdd861` is the most consequential fix in the window, and it was found by a benchmark, not by a test.

Its subject is *"Fix mem20 #476: ledger rotation no longer loses facts"*. The DIARY entry states the defect
in the first sentence:

> The defect (found by the LoCoMo benchmark run, verified against code @ c04a523): `_append_ledger` archived
> the whole ledger to `backups/ledger_<ts>.jsonl` past 2,000 lines, but `_load_ledger` read only the live
> file, so every rotated fact became unrecallable. The benchmark's first unified-store attempt silently lost
> 1,194 turns.

Read that again. `_append_ledger` archived the ledger and truncated the live file past 2,000 lines.
`_load_ledger` read only the live file. So the moment a store crossed 2,000 facts, every fact before the
rotation point became invisible to recall. Not deleted — the archive was on disk — but unrecallable,
because nothing read it.

The benchmark found it because the benchmark tried to put 5,882 turns into one store. The first unified-store
attempt lost 1,194 turns, and the loss was silent: the store reported success, the recall returned fewer
facts than expected, and the only reason anyone noticed is that a benchmark counts its own inputs and
outputs and the numbers did not match.

The fix is two-part, and the DIARY is explicit that one part alone would not have been enough:

> Jesse: raise the 2,000-line rotation limit to 20,000, or make the archives available. Did both — the limit
> raise alone only postpones the cliff.

That is the correct reading of the instruction. Raising the limit to 20,000 means the defect fires at 20,000
instead of 2,000. It does not fix the defect; it moves it. Making the archives readable fixes the defect.
Doing both means the cliff is further away *and* there is no cliff.

The mechanism:

> Fix (e1bdd86): new `LEDGER_MAX_LINES = 20000` used by `_append_ledger`; new `_ledger_files()` helper
> returns the archives (sorted by name, chronological) then the live file, and `_load_ledger` reads them
> all. Every recall path goes through `_load_ledger`, so archived facts are visible to recall, semantic /
> hybrid id resolution, and index health again. Side benefit: `index_health` previously undercounted the
> ledger after a rotation and reported drift that wasn't real.

"Every recall path goes through `_load_ledger`" is the sentence that makes the fix complete rather than
partial. If one recall path had read the live file directly, the fix would have worked for most queries and
failed for some, and the failure would have been intermittent and hard to reproduce. The DIARY checked that
the single choke point was real.

The tests are five, and the DIARY names each:

> `memory_engine/tests/test_ledger_rotation.py`, 5 tests (no rotation at exactly 20,000 lines; rotation
> above it; archives load oldest-first; recall finds archived facts; rotation-then-recall keeps all 20,001
> records). Regression-checked: 4 of the 5 fail on the old code.

Four of five fail on the old code. That is the number that proves the tests test the fix. A test that passes
on both the old and new code tests nothing; a test that fails on the old code and passes on the new one is
evidence. The fifth — "no rotation at exactly 20,000 lines" — passes on both, because the old code also did
not rotate at exactly 2,000 (it rotated *past* 2,000), so the boundary test is a guard against an off-by-one
in the new code rather than a reproduction of the old defect. The DIARY does not say which one passes on
both, but the arithmetic of "4 of the 5" implies exactly one does, and the boundary test is the obvious
candidate.

The full-suite result is stated with the pre-existing failures named:

> Full `memory_engine` suite: 216 passed, 1 skipped, 5 pre-existing failures (stale 487/129 surface pin x2,
> event-time basis x2, contract name resolution x1) — all 5 fail identically on the clean tree, untouched by
> this change.

Five pre-existing failures, each named by category, each verified to fail identically on the clean tree.
That is the standard. "No regressions" is a claim; "all 5 fail identically on the clean tree" is evidence.

And then the honest note about the live store:

> Live fleet ledger was at 615 lines when the defect was filed; rotation had not yet fired on the live
> store.

Six hundred and fifteen lines. The defect had never fired in production. It was found by a benchmark that
deliberately exceeded the limit, not by a user who lost data. That is worth stating plainly, because the
temptation is to describe a latent defect as an incident. It was not an incident. It was a landmine that a
benchmark stepped on before a customer did.

> **What broke.** `_append_ledger` rotated the ledger at 2,000 lines and `_load_ledger` read only the live
> file, so every fact older than the most recent rotation became unrecallable. The benchmark's first
> unified-store attempt silently lost 1,194 turns. The live store was at 615 lines and had never rotated.
>
> **What we learned.** A write path and a read path that disagree about where the data lives is a data-loss
> bug even when no data is lost. The archive was on disk the whole time; the only thing missing was a reader.
> The lesson the DIARY draws is the one worth keeping: *"the limit raise alone only postpones the cliff."*
> When someone asks you to raise a limit, the question to ask is what happens at the new limit, and the
> answer here was "the same thing, later." Raising it and fixing the reader are two different jobs, and only
> the second one is a fix.

---

## 10. The stamp that only stamped the live file

`e1bdd861`'s DIARY entry ends with a follow-up it did not fix:

> Known follow-up, not fixed here: `_stamp_grounded_record` only stamps the live file, so stamping a fact
> that has rotated into an archive returns False.

That is the same defect in a second function. `_stamp_grounded_record` read and wrote only the live ledger,
so stamping a rotated fact silently returned `False`. The fact was there; the stamp could not find it.

`e9416059` fixes it, and its subject says it did two things: *"Fix `_stamp_grounded_record` for archived
facts + the 5 pre-existing memory_engine failures (Jesse: fix both)"*. The `(Jesse: fix both)` is the
owner's instruction after the #476 report: fix the stamping follow-up *and* the five pre-existing suite
failures.

The stamp fix:

> Stamp fix: `_stamp_grounded_record` read/wrote only the live ledger, so stamping a rotated fact silently
> returned False. It now iterates `_ledger_files()` and stamps the record in whichever file holds it,
> rewriting only that file. 4 new tests (archive stamp, live stamp, unknown id, public `set_epistemic_status`
> on an archived fact).

"Rewriting only that file" is the detail that matters. The naive fix would be to load all files, stamp the
record, and write everything back — which would rewrite every archive on every stamp, changing mtimes and
risking a partial write across many files. The actual fix finds the one file that holds the record and
rewrites only it. That is the difference between a fix that works and a fix that works at scale.

The five pre-existing failures are the more interesting half, because each one is a different kind of bug
and the DIARY diagnoses each at root cause.

**`test_contract` RecursionError.** `__getattr__` used `from . import <submodule>`. `_handle_fromlist` calls
`hasattr()` on the package, and for a name that *is* its own submodule — `"ingest"` is both a module and a
function — that re-enters `__getattr__` forever. The fix: all lazy imports now use
`importlib.import_module`. And then:

> Fixing this exposed a sixth breakage hiding behind it: `consolidate.py` had a `try:` with no `except`
> (SyntaxError — the module would not import at all). Added the `except` returning an error dict.

A `try:` with no `except` is a `SyntaxError`. The module could not import. And it was hidden behind the
RecursionError, because the RecursionError fired first and the test never got far enough to hit the
SyntaxError. Fixing one defect revealed a second one that had been invisible for as long as the first one
existed. That is the most common shape of a "simple" test fix, and the DIARY records it rather than
pretending the fix was one line.

**`test_event_time_provenance` x2.** The tests pointed `sys.path` at a top-level
`mem20temporaldatabasefabricz/` that never existed in this checkout. The only in-repo copy is the absorbed
one under `candy/absorbed/mem20fabricz__mem20temporaldatabasefabricz/src`. The tests now point there. The
DIARY adds: *"real code, behavior verified before the change."* That is the right order — verify the code
does what the test expects before you point the test at it, so you are not just moving a test until it
passes.

**`test_integrations` x2.** The surface pin was stale (487/129 against a live 527/135, cross-check clean),
and the test expected the six `memory_engine` tools in `unwired_tools` — but they are wired now. The pin
moved to 527/135, and the test now asserts the six tools are absent from `unwired_tools` and present in the
generated catalog `web/src/data/tools.json`.

That last one is a test that was correct when it was written and became wrong when the code changed. The
test asserted a defect — "these six tools are unwired" — and the defect was fixed, so the assertion had to
invert. A test that asserts a bug is a test that will fail when the bug is fixed, and the correct response
is to invert it, not to delete it. The DIARY inverted it and kept the assertion, which means the test now
guards against the six tools becoming unwired again.

The result:

> Full `memory_engine` suite: 225 passed, 1 skipped, 0 failed (was 216 passed / 5 failed). No pre-existing
> failures remain in this suite.

Two hundred and twenty-five passed, one skipped, zero failed. The suite that had carried five known
failures for an unknown length of time now carries none. And the number 225 is the number `1e846f00` cites
the next morning, which is how the two commits connect: `e9416059` established 225/1/0, and `1e846f00`
verified it had not regressed it.

> **What broke.** `_stamp_grounded_record` had the same read-only-the-live-file defect as `_load_ledger`,
> so stamping a rotated fact returned `False`. Separately, five tests had been failing for long enough that
> they were being reported as "pre-existing" rather than as defects, and one of them was hiding a
> `SyntaxError` in a module that could not import at all.
>
> **What we learned.** "Pre-existing failure" is a category that can hide a module that does not import. The
> five were being carried in every test report as a known quantity, and the known quantity included a
> `try:` with no `except`. The lesson is not "fix your tests"; it is that a failure you have stopped reading
> is a failure you have stopped diagnosing, and the cost of that is a `SyntaxError` that survives for
> however long the RecursionError in front of it survives. The DIARY's own framing — "each at root cause" —
> is the standard: not "made the test pass", but "found why it failed and fixed that".

---

## 11. The benchmark that scored 7.1 and then 49.2

`fc24c213` merges PR #478, the benchmarks section on mem20.com. The merge body is one line: *"Merged on
Jesse's direct order (website update with benchmark scores). Relevant gates green: doc-count drift gate,
hygiene, contribution evidence, artifact evidence."*

The reports themselves are the most honest documents in the window, and they are honest in a specific way:
they publish a number, then publish the number that came before it, then explain why the first number was
wrong.

The LoCoMo report opens with the sample:

> All 10 conversations, 5,882 turns ingested, all **1,986 questions** scored (282 multi-hop, 321 temporal,
> 96 open-domain, 841 single-hop, 446 adversarial / unanswerable). Per-conversation stores: LoCoMo questions
> only ever need their own conversation's history. Every question was answered using ONLY the top-10 facts
> mem20's `memory_recall_hybrid` returned for that question (k=10, alpha=0.5, rerank=true). Mean retrieval
> latency 0.023s; 9.99 facts returned per question; 0 questions returned "No hybrid matches".

Then the scores, with the reader named and the judge's weakness stated in the same paragraph:

> Reader: `deepseek-ai/DeepSeek-V4-Flash-0731` via DeepInfra, temperature 0, answering from the retrieved
> top-10 facts only. Judge: the same model marking its own answers, so the judge column is generous — the F1
> column is the official one. Category 5 was scored by the abstention rule, not the LLM judge.

| category | n | F1 | judge | abstained |
|---|---|---|---|---|
| multi-hop | 282 | 0.197 | 0.355 | 38.7% |
| temporal | 321 | 0.332 | 0.386 | 42.4% |
| open-domain | 96 | 0.138 | 0.177 | 74.0% |
| single-hop | 841 | 0.481 | 0.597 | 25.0% |
| adversarial (right answer: "I don't know") | 446 | 0.890 | 0.890 | 89.0% |
| **OVERALL** | **1,986** | **0.492** | **0.574** | **46.5%** |

And then the section that makes the report worth reading:

> ## The first run, and why it scored 7.1
>
> The first pass used a deterministic sentence-picker instead of an LLM: it picked the sentence with the
> highest word overlap with the question and could not do date arithmetic, combine facts, or infer anything.
> It scored F1 **0.071** overall and 0 on 73% of questions. A human reading the SAME retrieved facts scored
> 0.94 F1 on a 10-question spot check. The 0.071 was a reader failure, not a retrieval failure — which is
> why the run was repeated with a real reader on the exact same facts. Cost of the re-run: $0.17, about 4
> minutes to answer, 3 to judge. No re-ingest was needed.

That is a report that publishes its own worst number and then explains why the number was measuring the
wrong thing. The 0.071 was real — the sentence-picker really did score 0.071 — and it was not a statement
about mem20's retrieval, because a human reading the same retrieved facts scored 0.94. The distinction
between "the retriever failed" and "the reader failed" is the whole content of the section, and the report
makes it with a controlled experiment: same facts, different reader, 0.071 → 0.492.

The LongMemEval report does the same thing with a judge bug, and it is more careful:

> ## Judge bug found and fixed (v1 → v2)
>
> The v1 reader/judge run is superseded and preserved as an audit trail. Its LLM judge was asked to rule on
> abstentions too, and it systematically marked "I don't know" correct against answerable golds — 11/19
> times on temporal alone. v1's headline judge accuracy, 0.560, was inflated by 20 false YES verdicts;
> audit-corrected v1 judge accuracy is **0.36**. v2 fixes it two ways: (1) abstention verdicts are
> deterministic — an abstention is correct iff the gold is an abstention gold, no LLM call; the LLM judge
> only sees answered predictions. (2) The reader now sees each fact's session date plus the question date —
> v1 stripped the date prefix, which made temporal questions unanswerable by construction (the reader
> abstained on 19/20 temporal). v2 overall judge **0.420** is clean: zero false abstention-YES in any
> ability.

This is the best paragraph in the window. It does four things at once. It publishes the inflated number
(0.560). It publishes the corrected number (0.36). It names the mechanism of the inflation (20 false YES
verdicts, 11/19 on temporal alone). And it names a second, independent defect that the first one was hiding:
the reader was not shown dates, so temporal questions were unanswerable by construction, and the reader
abstained on 19 of 20. The 0.560 was not just inflated by a lenient judge; it was measuring a reader that
had been given an impossible task.

The v2 numbers:

| ability | n | F1 | judge | session recall@10 | turn recall@10 | has_answer |
|---|---|---|---|---|---|---|
| information extraction | 20 | 0.353 | 0.400 | 0.850 | 0.450 | 0.400 |
| multi-session reasoning | 20 | 0.108 | 0.100 | 0.812 | 0.515 | 0.100 |
| temporal reasoning | 20 | 0.115 | 0.150 | 0.863 | 0.675 | 0.100 |
| knowledge update | 20 | 0.489 | 0.600 | 1.000 | 0.850 | 0.600 |
| abstention | 20 | 0.850 | 0.850 | 0.675 | 0.850 | — |
| **OVERALL** | **100** | **0.383** | **0.420** | **0.840** | **0.668** | **0.300** |

And the sample caveat, stated before the scores rather than after:

> **100 questions, 20 per ability**, complete histories (no history ever truncated), systematic every-k-th
> selection within each ability in dataset order. The full 500 was not feasible in one pass: mem20's
> `remember()` rebuilds the whole FAISS/BM25/graph index on every write, so a full ingest was projected at
> ~25 hours serial. Per-ability n=20 gives wide confidence intervals (±~11% at 95% for a proportion near
> 0.5).

A hundred questions, twenty per ability, ±11% confidence intervals, and the reason the full 500 was not run
is a performance defect in `remember()` that the report names. That is a benchmark report that tells you
how much to trust it before it tells you the number.

The defects section of the LoCoMo report is a failure ledger in miniature, and it is where the ledger
rotation bug came from:

> 1. **Ledger rotation at 2,000 lines breaks the store (critical, FIXED).** ... Filed as mem20 #476,
>    verified live, closed.
> 2. **Silent failure mode (critical).** MCP tools return failures as plain text with `is_error=false` —
>    e.g. "Access denied: namespace does not exist" — so a caller checking only `is_error` counts failures
>    as successes. This silently lost 1,194 turns in the first unified-store attempt. Filed as mem20 #477.
> 3. **`memory_shared_recall` returns EMPTY for facts written by `memory_shared_store`** (same namespace,
>    same actor). Retrieval had to use `memory_recall_hybrid`.
> 4. **Every recalled fact is truncated to 500 chars.** This can cut an evidence turn mid-sentence and
>    forced the chunked ingest granularity.
> 5. **No grounded-fact delete tool exists** in mem20.
> 6. **Durability:** a runtime restart wiped `~/.mem20/store` entirely, including pre-existing memories.
>    Benchmark work was redone into workspace-backed stores, which survived.

Six defects, found by running a benchmark. Two were fixed in this window (#476 by `e1bdd861`, #475 by
