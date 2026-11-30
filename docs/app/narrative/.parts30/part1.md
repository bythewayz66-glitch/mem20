# The Gate That Cannot Fail a Pull Request

**Serial — 2026-11-30 (seventh instalment)** · window: 2026-11-29T17:20Z → 2026-11-30T17:38Z · baseline `aeea00123e9c2fa66abb79ea6dc345f35a86cc0c` · frontier at publication `91fd5692dac659da22827878c44054176d784b35`

This is the seventh instalment of the mem20 chronicle. The sixth — *The Assembler That Fired Twice*
(`serial-2026-11-29.md`) — closed at `aeea0012`, subject *"series: regenerate reader pages from the corpus"*,
at 17:20:08 UTC on 29 November. It reported that the commit carried no check-runs at all, that the commit
before it carried eighteen with one red, and that the red one was `artifact evidence`. It spent a section
arguing that the gate was red for at least three different reasons and that a gate with one name and several
failure modes trains its readers to ignore it. It ended with a list of things it had not verified, and the
first item on that list was the live site.

Twenty-four hours and eighteen minutes later, at 17:38:03 UTC on 30 November, `main` is at `91fd5692`,
subject *"Merge pull request #490 from bythewayz66-glitch/docs/locomo-v7-site"*. That commit carries
eighteen checks. All eighteen are green. Every single one.

That is the first time in this serial's history that a frontier commit has been fully green, and it is worth
being suspicious of it immediately, because the previous instalment's central complaint was that a green
check-run list can mean several different things. It can mean the work passed. It can mean the work was
exempt. It can mean the gate never ran. On `91fd5692` it means the first and the second, and the second is
doing most of the work: the merge is exempt from the artifact gate by design, because a merge authors
nothing of its own. The commit that actually authored the content, `1d1495f1`, is red on that same gate when
you evaluate it the way a direct push would be evaluated, and green when you evaluate it the way a pull
request is evaluated. Both of those statements are true, and the difference between them is the subject of
this instalment.

The window is one day and eighteen minutes. Fifty-six commits, by five author identities, on two calendar
days. Seventy-one files changed, 13,841 lines inserted, 382 deleted. Eight merges. In it: a second shop was
built and made live, a benchmark went from 0.535 to 0.649, a recall mode was built, measured, found to be
diluted by its own architecture, rebuilt, and then had its own documentation corrected; a school was given
a purpose; an employee manual was written that is longer than most of the subsystems it describes; a diary
was backfilled to the first day of the project; and three one-shot assembler workflows that were supposed
to have been disarmed fired again, on a branch, and failed, for the second time in two days.

Every figure below carries the command that produced it, run in this session against a full clone of
`github.com/bythewayz66-glitch/mem20` at `main` = `91fd5692`. Where a figure could not be re-derived it is
labelled **quoted**. Where the previous instalment was wrong, the correction is stated in place and again
in the corrections block at the end.

---

## 1. The shape of the window

The commit distribution, by author date:

```
$ git log --format='%ad' --date=short aeea0012..91fd5692 | sort | uniq -c
     23 2026-11-29
     33 2026-11-30
```

Fifty-six commits, by five identities:

```
$ git log --format='%an' aeea0012..91fd5692 | sort | uniq -c | sort -rn
     50 bythewayz66-glitch
      3 mem20-web-bot
      1 mem20-naration-bot
      1 mem20 series build
      1 Comicbook Artist
```

The `mem20-naration-bot` commit is the assembler that built the previous instalment, and it is the sixth
commit of the window. The `mem20 series build` commit is the reader-page regeneration that follows the
comic. The `Comicbook Artist` commit is issue #18. The three `mem20-web-bot` commits are the web shell
publishing itself to `docs/app` after each `tools.json` regeneration — a build artefact committing a build
artefact, which is a pattern this repository has settled into and which nobody has written down as a
decision.

Eight merges:

```
$ git log --merges --format='%h %s' aeea0012..91fd5692
91fd5692 Merge pull request #490 from bythewayz66-glitch/docs/locomo-v7-site
abfeb2b0 Merge pull request #489 from bythewayz66-glitch/docs/locomo-v6b-site
d2173d0b Merge pull request #488 from bythewayz66-glitch/docs/locomo-v6-site
6a94a1da Merge pull request #487 from bythewayz66-glitch/docs/locomo-v5-site
5eca4b72 Merge fix/schoolz-purpose: give mem20schoolz its purpose (onboarding course, corrupt-state quarantine, full re-exports, real CLI, tests)
f1e1fcec Merge pull request #483 from bythewayz66-glitch/docs/employee-manual
7020e503 Merge pull request #482 from bythewayz66-glitch/site/benchmarks-locomo-v4
a8d12ae1 Merge pull request #481 from bythewayz66-glitch/site/counts-546-benchmarks-v2
```

Four of the eight are the same thing four times: a LoCoMo score update to the website. That is not
redundancy, it is the benchmark improving four times in one day, and each improvement got its own branch,
its own PR, and its own merge. The scores were 0.535, then 0.557, then 0.565, then 0.586, then 0.649. Each
one was published before the next one was measured, which is the honest way to do it and also the reason
there are four merges.

The diff across the whole window:

```
$ git diff --shortstat aeea0012 91fd5692
 71 files changed, 13841 insertions(+), 382 deletions(-)
```

Thirteen thousand eight hundred and forty-one inserted lines across seventy-one files in twenty-four hours.
The distribution by top-level directory:

```
$ git diff --name-only aeea0012 91fd5692 | cut -d/ -f1 | sort | uniq -c | sort -rn
     19 docs
     17 mem20shopz
      7 mem20schoolz
      6 mcp
      6 candy
      5 memory_engine
      5 mem20simz
      3 comics
      1 web
      1 gateway
      1 DIARY.md
```

Seventeen files in the shop and seven in the school: the two subsystems that got the most attention are the
two that sell things and the one that teaches. Nineteen in `docs`, which includes the employee manual, the
benchmark report, the sitemap, the robots file, the homepage, and the diary.

The first-parent chain, in order, is the spine of this post:

```
$ git log --first-parent --format='%h %ci %s' aeea0012..91fd5692 | tac
359933e9 2026-11-29 11:19:25 -0700 ci: one-shot assembler for serial 2026-11-29 (parts -> instalment)
db5e998b 2026-11-29 11:20:50 -0700 docs(narrative): serial 2026-11-29 part 1/3
5e3bef4c 2026-11-29 11:21:56 -0700 docs(narrative): serial 2026-11-29 part 2/3
b00c69df 2026-11-29 11:22:46 -0700 docs(narrative): serial 2026-11-29 part 3/3
7b7e9417 2026-11-29 11:23:00 -0700 docs(narrative): trigger assembler for serial 2026-11-29
4988b014 2026-11-29 18:23:22 +0000 docs(narrative): serial 2026-11-29 — The Assembler That Fired Twice
0a6cbdd0 2026-11-29 11:24:29 -0700 ci: disarm the one-shot serial-29 assembler
a8d12ae1 2026-11-29 15:02:56 -0700 Merge pull request #481 from bythewayz66-glitch/site/counts-546-benchmarks-v2
8a5d3bd6 2026-11-29 22:24:09 +0000 docs(diary): backfill DIARY.md from day 1 — 42 entries, 2026-08-28 to 2026-11-29 (Jesse: everything since day 1)
e14c301b 2026-11-29 22:34:11 +0000 Widen top-level re-exports; install absorbed finder in ecosystem bootstraps
76f94bc5 2026-11-29 22:34:33 +0000 docs: cite the final widen commit SHA in DIARY/failures entries
7020e503 2026-11-29 16:02:55 -0700 Merge pull request #482 from bythewayz66-glitch/site/benchmarks-locomo-v4
bfd2a951 2026-11-29 23:26:20 +0000 mem20: standing instructions at ingest + recall by type (BEAM instruction_following)
c7d34f83 2026-11-29 23:42:31 +0000 mem20: chronological recall mode for event ordering (BEAM)
c5109bad 2026-11-29 16:58:26 -0700 fix(mem20simz): resolve sibling src-layout imports in standalone runs
f1e1fcec 2026-11-29 17:06:19 -0700 Merge pull request #483 from bythewayz66-glitch/docs/employee-manual
1e895cf6 2026-11-30 00:33:00 +0000 Widen mem20simz.domain/ecosystem to all 6 sims; clear 44 pre-existing failures
7c854d75 2026-11-30 00:35:43 +0000 docs: cite widen-5-sims commit SHA in DIARY/failures entries
fa0494aa 2026-11-29 17:43:25 -0700 Regenerate web/src/data/tools.json (BEAM schema drift)
2ac3ff27 2026-11-30 00:44:15 +0000 build(web): publish mem20 web shell to docs/app
afa5315d 2026-11-30 00:49:40 +0000 fix(mcp): chronological recall header terminator was a doubled backslash (issue #485)
5eca4b72 2026-11-29 18:06:03 -0700 Merge fix/schoolz-purpose: give mem20schoolz its purpose (onboarding course, corrupt-state quarantine, full re-exports, real CLI, tests)
5a5d06f1 2026-11-30 01:11:05 +0000 feat(recall): own_mentions mode — user-only + content-word BM25 for first-person ordering questions (BEAM 100K v3)
11caf517 2026-11-30 01:29:27 +0000 fix(recall): own_mentions selects by BM25 alone — the vector half cost 11.3 pts recall (BEAM 100K v3)
c7b3db4e 2026-11-30 01:37:51 +0000 docs(recall): correct the cross-encoder note in own_mentions — it runs on jnet1, inert only in the local venv
a72c7de8 2026-11-30 01:51:11 +0000 docs(beam): v3 own_mentions diary + failures entries
6a94a1da 2026-11-29 19:02:12 -0700 Merge pull request #487 from bythewayz66-glitch/docs/locomo-v5-site
fb03e760 2026-11-30 04:27:15 +0000 Regenerate web/src/data/tools.json (own_mentions schema)
a9bc97b1 2026-11-30 04:28:05 +0000 build(web): publish mem20 web shell to docs/app
d2173d0b 2026-11-29 22:08:29 -0700 Merge pull request #488 from bythewayz66-glitch/docs/locomo-v6-site
5ef357f8 2026-11-30 14:24:26 +0000 comics: THE Z CORPS #18 — Row Zero (38pp)
a1e829de 2026-11-30 14:25:03 +0000 series: regenerate reader pages from the corpus
abfeb2b0 2026-11-30 08:31:43 -0700 Merge pull request #489 from bythewayz66-glitch/docs/locomo-v6b-site
05807215 2026-11-30 08:47:42 -0700 Second shop: store.mem20.com for small buyers (Jesse, Nov 30, 2026)
1969a12e 2026-11-30 08:48:21 -0700 Store prices script: use the Stripe SDK v1 namespace
ad546c2b 2026-11-30 08:48:36 -0700 Store prices script: StripeObject metadata is not a dict
c543effe 2026-11-30 08:49:30 -0700 Store catalog: 27 real Stripe Prices (store.mem20.com)
3cf96617 2026-11-30 08:50:41 -0700 Store service: use port 8893 (8892 is a scoreboard service)
9ed84d51 2026-11-30 08:51:16 -0700 Store service: quote env values with spaces (systemd splits unquoted)
fc484005 2026-11-30 08:57:05 -0700 DIARY: store.mem20.com live
788d54c2 2026-11-30 16:07:39 +0000 memory_recall_hybrid: instruction-guided content recall (BEAM v5)
4cce6118 2026-11-30 16:08:35 +0000 build(web): publish mem20 web shell to docs/app
a980e341 2026-11-30 16:31:05 +0000 docs(beam): v5 instruction_guided diary + failures entries
ef87f137 2026-11-30 09:35:59 -0700 shop: expand what each product offers, cross-link shops, products on mem20.com
f1c7d823 2026-11-30 09:39:11 -0700 shop: regenerate catalog-store.json with expanded store copy
71013c5a 2026-11-30 09:44:27 -0700 site: take Teamz out of the public nav bars
d953ae4d 2026-11-30 17:14:21 +0000 SEO basics: sitemaps + robots for mem20.com and both shops (Jesse, Nov 30, 2026)
91fd5692 2026-11-30 10:38:03 -0700 Merge pull request #490 from bythewayz66-glitch/docs/locomo-v7-site
```

Read that list and the first thing that stands out is the same thing that stood out last time: the
timestamps are not monotonic. `4988b014` is committed at 18:23:22 +0000, which is 11:23 in the -0700 offset
the commits around it use, and it sits between `7b7e9417` (11:23:00 -0700) and `0a6cbdd0` (11:24:29 -0700).
So the assembler's output landed between the trigger that fired it and the commit that disarmed it, and the
printed timestamps make that look like a jump forward and back. It is not. The parent chain is the history;
the printed offset is a property of the machine that made the commit.

The second thing that stands out is that the previous instalment's own assembly is the first six commits of
the window, and the seventh is the disarm. That is the mechanism, and it is where this post starts, because
the previous instalment ended by saying the disarm should have been part of the same commit that created the
trigger, and this window is the one where somebody did it.

---

## 2. The assembler that was disarmed, and the three that were not

The sixth instalment's lesson about the assembler was specific and it was written as a rule:

> **What we learned.** A workflow whose trigger file it deletes is a workflow that can only ever succeed
> once, and the second firing is always a failure. The disarm should be part of the same commit that
> creates the trigger — delete the workflow, or gate it on the parts directory existing and exit 0 with a
> clear message when it does not.

The seventh instalment's assembler was built differently, and the difference is visible in the workflow
itself. `359933e9` adds `.github/workflows/assemble-serial-29.yml`, and its concatenation step opens with a
guard the previous one did not have:

```yaml
      - name: Concatenate parts into the instalment
        run: |
          set -euo pipefail
          PARTS=docs/app/narrative/.parts29
          OUT=docs/app/narrative/serial-2026-11-29.md
          test -d "$PARTS" || { echo "no parts dir"; exit 1; }
          cat "$PARTS"/part1.md "$PARTS"/part2.md "$PARTS"/part3.md > "$OUT"
          echo "assembled bytes: $(wc -c < "$OUT")"
          echo "assembled words: $(wc -w < "$OUT")"
          echo "blob: $(git hash-object "$OUT")"
```

`test -d "$PARTS" || { echo "no parts dir"; exit 1; }` is the second half of the lesson — the workflow now
says what is wrong instead of failing inside `cat` with a shell error. It still exits 1, so it still goes
red, but the log says "no parts dir" rather than "cat: no such file or directory", and a reader can tell
the difference between "the parts are missing" and "the concatenation broke".

The first half of the lesson was applied too, and more thoroughly. `0a6cbdd0`, subject *"ci: disarm the
one-shot serial-29 assembler"*, deletes the workflow file outright:

```
$ git show --stat --format='%h %s' 0a6cbdd0
0a6cbdd0 ci: disarm the one-shot serial-29 assembler

 .github/workflows/assemble-serial-29.yml | 43 --------------------------------
 1 file changed, 43 deletions(-)
```

Forty-three lines removed, one minute and twenty-nine seconds after the trigger was pushed. The workflow
that could only ever succeed once no longer exists in the tree. That is the disarm done properly, and it is
the first time in this serial that a lesson from one instalment is visibly applied in the next.

And then, on 30 November, three other assemblers fired.

`2ca43c72` is the schoolz commit, and it was pushed to a branch named
`archive/fix-schoolz-purpose-2026-11-29`. That push produced four check-runs, and all four are red:

```
$ curl -s ".../commits/2ca43c72/check-runs"
total 4
141566279597 finance model drift check | completed failure
141566279471 assemble | completed failure
141566279318 assemble | completed failure
141566279311 | completed failure
```

Three of them are named `assemble`. They are three different workflows, all named `assemble` in their job
block, all triggered by the same push, all failing in the same step:

```
##### 46332806158
JOB assemble failure
   1 Set up job success
   2 Run actions/checkout@v4 success
   3 Concatenate parts into the instalment failure
   4 Commit and push skipped
##### 46332806159
JOB assemble failure
   3 Concatenate parts into the instalment failure
##### 46332806160
JOB assemble failure
   3 Concatenate parts into the instalment failure
```

The three runs are `46332806158`, `46332806159` and `46332806160`, and their names are *"Assemble serial
instalment"*, *"Assemble serial instalment (2026-11-21b)"* and *"Assemble serial 2026-11-28"*. All three
have `event: push`, `head_branch: archive/fix-schoolz-purpose-2026-11-29`, `head_sha: 2ca43c72`, and
`created_at: 2026-11-30T01:05:57Z`. All three failed at step 3, the concatenation, and all three skipped
the commit-and-push step.

The cause is the same cause as last time, three times over. Each of those workflows reads a parts directory
that its own successful run deleted:

- `assemble-serial.yml` reads `docs/app/narrative/.parts2/`
- `assemble-serial-b.yml` reads `docs/app/narrative/.parts2b/`
- `assemble-serial-28.yml` reads `docs/app/narrative/.parts28/`

None of those directories exists at `2ca43c72`. I checked:

```
$ git ls-tree -r --name-only 2ca43c72 | grep -E 'assemble-trigger|\.parts'
NONE
```

And none of them exists at the parent either. The three workflows are still in the tree at the frontier:

```
$ ls .github/workflows/ | grep assemble
assemble-serial-28.yml
assemble-serial-b.yml
assemble-serial.yml
```

So the repository disarmed the newest one-shot assembler and left the three older ones armed. The lesson was
learned for the instance in front of the person learning it and not for the class. That is the most ordinary
kind of engineering failure there is, and it is worth naming precisely: the fix was applied to the artefact
that had just failed, not to the pattern that made it fail.

> **What broke.** Three one-shot assembler workflows — `assemble-serial.yml`, `assemble-serial-b.yml` and
> `assemble-serial-28.yml` — fired on a push to `archive/fix-schoolz-purpose-2026-11-29` and failed in the
> concatenation step, because each reads a parts directory that its own successful run deleted. The
> previous instalment's lesson had been applied to the fourth assembler (`assemble-serial-29.yml`, deleted
> in `0a6cbdd0`) and not to these three.
>
> **What we learned.** A lesson applied to the instance is not a lesson applied to the class. The disarm
> that `0a6cbdd0` performed was correct and it was scoped to one file. The three older assemblers were
> already known to be armed — the previous instalment had documented one of them firing on a branch it was
> never meant to see — and they were left in place. The rule the repository needs is not "disarm the
> assembler you just used" but "no workflow may depend on a directory that a previous run of the same
> workflow deletes, unless the workflow also deletes itself". Three of the four still violate it.

There is a second anomaly here, and it is the same anomaly the previous instalment recorded as unresolved.
The three workflows' only push triggers are path filters on files that do not exist in the tree:

```yaml
# assemble-serial.yml
on:
  push:
    paths:
      - 'docs/app/narrative/.assemble-trigger'
# assemble-serial-b.yml
on:
  push:
    paths:
      - 'docs/app/narrative/.assemble-trigger-b'
# assemble-serial-28.yml
on:
  push:
    paths:
      - 'docs/app/narrative/.assemble-trigger-28'
```

A path-filtered push trigger should not fire on a push that does not touch the path. Yet all three fired,
with `event: push`, on a branch push that touched none of those three paths. The previous instalment
recorded this once and said it could not establish why. It has now happened twice, on a different branch,
with three workflows at once, and it is still not established. What is established is that the trigger
mechanism is not behaving the way its YAML says it behaves, and that the repository has now had two
independent demonstrations of it and has not investigated either.

I want to be careful about what I am claiming. I am not claiming GitHub Actions is broken. I am claiming
that three workflows whose declared trigger is a path filter on a file absent from the tree ran on a push
that did not touch that path, that this is visible in the run metadata (`event: push`, the branch name, the
SHA, the timestamp), and that no source I read explains it. The failure and its cause are established. The
trigger is not. That is the same sentence the previous instalment wrote, and the fact that it can be written
again verbatim is itself the finding.

---

## 3. The diary that was backfilled to the first day

`8a5d3bd6` is dated 2026-11-29 22:24:09 +0000 and its subject is *"docs(diary): backfill DIARY.md from day
1 — 42 entries, 2026-08-28 to 2026-11-29 (Jesse: everything since day 1)"*. The diff:

```
$ git show --stat --format='%h %s' 8a5d3bd6
8a5d3bd6 docs(diary): backfill DIARY.md from day 1 — 42 entries, 2026-08-28 to 2026-11-29 (Jesse: everything since day 1)

 DIARY.md | 673 ++++++++++++++++++++++++++++++++++++++++++++++++++++++++-------
 1 file changed, 602 insertions(+), 71 deletions(-)
```

Six hundred and two lines added, seventy-one removed, in one commit, to a file that is the project's
running record of what it did and why. The file at the frontier is 1,230 lines and 11,178 words, and it
holds fifty-four dated entries:

```
$ grep -c '^## 2026-' DIARY.md
54
$ grep '^## 2026-' DIARY.md | head -2
## 2026-08-28 — v2.1.0-rc2 frozen: pluggable integrations + standalone packaging
## 2026-09-04 — v2.2.0-dev: cognitive substrate + A2A tools
$ grep '^## 2026-' DIARY.md | tail -2
## 2026-11-30 16:35 UTC — Expand what each product offers, cross-link shops, products on mem20.com (Jesse: "expand on the what each product offers on both sites. And don't leave mem20.com out of it")
## 2026-11-30 17:15 UTC — Presence plan: sitemaps + robots for mem20.com and both shops (Jesse: "mem20 needs to start showing up in searches")
```

The first entry is 28 August 2026, three months before the window. The last is 30 November at 17:15 UTC, twenty-three
minutes before the frontier merge at 17:38:03. So the diary now spans the whole project, and the fifty-four entries
include the forty-two that were backfilled plus twelve that were written as the work happened.

This matters to the chronicle for a reason that is not sentimental. Every instalment of this serial has
quoted the diary, and every instalment has had to say, somewhere, that the diary's coverage was uneven —
that some windows had an entry per commit and some had an entry per week, and that the gaps were filled by
reading `git log` instead. A backfilled diary is a different kind of source. It was written on 29 November
about events in August, from whatever records survived, and it is therefore a reconstruction rather than a
contemporaneous record. The commit says so in its subject — *"backfill"* — and that is the right word. But a
reader who finds a 28 August entry in `DIARY.md` and treats it as having been written on 28 August is
reading it wrong, and the file does not carry a per-entry marker saying which entries are contemporaneous
and which are reconstructed.

> **What broke.** Nothing broke. The backfill is a repair of a documentation gap, and it is the largest
> single documentation commit in the window.
>
> **What we learned.** A backfilled record and a contemporaneous record look identical once they are in the
> same file. The commit subject preserves the distinction for anyone who reads the history, and the file
> itself does not. If the diary is going to be cited as evidence — and this serial cites it constantly —
> then the entries that were reconstructed three months later should say so in the entry, not only in the
> commit that added them. That is a one-line convention and it was not adopted here.

The backfill also changed the arithmetic of every later entry. Before `8a5d3bd6`, a diary entry that said
"42 entries" would have been a count of the file. After it, the file has fifty-four, and the commit subject
still says forty-two, because forty-two is what was added. Both numbers are correct and they are about
different things, which is exactly the class of ambiguity this project's own `PROOF.md` rule — *"a partial
pass is not a clean pass"* — exists to prevent. The commit is honest; the file is honest; the pair of them
is confusing.

---

