# The Assembler That Fired Twice

**Serial — 2026-11-29 (sixth instalment)** · window: 2026-11-28T14:27Z → 2026-11-29T17:20Z · baseline `dc576c96ca3588afe6f34ef334775081b479fbae` · frontier at publication `aeea00123e9c2fa66abb79ea6dc345f35a86cc0c`

This is the sixth instalment of the mem20 chronicle. The fifth — *The Quarantine That Became the Estate*
(`serial-2026-11-28.md`) — closed at `dc576c96`, subject *"comics: fix lettering collisions on #15 p.33"*,
at 14:27:27 UTC on 28 November. It reported eighteen checks on that commit, seventeen green and one red:
`artifact evidence`. It said the red was structural, that the gate's range includes pre-rule commits on
every direct push to `main`, and that it had run the script against two ranges and seen violations.

Twenty-seven hours later, at 17:20:08 UTC on 29 November, `main` is at `aeea0012`, subject *"series:
regenerate reader pages from the corpus"*. That commit carries no check-runs at all — the API reports
`total_count: 0` and a status of `pending`. The commit immediately before it, `a95dc9b6`, carries eighteen
checks, seventeen green and one red. The red one is `artifact evidence`.

So the gate that was red at both ends of the last window is red again at the end of this one, and this time
the reason is not structural in the same way. It is red because a comic was delivered, and a comic delivery
carries neither of the two things the gate accepts. That is a different failure with the same name, and
separating the two is most of what this instalment is for.

The window is short — two calendar days, twenty-seven commits — and it is unusually dense. In it, nineteen
MCP tools were wired in a single commit, the tool surface moved from 527 tools across 135 domains to 546
across 138, a benchmark was published with a number that had to be corrected downward before it could be
believed, a ledger was found to have been silently forgetting facts for as long as it had been rotating,
and the assembler that built the previous instalment fired a second time, on a branch it was never meant to
see, and failed.

Every figure below carries the command that produced it, run in this session against a full clone of
`github.com/bythewayz66-glitch/mem20` at `main` = `aeea0012`. Where a figure could not be re-derived it is
labelled **quoted**. Where the previous instalment was wrong, the correction is stated in place and again
in the corrections block at the end.

---

## 1. The shape of the window

Two days is the shortest window this serial has covered since the seven-hour instalment in November, and it
is the densest per hour. The commit distribution:

```
$ git log --format='%ad' --date=short dc576c96..aeea0012 | sort | uniq -c
      7 2026-11-28
     20 2026-11-29
```

Twenty-seven commits, by five author identities:

```
$ git log --format='%an' dc576c96..aeea0012 | sort | uniq -c | sort -rn
     20 bythewayz66-glitch
      2 zcorpsorchastrator[bot]
      2 mem20 series build
      2 Comicbook Artist
      1 mem20-naration-bot
```

The `mem20-naration-bot` commit is the assembler that built the previous instalment, and it is the first
thing in the window. The two `Comicbook Artist` commits are issues #16 and #17, and they are authored under
two different addresses — `comicbook-artist@mem20.com` for #16 and `artist@mem20.local` for #17 — which is
the kind of detail that only matters because the repository's own attribution rules care about it. The two
`mem20 series build` commits are the reader-page regeneration that follows each comic. The two
`zcorpsorchastrator[bot]` commits are the shared navigation cross-links.

Three merges:

```
$ git log --merges --format='%h %s' dc576c96..aeea0012
fc0faa88 Merge pull request #479 from bythewayz66-glitch/cap-5000-5000
fc24c213 Merge pull request #478 from bythewayz66-glitch/website/benchmarks-2026-11-29
c04a5233 Merge pull request #474 from bythewayz66-glitch/integrate/shared-nav
```

And the diff across the whole window:

```
$ git diff --shortstat dc576c96 aeea0012
 84 files changed, 8405 insertions(+), 409 deletions(-)
```

Eight thousand four hundred and five inserted lines across eighty-four files in twenty-seven hours. The
largest single contributor is `1e846f00`, the six-system wiring, at 2,149 insertions across 28 files. The
second largest is the pair of benchmark reports plus the homepage section, at 346 insertions across four
files. The rest is documentation pins, comic PDFs, and the reader pages.

The first-parent chain, in order, is the spine of this post:

```
$ git log --first-parent --format='%h %ci %s' dc576c96..aeea0012 | tac
3b01e1f0 2026-11-28 11:28:51 -0700 docs(narrative): serial 2026-11-28 — The Quarantine That Became the Estate
66b59ee7 2026-11-28 11:29:37 -0700 docs(narrative): trigger assembler for serial 2026-11-28
6149ce81 2026-11-28 18:30:03 +0000 docs(narrative): assemble serial 2026-11-28 from parts
5deaaad8 2026-11-28 14:30:59 -0700 fix(tools): add domain.py for sensorymemoryingestz, skillmemorytransferz, personalcognitivesearchz
e3335991 2026-11-28 18:57:49 -0700 Swap Z Corps Episode 1 file for the verified v2 cut (playable)
9d2a3520 2026-11-28 18:58:10 -0700 DIARY: evidence for the Z Corps Episode 1 v2 swap (e333599)
c04a5233 2026-11-28 23:39:52 -0700 Merge pull request #474 from bythewayz66-glitch/integrate/shared-nav
e1bdd861 2026-11-29 03:00:44 -0700 Fix mem20 #476: ledger rotation no longer loses facts
c8fe1da0 2026-11-29 03:00:57 -0700 DIARY + failures log for mem20 #476 ledger rotation fix (e1bdd86)
fc24c213 2026-11-29 04:04:55 -0700 Merge pull request #478 from bythewayz66-glitch/website/benchmarks-2026-11-29
e9416059 2026-11-29 04:22:57 -0700 Fix _stamp_grounded_record for archived facts + the 5 pre-existing memory_engine failures (Jesse: fix both)
ae2f97dc 2026-11-29 04:23:09 -0700 DIARY + failures log for stamp fix + 5 pre-existing memory_engine failures (e941605)
fc0faa88 2026-11-29 04:28:46 -0700 Merge pull request #479 from bythewayz66-glitch/cap-5000-5000
1e846f00 2026-11-29 12:10:13 +0000 Wire up the 6 missing memory systems: 19 new MCP tools + 3 domain.py (Jesse: Both)
57ce1c83 2026-11-29 05:21:16 -0700 Docs + surface pins for the 6-system wiring: 527/135 -> 546/138 (workflow pins separate)
ae5127a8 2026-11-29 12:21:53 +0000 Fix #475: memory_shared_recall matches sentence queries by words, ranked
fbfa86af 2026-11-29 05:24:02 -0700 Workflow pins: 527/135 -> 546/138
bf23f228 2026-11-29 05:35:27 -0700 Workflow pins: 527/135 -> 546/138
d2d90777 2026-11-29 05:41:35 -0700 Perl SDK surface sync: 527/135 -> 546/138 (fix CI Tests)
b519750f 2026-11-29 14:18:24 +0000 comics: THE Z CORPS #16 — She Painted the Door (38pp)
a0ba384e 2026-11-29 14:18:53 +0000 series: regenerate reader pages from the corpus
a95dc9b6 2026-11-29 17:19:34 +0000 comics: THE Z CORPS #17 — Where It Goes (38pp)
aeea0012 2026-11-29 17:20:08 +0000 series: regenerate reader pages from the corpus
```

Read that list and one thing stands out before any of the engineering: the timestamps are not monotonic.
`1e846f00` is committed at 12:10:13 UTC, which is 05:10 in the -0700 offset the surrounding commits use.
`57ce1c83` is committed at 05:21:16 -0700, which is 12:21 UTC. So `1e846f00` precedes `57ce1c83` by eleven
minutes in real time, and the list above is in first-parent order, which is the order they landed. There is
no anomaly here — the offsets differ because the commits were made from different machines or different
shell environments — but it is worth stating plainly, because a reader who sorts by the printed timestamp
will get a different order than a reader who follows the parent chain, and only the parent chain is the
history.

The other thing that stands out is that the previous instalment's own assembly is the first three commits
of the window. That is not a coincidence of scheduling. It is the mechanism, and it is where this post
starts.

---

## 2. The assembler that fired twice

The fifth instalment was 90,059 bytes. It could not be written to GitHub in one API call, because the
contents API truncates single writes above roughly thirty kilobytes. So it was committed in two byte-exact
parts under `docs/app/narrative/.parts28/`, and a one-shot GitHub Actions workflow concatenated them.

The workflow is `.github/workflows/assemble-serial-28.yml`, and its header comment is a small model of how
to make a fragile operation checkable:

```
# The instalment is committed in two byte-exact parts under
# docs/app/narrative/.parts28/ and concatenated here in filename order with NO
# separator. The split was made on a line boundary: part1 ends with the newline
# that terminates its last line, and part2 begins with the blank line that
# follows it, so `cat part1 part2` reproduces the source byte for byte.
#
# The parts were uploaded as git blobs and their SHAs were verified against
# `git hash-object` of the local source before this workflow was written:
#   part1  53073 bytes  cbdeb14eacc15cd536f39b9f237e97ec469332e4
#   part2  36986 bytes  fb8764ffe8b89b19a1254459666eb8e6d06096b7
#   whole  90059 bytes  e128946a5432ca9a4c39f26c4859d2838c25434b
# The job prints `git hash-object` of the assembled file so the result can be
# checked against e128946a without trusting this comment.
```

That is the right shape for this kind of work. The comment does not ask to be believed; it names the three
blob hashes and says the job will print the fourth so the reader can check it. And the check holds. In this
session, against the clone:

```
$ git hash-object docs/app/narrative/serial-2026-11-28.md
e128946a5432ca9a4c39f26c4859d2838c25434b
$ wc -c docs/app/narrative/serial-2026-11-28.md
90059 docs/app/narrative/serial-2026-11-28.md
```

The assembled file is exactly the blob the comment predicted, at exactly the byte count. The two-part
upload worked, the concatenation was byte-exact, and the workflow's own printed hash would have caught it
if it had not been.

The trigger is a file:

```yaml
on:
  push:
    paths:
      - 'docs/app/narrative/.assemble-trigger-28'
  workflow_dispatch:
```

`66b59ee7` pushes that trigger file. The workflow fires, concatenates, deletes `.parts28/` and the trigger,
and commits the result as `6149ce81`. The run is `46176159699`, conclusion `success`, head branch `main`,
created 2026-11-28T18:29:46Z. The commit it produced is authored by `mem20-naration-bot <noreply@github.com>`
and its diff is exactly what the workflow says it will be:

```
 docs/app/narrative/.assemble-trigger-28            |   1 -
 docs/app/narrative/.parts28/part2.md               | 754 ---------------------
 .../{.parts28/part1.md => serial-2026-11-28.md}    | 754 +++++++++++++++++++++
 3 files changed, 754 insertions(+), 755 deletions(-)
```

Git recognised the rename: `part1.md` became `serial-2026-11-28.md`, and `part2.md` was deleted, and the
trigger was deleted. The net effect is the assembled file plus the removal of the scaffolding. That is a
clean one-shot.

Then, on 29 November at 13:10:01 UTC, the same workflow ran again.

```
$ curl -s ".../actions/workflows/assemble-serial-28.yml/runs?per_page=20"
total 2
46266008912 | failure | d2d90777 | __probe_write_test | 2026-11-29T13:10:01Z | attempt 1
46176159699 | success | 66b59ee7 | main            | 2026-11-28T18:29:46Z | attempt 1
```

The second run's head branch is `__probe_write_test`. Its head SHA is `d2d90777`, the Perl SDK surface sync.
Its failing step is step 3, *"Concatenate parts into the instalment"*. The commit-and-push step was skipped,
because the concatenation failed first.

The cause is not subtle once you look at the tree. At `d2d90777`, `docs/app/narrative/` contains:

```
$ git ls-tree -r --name-only d2d90777 docs/app/narrative/
docs/app/narrative/.write-probe
docs/app/narrative/serial-2026-10-27.md
docs/app/narrative/serial-2026-11-01-publication-note.md
docs/app/narrative/serial-2026-11-01.md
docs/app/narrative/serial-2026-11-01b.md
docs/app/narrative/serial-2026-11-21.md
docs/app/narrative/serial-2026-11-21b.md
docs/app/narrative/serial-2026-11-28.md
```

No `.parts28/`. No `.assemble-trigger-28`. The successful run deleted both. So the second run's `cat
"$PARTS"/part1.md "$PARTS"/part2.md` had nothing to read, and `set -euo pipefail` turned that into a
failure. The workflow is a one-shot that was never disarmed.

> **What broke.** A one-shot assembler stayed armed after its one shot. Its trigger is a path filter on
> `docs/app/narrative/.assemble-trigger-28`, a file that the workflow itself deletes on success. On 29
> November a push to a branch named `__probe_write_test` fired it anyway, and it failed in the
> concatenation step because the parts directory it was written to read no longer exists anywhere in the
> tree.
>
> **What we learned.** A workflow whose trigger file it deletes is a workflow that can only ever succeed
> once, and the second firing is always a failure. The disarm should be part of the same commit that
> creates the trigger — delete the workflow, or gate it on the parts directory existing and exit 0 with a
> clear message when it does not. The repository already knows this pattern: `scripts/check_artifact_evidence.py`
> prints `EXEMPT` and the reason when a delivery has nothing for it to evidence, so a green log can never be
> mistaken for a verified delivery. The assembler had no equivalent, so its second run produced a red check
> on a commit that had nothing to do with it.

There is a second anomaly here that I cannot resolve, and I am recording it rather than explaining it away.
The workflow's only push trigger is a path filter on `.assemble-trigger-28`. That file is absent from the
tree at `d2d90777`, and absent from its parent `bf23f228`. A path-filtered push trigger should not fire on
a push that does not touch the path. Yet the run's `event` is `push`, not `workflow_dispatch`, and its head
branch is `__probe_write_test`. Three check-runs named `assemble` are attached to `d2d90777`, all failing,
all started within one second of each other at 13:10:03–13:10:04Z. Whether the branch was force-pushed from
a state that still contained the trigger, whether a re-run was requested three times, or whether something
else fired it, is not established by anything I read. What is established is the failure and its cause: the
parts directory was gone.

The three check-runs are worth a sentence of their own, because they are a small lesson in reading CI. One
workflow run with one job produced three check-runs with the same name on the same commit. A reader who
counts check-runs as "tests" will conclude that three separate things failed. One thing failed, three times.

---

## 3. The commit that arrived at half past nine

`5deaaad8` is dated 2026-11-28 14:30:59 -0700, which is 21:30:59 UTC — three hours and three minutes after
the baseline `dc576c96`. It is the first engineering commit of the window, and it is a repair of something
the previous instalment had already noticed without naming.

Its subject is *"fix(tools): add domain.py for sensorymemoryingestz, skillmemorytransferz,
personalcognitivesearchz"*. Its body states the defect in one line:

> The six status/doctor tools always failed with 'No module named `<package>.domain`'.

Six tools, three packages, two tools each — `_status` and `_doctor` for `sensorymemoryingestz`,
`skillmemorytransferz`, and `personalcognitivesearchz`. They had always returned
`{"ok": false, "error": "No module named '<pkg>.domain'"}`. The tools' `_load()` imports `<pkg>.domain`,
and the import failed at the package `__init__` too, because the `__init__` did `from . import domain`. So
even `runtime.py`'s `Service.status` and `Service.doctor` were broken, not just the MCP wrappers.

The interesting part of this commit is not the fix. It is the decision about *where* the fix goes, which the
DIARY entry records in full:

> Decision 1 — where `domain.py` lives: in the canonical absorbed package dir named by
> `.mem20-absorbed-map.json`, mirroring the one working precedent (`mem20predictiverecallenginez`, whose
> `domain.py` lives in `candy/absorbed/mem20enginez__mem20predictiverecallenginez/...`):
> `mem20fabricz__mem20sensorymemoryingestz`, `mem20fabricz__mem20skillmemorytransferz`,
> `mem20famz__mem20personalcognitivesearchz`. No new top-level dir, and the tools files' `_load()` is NOT
> rewired — the absorbed finder already resolves these packages to those dirs, and the recall tool proves
> the layout works. The duplicate absorbed copies (facez/pipez sensory, simz skill) are not canonical per
> the map and were left alone.

That is a decision with three rejected alternatives inside it, and each rejection is stated. It does not
create a new top-level directory, because the absorbed finder already resolves the package names. It does
not rewire `_load()`, because the finder makes the existing import work. And it does not touch the duplicate
absorbed copies under `facez`, `pipez`, and `simz`, because the map says they are not canonical. The
precedent is named — `predictiverecallenginez` — and the reason it is a precedent is that its `domain.py`
already lives in the absorbed directory and its tool already works.

The second decision is about what the reports are allowed to say:

> Decision 2 — what "6 peer judgements" means: the reports use the six real peer checks already defined in
> each package's `ecosystem.py` (each calls a real peer domain function and returns honest ok/error), plus
> real `memory_engine` health (`ingest_health` / `skills_health` / `search_health`) and a real read-only
> self-check (a persist=False ingest, a transferred-skills read, a real cognitive search). No peer judgement
> is invented. Where a peer is itself missing, the report says so — that is a separate repair job, not
> hidden.

"No peer judgement is invented" is the sentence that matters. A status tool that reports six green peers
because it hard-codes six green peers is worse than a status tool that reports an error, because the error
is true and the green is not. The commit chose the error.

And then it names the gaps it is not fixing:

> `mem20episodicmemorygraphz`, `mem20faultcontainmentcellsz`, `mem20memorytimemachinez` have no `domain.py`
> at all, and `mem20rewardforgez.domain` has no `compress`.

Three systems with no domain, one with a missing function. That list is the work order for `1e846f00`, which
lands the next morning. The commit that fixes six tools writes down the four things it is not fixing, and
the next commit fixes them. That is how a failure ledger is supposed to work.

The verification in the commit body is specific and modest: *"Verified live via the MCP client: all six
tools return real reports (is_error false), tool count still 527, mcp/tests 69 passed."* Tool count still
527 — because adding a `domain.py` to a package that already had tools does not add tools. The surface only
moves when new tools are registered, and that is the next commit.

`5deaaad8` carries eighteen checks, seventeen green and one red: `artifact evidence`. The red is the same
structural red the previous instalment described. A commit that adds three `domain.py` files under
`candy/absorbed/` and a DIARY entry carries no 40-character SHA and no `docs/` permanent URL, so the gate
has nothing to accept. It is not a defect in the commit. It is a gate whose acceptance criteria do not
include "a real code fix with a real test".

---

## 4. Nineteen tools in one commit

`1e846f00` is the largest commit of the window: 28 files, 2,149 insertions, 35 deletions. Its subject is
*"Wire up the 6 missing memory systems: 19 new MCP tools + 3 domain.py (Jesse: Both)"*. The `(Jesse: Both)`
is the owner's answer to a question the DIARY records in full:

> Jesse asked why the systems beyond the 7 assigned memory methods weren't set up for use, and ordered both
> halves: MCP tools for the 3 tool-less systems and a working surface for the 3 domain-less systems (mem20
> #470 scope, plus the Part C MCP exposure the issue left as follow-on). Work was done by 8 parallel workers
> under one coordinator, with strict file ownership; the coordinator did the final integration, surface
> regen, pins, verification, and the commits.

Eight workers, one coordinator, strict file ownership. That is an orchestration claim, and the commit is
the evidence for it: the diff touches eight distinct package trees plus `mcp/server.py` plus six new test
files, and the pieces are separable. A single author working serially would have produced the same diff,
but the DIARY's account of who did what is consistent with the shape.

The work is in three parts, and the DIARY names them.

**Part A — MCP tools for the three tool-less systems, twelve tools.** `skillmemorytransferz` gets five:
export, import, transfer, list, health. `personalcognitivesearchz` gets two: search, health.
`counterfactualmemorysimulatorz` gets five: branch, replay, counterfactual, compare, outcome_probability.
All three had real code and no MCP surface. All three had broken `_load()` helpers pointing at directories
that do not exist in the absorbed layout.

**Part B — a working surface for the three domain-less systems, three new `domain.py` files.**
`episodicmemorygraphz` gets pure in-memory functions — `create_episode`, `add_event`, `link_episodes`,
`episode_graph`, `recall`, `timeline`, `graph_query`, `neighbors`, `forget` — plus `context_diff`,
`entity_index`, `episodic_report`, `probe`, and `estate_context`. `faultcontainmentcellsz` gets a
`FaultContainmentCells` circuit breaker written fresh from its own tests, with threshold, open/half-open/
closed states, fail-fast `"circuit open"`, and a `now=` parameter for testable time, plus a `CircuitOpen`
exception class that roughly twenty-five other ecosystems import from that module. `memorytimemachinez`
gets pure state-dict functions — `snapshot`, `rewind`, `replay`, `diff`, `timeline`, `checkpoint_series`,
`estate_context`, `main` — plus `timemachine_report` and `probe`.

**Part C — MCP tools for the three newly-domained systems, seven tools.** `_status` and `_doctor` for each
of the three, plus `memorytimemachinez_as_of` wrapping `memory_engine.temporal.as_of`. The DIARY records
that the signature was verified before the wrapper was written: `as_of(when, *, topic, tags, k=20,
include_simulated=False)`.

Twelve plus seven is nineteen. 527 plus 19 is 546. The arithmetic is the whole point of the commit, and it
is checkable:

```
$ python3 -c "import json;d=json.load(open('docs/surface.json'));print(d['tools'],d['domains'])"
546 138
```

The verification in the commit body is the most detailed in the window, and it is worth quoting because it
is the standard the rest of the post is measured against:

> Verification: predictive-recall probe all 6 peers ok; package suites 19 passed; mcp/tests 137 passed (was
> 69); memory_engine suite 225 passed, 1 skipped; live MCP client check over stdio (temp store): tools/list
> 546 with all 19 new tools, 10 tools/call executions all isError=False. Surface pin test updated to 546/138
> (surface.json itself lands in the docs commit).

`mcp/tests` went from 69 to 137 — sixty-eight new tests. `memory_engine` stayed at 225 passed, 1 skipped,
which is the number `e9416059` had just established. And the live check is the one that matters: a real MCP
client over stdio, against a temporary store, listing 546 tools and calling ten of them, one per system,
with `isError=False` on every call. That is not a unit test. That is the server answering.

The commit also fixed three things at root cause that were not in the plan, and the DIARY is explicit that
they were root causes rather than scope creep:

- `import_skill` silently dropped `preconditions`, `effects`, and `category` from the procedural copy
  (`memory_engine/skills.py:52-58`) although `procedural_add_skill` already accepted them. The pin test
  that documented the drop now asserts round-trip fidelity.
- The episodic outer root shim did a pre-absorption double import
  (`mem20episodicmemorygraphz.mem20episodicmemorygraphz`) that cannot resolve in the absorbed layout and
  broke pytest collection of the whole suite — zero tests collected. Now it tries the double import and
  falls back to the single import with the finder installed.
- `_toolchest_inventory_path()` in the focus engine and `agentoutputcompilerz` used `parents[2]`, which
  resolves inside `candy/absorbed/` for absorbed packages, so `estate_context` raised `FileNotFoundError`.
  Both now walk up to the ancestor containing `toolchest/inventory.json`.

The second one is the most instructive. A double import that cannot resolve does not fail loudly at import
time in a way that names the package. It fails by collecting zero tests, which looks like a pytest
configuration problem and is actually a package-layout problem. The fix — try the double import, fall back
to the single import — is a compatibility shim, and the DIARY says so.

---

## 5. The refusals inside the wiring

The most important part of `1e846f00` is not what it added. It is what it declined to add, and the DIARY
records each refusal with its reason.

**`counterfactual_report` is not exposed.** The `counterfactualmemorysimulatorz` package has a
`counterfactual_report` function. It was not given a tool. The reason: *"it defaults to hardcoded demo
data."* A tool that returns a plausible report assembled from constants is exactly the failure mode this
project's own culture is built to avoid, and the commit refused to ship it. Five tools were exposed; the
sixth was left out because its output would have been a lie with a green check next to it.

**The search handler rejects unknown modes instead of degrading.** `personalcognitivesearchz`'s search
handler validates `mode` against the enum and rejects unknown values, rather than silently falling back to
keyword search. And it filters out fake `{"error": ...}` result rows. And its description discloses two
limitations: keyword mode is topic-only, and the `include_simulated` keyword path is path-only. That is
three separate decisions to be less useful in exchange for being more honest, in one handler.

**`episodicmemorygraphz`'s `context_diff` and `entity_index` are minimal honest shapes.** The DIARY says:
*"no test or caller defines them; minimal honest shapes — diff mirrors the timemachine diff, entity_index
is `{entity: [episode_ids]}`."* When nothing specifies a function's contract, the temptation is to invent a
rich one. The commit invented the smallest one that could be true.

**Twenty-two test failures were left failing.** This is the refusal that matters most, and it is stated in
the DIARY's "Open / deliberately not done" section:

> Sub-package test files expect broader re-exports than authorized (e.g. `extractive_summary`/`key_terms` on
> `rewardforgez.domain`; `branch`/`replay`/`outcome_probability`/`counterfactual_report` on
> `mem20simz.domain`): 22 failures remain across those 6 suites (baseline 34 failed; this change fixed 12,
> broke 0). Widening top-level `__all__` to full sub-package APIs is a design decision, not taken here.

Twenty-two failures remain. The baseline was thirty-four. The change fixed twelve and broke zero. And the
commit did not widen `__all__` to make the remaining twenty-two pass, because widening a package's public
API to satisfy a test is a design decision, and design decisions are not made by a wiring commit at 5 a.m.

That sentence — "baseline 34 failed; this change fixed 12, broke 0" — is the correct way to report a
partial pass. It does not say "tests pass". It does not say "22 failures remain" without context. It gives
the before, the after, and the delta, and it names the reason the remainder is out of scope. The project's
own `PROOF.md` rule is that a partial pass is not a clean pass; this is what obeying that rule looks like in
a commit message.

**Dated snapshots were left untouched on purpose.** `docs/gtm/mem20-launch-copy.md` at HEAD `8019c4f6`
(2026-11-27), `sdk/perl/AUDIT.md` (the 2026-11-16 audit), and the narrative/deck/DIARY history. A sweep
that rewrites every stale count would rewrite history, and the DIARY from 28 November already recorded that
decision: *"Did not run `scripts/sweep-tool-counts.py --apply`: its dry run would rewrite dated chronicle
titles ('270 tools, 27 domains') to live numbers, which would falsify historical records."* The same rule
applied again, one day later, to a different sweep.

**`sensory-ingest`'s `test_eco_contain` still fails.** *"was 'missing domain', now a different import
failure; out of scope here."* The commit fixed the missing domain and did not claim to fix the import
failure that was hiding behind it. That is the same pattern as `e9416059`'s `consolidate.py` — fixing one
defect exposes the next one, and the honest move is to name the next one rather than to widen the fix until
the test goes green.

> **What broke.** Six memory systems had been counted as part of the estate while being unusable: three had
> real code and no MCP tools, three had no `domain.py` at all, and their `status`/`doctor` probes had been
> returning `No module named '<pkg>.domain'` for as long as the tools had existed. The surface count said
> 527 tools; six of them could not answer.
>
> **What we learned.** A tool count is not a capability count. The number 527 was true — 527 tools were
> registered — and it was also misleading, because six of the 527 always failed. The fix was not to change
> the number. It was to make the six answer, and then to let the number move to 546 because nineteen new
> tools were real. The distinction between "registered" and "works" is the whole reason the live MCP client
> check exists, and it is why the commit's verification lists ten `tools/call` executions with
> `isError=False` rather than only a `tools/list` count.

---

## 6. The pin cascade

Moving the surface from 527/135 to 546/138 is one number changing in one file. Making the repository agree
with itself about that number took four commits, and the reason it took four is a platform constraint that
is worth writing down.

`57ce1c83` is the documentation commit. Its body:

> Regenerated with `scripts/surface_manifest.py --write` (`docs/surface.json`, `docs/TOOL-DOMAINS.md`,
> `web/src/data/tools.json`) and re-pinned every enforced claim except the two workflow files: surface pin
> test, `verify_mcp.py`, finance `inputs.json` + `compute_model.py`, all 12 CURRENT_DOCS files, plus the
> checker-missed live claims. DIARY + failures log entries appended. `--check` prints OK: surface is 546
> tools / 138 domains.
>
> The `.github/workflows` pins (`mcp-verify.yml`, `finance-model-drift.yml`) are applied separately via the
> GitHub web UI: GitHub refuses OAuth App pushes that touch workflow files without 'workflow' scope.

That last sentence is the constraint. The automation that pushes to this repository is an OAuth App, and an
OAuth App without the `workflow` scope cannot push a commit that modifies anything under
`.github/workflows/`. So the workflow pins had to be edited by hand, in the web UI, in separate commits.
`fbfa86af` does `mcp-verify.yml`. `bf23f228` does `finance-model-drift.yml`. Both are titled *"Workflow
pins: 527/135 -> 546/138"* and both are two-line diffs.

The consequence is a window of about fourteen minutes — from `57ce1c83` at 05:21 to `bf23f228` at 05:35 —
during which the documentation said 546/138 and the workflows still asserted 527/135. Any CI run in that
window would have failed on the mismatch. That is not a defect in the change; it is a defect in the
deployment mechanism, and the commit message names it rather than hiding it.

The scale of the pin cascade is visible in the file list:

```
$ git show --name-only --format="" 57ce1c83
README.md
docs/01-architecture.md
docs/02-tools-reference.md
docs/05-complete-tools-reference.md
docs/INDEX.md
docs/README.md
docs/TOOL-DOMAINS.md
docs/controlfiles/DIARY.md
docs/controlfiles/failures.md
docs/dashboard.html
docs/finance/compute_model.py
docs/finance/inputs.json
docs/index.html
docs/surface.json
docs/troubleshooting-mcp-server-startup.md
toolchest/README.md
toolchest/inventory.json
verify_mcp.py
web/src/data/tools.json
```

