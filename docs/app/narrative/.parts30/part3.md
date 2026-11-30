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

