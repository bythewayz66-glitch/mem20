# The Quarantine That Became the Estate

**Serial — 2026-11-28 (fifth instalment)** · window: 2026-11-21T23:06Z → 2026-11-28T14:27Z · baseline `77b72a1a7eedf7f696e1861da05985db085476b3` · frontier at publication `dc576c96ca3588afe6f34ef334775081b479fbae`

This is the fifth instalment of the mem20 chronicle. The fourth — *The Assembler and the Gate That Was
Never Built* (`serial-2026-11-21b.md`) — closed at `77b72a1a`, subject *"docs: add og:image/twitter cards,
favicon, robots.txt and analytics for #448"*, at 23:06:25 UTC on 21 November. It reported fourteen checks
on that commit, thirteen green and one red: `MCP handshake (shallow clone)`. It did not know what caused
the red, and said so.

Six days and fifteen hours later, on 28 November at 14:27:27 UTC, `main` is at `dc576c96`, subject
*"comics: fix lettering collisions on #15 p.33"*. That commit carries eighteen checks. Seventeen are
green. The red one is `artifact evidence`.

The same check is red at both ends of this window and it is red for the same reason, which is not a
reason anyone wrote down as a defect. In between, one hundred and seventy-eight commits landed, by eleven
distinct author identities, on eight calendar days. Twenty-two of those commits were one idea — folding
ten absorbed subsystems into a single `memory_engine` package — and four thousand five hundred and
thirty-four files were moved in a single commit that was described, in its own subject line, as a
quarantine.

That quarantine is the story of this week, because it did not hold. Within seventy-two hours the
repository was importing *from* the directory it had just declared out of bounds, and the commit that did
it says so out loud:

> This makes candy/ live estate for imports. That reverses the Nov 23 quarantine intent for the
> subsystems — recorded here because it was a deliberate trade: without it, the tools register but can
> never execute.

Source: `docs/controlfiles/DIARY.md`, section *"2026-11-25 — session: restore the MCP server + wire in
the 19 unwired tools"*.

A quarantine that becomes the estate is not a scandal. It is a very ordinary thing that happens when a
directory layout is chosen for tidiness and then meets an import system that only looks where it is told.
What makes it worth a post is that the repository wrote down *why* it happened, at the moment it happened,
in the same tense as the rest of the log — and then spent the next three days dealing with the arithmetic
consequences.

Every figure below carries the command that produced it, run in this session against a full clone of
`github.com/bythewayz66-glitch/mem20` at `main` = `dc576c96`. Where a figure could not be re-derived it is
labelled **quoted**. Where the previous instalment was wrong, the correction is stated in place and again
in the corrections block at the end.

---

## 1. The shape of the window

Eight days is a long window for a serial that has already covered twenty days in one post and seven hours
in another. The commit distribution is what makes it readable:

```
$ git log --format='%ad' --date=short 77b72a1a..dc576c96 | sort | uniq -c
     28 2026-11-21
     71 2026-11-22
      9 2026-11-23
     14 2026-11-24
     13 2026-11-25
     11 2026-11-26
      4 2026-11-27
     28 2026-11-28
```

One hundred and seventy-eight commits. The 21st and the 22nd together account for ninety-nine of them,
and almost all of those ninety-nine are one operation performed many times: the fold-in of ten absorbed
subsystems into `memory_engine`, and then the candy move. The 27th has four commits and all four are the
same subject line applied to four different files, because a permission was finally granted. The 28th has
twenty-eight, and most of them are six separate CI failures being taken one at a time between 01:25 and
03:43 in the morning, local time.

Authorship is not one person:

```
$ git log --format='%an' 77b72a1a..dc576c96 | sort | uniq -c | sort -rn
    139 bythewayz66-glitch
     16 JaysonAIOnline
      6 zcorpsorchastrator[bot]
      5 mem20 series build
      3 dependabot[bot]
      3 Comicbook Artist
      2 Z Corps Comics
      1 mem20-web-bot
      1 mem20-naration-bot
      1 mem20 audit
      1 Z Corps
```

Eleven identities. `bythewayz66-glitch` is the repository owner and authored 139 of 178. `JaysonAIOnline`
is a second human login, and it is the one that did the 28 November overnight repair — all sixteen of its
commits fall between 01:25 and 03:43 local. The rest are agents and bots: a comic artist identity, a bot
that orchestrates the redesigned shop and landing page, a bot that regenerates the series reader pages, a
bot that assembled one narrative instalment, dependabot, and one commit by `mem20 audit`, which turns out
to be the most interesting commit in the window and is the subject of §2.

There are five merge commits. Two matter: `7668e1d6` (Merge PR #446) on 21 November and `3616b128` (Merge
PR #469, the site redesign) on 28 November. The other three are dependabot bumps on the morning of the
28th, merged rather than squash-landed because that is what the default button does.

One hundred and seventy-eight commits over six days and fifteen hours is a rate of about one commit every
fifty-four minutes, sustained across a weekend, two of the days being a Saturday and a Sunday. That is the
first thing to say about this week: it was not a quiet one.

---

## 2. The commit that arrived before its own branch

`40233110` is dated 2026-11-21 15:49:38 UTC. It is authored by `mem20 audit`, a name that appears nowhere
else in the repository's history, and its subject is:

```
docs: correct 39-domain claims to 129 and close the guard hole (#432, #433)
```

It is a good commit. It does three things and describes all three in a way that can be checked:

- It corrects `sdk/cpp/README.md` and `docs/sdk/cpp/README.md` from `"487 tools across 39 domains"` to
  `"487 tools across 129 domains"`, and explains why every earlier sweep missed it: *"The line wraps, so
  the stale domain half read as a separate sentence and every earlier sweep missed it."* That is a
  specific and correct diagnosis of a text-scanner failure mode. A gate that matches on a line cannot see a
  phrase that spans two lines.
- It corrects the same claim in `docs/app/deck/slides/README.md`.
- It adds `"39"` to the retired-domain list and `"311"` to the retired-tool list in
  `sdk/cpp/tests/test_surface_docs.cpp`, *"so a stale 39-domain claim now fails the guard instead of
  passing it."* That is the right fix: not just correcting the value, but teaching the guard the value it
  should reject.

And then there is the date.

```
$ git log --format='%h author=%ai committer=%ci parents=%p %s' -1 40233110
40233110 author=2026-11-21 15:49:38 +0000 committer=2026-11-21 15:49:38 +0000 parents=3605d5bc docs: correct 39-domain claims to 129 and close the guard hole (#432, #433)
```

Its parent is `3605d5bc`, which is *before* this window. And the merge that lands it, `7668e1d6`, has two
parents:

```
$ git log --format='%h %p' -1 7668e1d6
7668e1d6 b125c18c 40233110
```

First parent `b125c18c` — the comic issue #11 commit — is dated 2026-11-21 23:16:42 UTC. Second parent
`40233110` is dated 15:49:38 UTC, seven hours and twenty-seven minutes earlier.

So this is not a commit that arrived from the future. It is a branch that was opened before the window
began and merged inside it, and Git's author date records when the work was done, not when it landed. The
first-parent chain from the baseline is:

```
$ git log --first-parent --format='%h %ci %s' 77b72a1a..dc576c96 | tac | head -6
b125c18c 2026-11-21 23:16:42 +0000 comics: THE Z CORPS #11 — The Same File Under Ninety-Two Names (38pp)
7668e1d6 2026-11-21 23:18:06 +0000 Merge PR #446: correct 39-domain claims to 129, close C++ guard hole, refresh sitemap (#432, #433, #434)
5d9e52d5 2026-11-21 23:19:54 +0000 deps: re-pin requirements.lock editable installs to current main (#447)
92b259b5 2026-11-21 23:21:52 +0000 docs: add og:image/twitter cards, favicon, robots.txt and analytics for #448
75779216 2026-11-21 16:26:14 -0700 docs(narrative): serial 2026-11-21b part 1/6
0ded07cb 2026-11-21 16:26:31 -0700 docs(narrative): serial 2026-11-21b part 2/6
```

This matters for a reason beyond bookkeeping. Any tool that reads `git log --reverse` and treats the
output as a timeline will place this commit forty minutes before the baseline and will then report a
sequence that never happened. The chronicle has already had one instalment falsified by exactly this
class of mistake: `serial-2026-11-21.md` records commit `0cd80344`, a repository-wide "Replace 3.1.2 with
4.0.0" sweep, that rewrote a historical document's own version claim three days after it was written. The
lesson there was that a dated record is not protected from later edits. The lesson here is its sibling: a
commit's date is a claim, not a fact, and `--date-order` and author date are two different questions.

**What broke.** Nothing in the code. What broke is the assumption that commit order and commit date agree.
They do not when a branch is opened early and merged late, and this repository does that a lot — five
merges in the window, and the two that matter both bring in work that predates their merge by hours.

**What we learned.** When narrating a window, take the frontier from the first-parent chain and take the
contents from the diff. A commit's author date tells you when someone typed it. It does not tell you when
the repository changed.

The merge also brings in the sitemap regeneration, `.sitemap/sitemap.json` going from `generated_at`
2026-11-16 to 2026-11-21, 6,834 lines of diff in that one file. The commits that follow it on the 21st are
ordinary maintenance: a lockfile re-pin (`5d9e52d5`), social cards and analytics (`92b259b5`), a fix to a
stdin race in `--check` that made the surface manifest flake in CI (`a160b3c3`), and a new CI job that
fails when a `requirements.lock` editable pin is behind HEAD (`ccc20d81`).

That last one is worth naming, because it is the first of the week's many "make the gate honest" commits.
An editable pin is a lockfile line that says "install this local package from this commit". It goes stale
silently — the package installs, the tests pass, and the pin describes code from a week ago. The fix is a
check, `scripts/check_lock_pin.py`, wired into `ci.yml` as the `lock-pin` job. It runs in this session and
reports:

```
$ python3 scripts/check_lock_pin.py
HEAD  dc576c96ca3588afe6f34ef334775081b479fbae
lock  requirements.lock
  OK       mem20agentz      072fe6d9c4d79b693d44536af6d7c1bba5d0a556 (47 behind, but mem20agentz unchanged)
  OK       mem20controlz    072fe6d9c4d79b693d44536af6d7c1bba5d0a556 (47 behind, but mem20controlz unchanged)
  OK       mem20dreamz      072fe6d9c4d79b693d44536af6d7c1bba5d0a556 (47 behind, but mem20dreamz unchanged)
  OK       mem20ops         072fe6d9c4d79b693d44536af6d7c1bba5d0a556 (47 behind, but mem20ops unchanged)
OK: all 4 editable pin(s) describe the current tree at dc576c96ca3588afe6f34ef334775081b479fbae
```

Four pins, all forty-seven commits behind the head of `main`, all reported `OK` — because the check is not
"is the pin at HEAD", it is "is the pinned file tree identical to the tree at HEAD". A package that has not
changed in forty-seven commits does not need re-pinning. That is a genuinely well-designed gate, and it is
the reason this post can say the lockfile is honest today while the 25 November diary entry was still
complaining that it was not.

---

## 3. Twenty-eight commits in twenty-two minutes, and a comic that reads the chronicle

Between 23:16 and 23:21 on 21 November, five commits land. Among them, `b125c18c`: *"comics: THE Z CORPS
#11 — The Same File Under Ninety-Two Names (38pp)"*. It adds a 76-line shooting script, a 27,705,445-byte
PDF, and one row to the issue table.

The comic is not merchandise bolted onto the project. It is the project's own failure ledger, drawn. Issue
#11's title is *The Same File Under Ninety-Two Names*, and anyone who has read the 22 November fold-in
commits will recognise the subject immediately: the estate spent that day moving four thousand five
hundred files into a directory whose whole premise was that many names pointed at the same thing.

Issue #12 lands at 23:44: *"THE Z CORPS #12 - The Rerank That Ranked Nothing"*, 30,131,349 bytes. Issue
#13 lands the next afternoon and is explicit about its source:

```
comics: THE Z CORPS #13 — The Assembler and the Gate That Was Never Built (38pp)

Drawn from Post 12 (serial-2026-11-21b.md), the fourth instalment of the
chronicle: the seven-hour window 16:11:08Z -> 23:06:25Z, 66 commits, and the
two gates that were never built.
```

So the serial has begun to feed the comic, and the comic's own commit message cites the serial by
filename. That is a closed loop, and it is worth being precise about what it does and does not prove. It
proves the chronicle is being read inside the project and used as source material. It does not prove the
chronicle is *right*. The figures quoted in that commit message — 66 commits, 14 assembly commits, 5
retroactive rewrites, 4 probes, 101,467 bytes, 129 manifest rows against 172 files — are the previous
instalment's figures, carried forward without re-derivation. If the previous instalment was wrong, the
comic is wrong in the same way. That is a real risk of a self-citing series and the chronicle should name
it rather than enjoy the recursion.

Issue #15 arrives on 28 November at 14:24: *"Ask Her What She Painted"*, 4,705,475 bytes — smaller than
its predecessors by an order of magnitude, which the commit does not explain. Three minutes later,
`dc576c96` fixes lettering collisions on page 33, growing the PDF by 227 bytes. That is the frontier of
this post: a two-hundred-and-twenty-seven-byte correction to one page of a comic, and eighteen CI checks
of which seventeen passed.

The series bible is rebuilt on the 21st too (`9c5d64da`), to 162 pages and 145 cards, folding in issues
#5 through #11.

---

## 4. The fold-in: ten subsystems become one package

At 22:39 local on 22 November, the fold-in begins. It is worth reading the list of subjects in order,
because the shape of the operation is in the ordering:

```
bfdeb872 mem20prez: expand predictive recall into real memory-backed subsystem
359c3c31 mem20prez: add runtime CLI
e857c562 mem20prez: tests, MCP tools, absorbed redirect
bbbcaff1 mem20prez: MCP tools prez_status/predict/prefetch/outcome/doctor
3fa761c4 mem20prez: domain.py PredictiveRecallEngine (memory-backed)
e1256a78 mem20prez: StateStore (transitions + decayed access + outcomes)
ad792a08 mem20prez: complete domain with PredictiveRecallEngine + grounded prefetch
1f8bbfdd memory_engine: absorb predictive recall + temporal APIs (was mem20prez / memorytimemachine)
61224e20 memory_engine: real predictive recall (replace PLACEHOLDER)
7b2df9cd memory_engine: predictive StateStore (transitions, access, outcomes)
eaf89f2f memory_engine: export predictive + temporal as first-class public API
03730576 memory_engine: temporal API (as_of, timeline, diff, snapshot)
8d01daf3 remove mem20prez domain (absorbed into memory_engine)
2b5a2271 remove mem20prez runtime (absorbed into memory_engine)
fc794272 remove mem20prez store (absorbed into memory_engine)
278098e7 remove mem20prez pyproject (absorbed into memory_engine)
44f2fc5e remove mem20prez __init__ (absorbed into memory_engine)
1f361377 remove mem20prez tests (absorbed into memory_engine)
5d3d01e7 remove mem20prez MCP tools (API is on memory_engine now)
```

Seven commits to build `mem20prez`, five to move its contents into `memory_engine`, seven to delete the
package it came from. That is the pattern, repeated ten times, and it is a good pattern: build the thing
where it is legible, then move it, then delete the empty shell. The alternative — editing the destination
while the source is still authoritative — is how you end up with two implementations of the same function
that disagree.

The first commit names the defect it is fixing. `bfdeb872`: *"Replace absorbed Counter/demo stub
(`mem20predictiverecallenginez`) with short package `mem20prez` that learns topic transitions, prefetches
grounded facts only via memory_engine, records outcomes, and exposes `prez_*` MCP tools + CLI."*

A "Counter/demo stub" is a capability that reports a number by counting something, rather than by doing
the thing. It is the exact class of defect the project's own honesty rule exists to catch, and the fix
here is not to relabel the stub but to replace it: `61224e20` is titled *"memory_engine: real predictive
recall (replace PLACEHOLDER)"* and adds 172 lines to a 1-line file.

What survives from that commit is a module whose header states its own limits:

```python
"""Predictive recall -- first-class memory_engine capability.

Learns topic transitions and decayed access from real recall traffic,
predicts next topics, and prefetches grounded facts only (firewall respected).
Previously mem20prez subsystem; now part of the engine.
"""
...
MIN_SUPPORT = 2
```

`MIN_SUPPORT = 2` means the model will not claim a transition until it has seen it twice. A one-off pair
of recalls is not a pattern. That is a small thing and it is the difference between a predictor and a
coincidence generator.

**What broke.** The absorbed subsystem's predictive recall was a Counter. It counted topic occurrences and
called the count a prediction. Nothing in the surface manifest could see that: the tool was registered,
the domain had a function, the function returned a dict. The defect was not detectability, it was
substance.

**What we learned.** A tool that returns a plausible number is not evidence that a capability exists. The
check that catches this is not "does it run" but "does it refuse when it has no grounds" — which is why
`MIN_SUPPORT` matters more than the 172 lines around it.

Then the same treatment for nine more: temporal (`as_of`, `timeline`, `diff`, `snapshot`), episodic graph,
sensory/batch ingest, skills, cognitive search, session continuity, outcome verification, fault
containment, and finally the three that had no implementation at all.

Counting the subjects that mention the engine:

```
$ git log --format='%h %s' 77b72a1a..df78c415 | grep -i 'memory_engine' | wc -l
47
$ git log --format='%h %s' 77b72a1a..df78c415 | grep -c '^[0-9a-f]* remove'
38
```

Forty-seven engine commits, thirty-eight removals. The folder at the end of the window holds twenty-three
top-level Python modules and ten test files:

```
$ ls memory_engine/*.py | wc -l
23
$ ls memory_engine/tests/
test_contract.py            test_grounded_firewall.py    test_recall_at_bitemporal.py
test_error_model.py         test_integrations.py         test_substrate_4_0.py
test_event_time_provenance.py  test_pii_non_destructive.py
test_fact_fiction_labeling.py  test_properties.py
```

Ten test files for twenty-three modules is thin by some standards, but the names are the right names. The
two that matter most for this project's claims are `test_grounded_firewall.py` and
`test_fact_fiction_labeling.py`, because the entire epistemic architecture of mem20 rests on the
separation between what was observed and what was imagined. The 26 November diary entry already records
that neither of those files carries a `unit` marker and neither is in the CI green set:

> no CI job executes the partition-guard tests (`memory_engine/tests/test_grounded_firewall.py` and
> `tests/test_memory_api.py::test_two_stores_do_not_leak_into_each_other` carry no `unit` marker and are
> not in the CI green set)

That is a finding from a Teamily agent's first job, filed as an issue, and it is still open at this
frontier. The file exists. The test exists. Nothing runs it. This is the same failure the serial has
documented three times now in three different guises — a gate that is not wired, a check that is not in
CI, a guard whose skip list omits the case it was written for — and it is worth stating plainly that the
fold-in did not fix it.

The whole fold-in, from baseline to the candy commit, is:

```
$ git --no-pager log --format='%h %s' 77b72a1a..df78c415 | wc -l
100
$ git --no-pager diff --stat 77b72a1a df78c415 | tail -1
 4670 files changed, 16455 insertions(+), 4539 deletions(-)
```

One hundred commits, four thousand six hundred and seventy files, sixteen and a half thousand lines added,
four and a half thousand removed, in about thirty-two hours. That is the largest single operation in the
project's recent history and it happened on a Sunday.

---

## 5. The candy move, or: four thousand five hundred and thirty-two renames

At 06:34 UTC on 23 November — 23:34 local on the 22nd — `df78c415` lands:

```
candy: move all mem20*z with len(name)>15 into candy/; dewire estate

- 87 top-level + absorbed long packages under candy/
- long MCP tools under candy/mcp_tools/
- discover_packages skips candy/ and long names
- MCP temporal interval inlined (no candy import)
- candy/ tracked; estate must not load it
```

The diff is almost entirely renames:

```
$ git --no-pager show --name-status --format='' df78c415 | awk '{print $1}' | sort | uniq -c
      2 M
   4532 R100
```

Four thousand five hundred and thirty-two files renamed with 100% similarity. Two files modified. That
is not a refactor. That is a `mv`.

The rule the commit states is mechanical: a package at the repository root whose name is longer than
fifteen characters moves into `candy/`. `candy/README.md` writes the rule as a table:

| Location | Estate? |
|----------|---------|
| Root `mem20*z` with `len(name) <= 15` | Yes — consolidation boxes |
| `candy/**` | **No** — quarantine only |

And then, under a heading called *Dewire*:

> `mem20verify.testrun.discover_packages` skips `candy/` and any long `mem20*z` name.
> `.mem20-absorbed-map.json` has no long-package entries.
> `mcp/tools/` has no long-package tool modules.
> MCP admission code does not import packages from `candy/`.
>
> Do **not** put `candy/` on `PYTHONPATH` for boot.

Four promises, each individually checkable, each written in the imperative. The 23 November diary entry
adds the honest note about what was actually being quarantined:

> Long top-level packages were almost entirely 290-byte `from mem20core.core import *` stubs; absorbed
> trees were packaging husks. Quarantine removed clutter, not product depth.

That sentence is doing a lot of work and deserves to be read twice. The repository had accumulated a large
number of `mem20*somethingz` directories whose entire content was a two-line re-export. Moving them into a
quarantine directory made the root readable. It did not make anything work that had not worked, and the
diary says so, unprompted, in the same entry that reports the move. That is the register the project's own
engineering culture asks for.

**What broke.** Nothing yet. This is the rare case in this post where the commit that causes the week's
worst defect is, at the moment it lands, entirely correct.

**What we learned.** Nothing yet, either. The lesson does not arrive until the 25th, and when it does it
arrives as a `ModuleNotFoundError`.

### The arithmetic of the promise

Now check the four promises at the frontier, six days later.

**Promise one: `discover_packages` skips `candy/`.** The dewire commit is `8b37087f`, on
`mem20verify/mem20verify/testrun.py`, 9 insertions against 21 deletions. A deletion-heavy patch to a
discovery function is what you want to see: the fix removed a special case and replaced it with a
containment check.

**Promise two: `.mem20-absorbed-map.json` has no long-package entries.** This one is false, and the way it
became false is the whole story. The map has exactly two top-level keys at the frontier:

```
$ python3 -c "import json;d=json.load(open('.mem20-absorbed-map.json')); print(list(d))"
['root', 'mapping']
$ python3 -c "import json;d=json.load(open('.mem20-absorbed-map.json')); print(len(d['mapping']))"
178
```

One hundred and seventy-eight mapping entries. And their values:

```
$ python3 -c "import json;d=json.load(open('.mem20-absorbed-map.json')); print(repr(d['root']))"
'/opt/mem20'
$ python3 -c "import json;d=json.load(open('.mem20-absorbed-map.json')); print(list(d['mapping'].items())[0])"
('mem20multimodaldatanormalizerz', '/opt/mem20/candy/absorbed/mem20agentz__mem20multimodaldatanormalizerz/mem20multimodaldatanormalizerz')
```

Every entry points *into* `candy/`. One hundred and seventy-nine occurrences of the string `opt/mem20` in
that file, of which 178 are map values and one is the root. The quarantine is, at this frontier, the import
target for 178 absorbed modules.

**Promise three: `mcp/tools/` has no long-package tool modules.** Also false, and deliberately so. There
are 136 files in `mcp/tools/` at the frontier. On 25 November, eighty-one of them were moved back from
`candy/mcp_tools/` in commit `9d945ddd`, four more were recovered from 21 November history in `56e33a13`,
and two more — `lattice_tools.py` and `eventstream_tools.py` — came back in `cd44c8f5`. The 19 files that
stayed behind are two-line stubs:

```
$ for f in candy/mcp_tools/*.py; do printf "%-70s %s\n" "$(basename $f)" "$(wc -l < $f)"; done
mem202dand3dartproductionoptimizationpipelinez_tools.py                2
mem20acquisitionandpartnershipscoutz_tools.py                          2
mem20adversarialqacrewz_tools.py                                       2
mem20aigamestudiobuilderz_tools.py                                     2
mem20ailevelarchitectz_tools.py                                        2
mem20aipipelinecostoptimizerz_tools.py                                 2
mem20aiproductionstudiooperatingsystemz_tools.py                       2
mem20antiexploitationrewardshieldz_tools.py                            2
mem20apishapeshiftinggatewayz_tools.py                                 2
mem20assetintakecatalogingandvalidationpipelinez_tools.py              2
mem20capabilitymarketplacez_tools.py                                   2
mem20connectormarketplacez_tools.py                                    2
mem20demandforecastandcapacitybrainz_tools.py                          2
mem20livemodelfusionz_tools.py                                         2
mem20liveprojectdemonstrationenginez_tools.py                          2
mem20livingagenteconomyz_tools.py                                      2
mem20loreragcontentgeneratorz_tools.py                                 2
mixedinitiativefocusenginez_tools.py                                  17
```

Eighteen files of two lines each — a docstring and `from __future__ import annotations` — and one of
seventeen lines that is a real module doing real work (`mixedinitiativefocusenginez`). The nineteen are not
a class; they are eighteen stubs and one helper that got caught by a rule about filename length.

**Promise four: MCP admission code does not import from `candy/`.** Also false, by design, and stated as
such in the diary.

So: one promise kept mechanically, one fully reversed, one partially reversed, one fully reversed. The
`candy/README.md` at the frontier still says `Do not put candy/ on PYTHONPATH for boot` while the absorbed
map points every entry into it. The README is not lying — nothing puts the directory on `PYTHONPATH` — but
a reader would be forgiven for concluding the quarantine held. It did not. It was converted into the import
root by a commit that says so, and the README was not updated to match.

**What broke.** A directory-level rule was used as a substitute for an import-level rule. Moving files out
of the way does not stop anything from importing them; it only stops the *default scan* from finding them.
The moment something needs the code, the import path is rebuilt, and the directory becomes load-bearing
again.

**What we learned.** Write the rule you can enforce, not the rule you can describe. "The estate must not
load `candy/`" is unenforceable by itself — it is enforced by `discover_packages` skipping the directory,
and that function governs discovery, not import. If the requirement is really "no import may resolve into
`candy/`", the gate has to be an import-time gate, and there is no such gate in this repository at this
frontier. There is a `Syntax gate` job, a `Gitlink guard`, a `Lock pin freshness` job, a `doc-count drift
gate`, and an `artifact evidence` gate. There is nothing that fails when a module resolves its domain out
of a quarantine directory.

This is the second time in the serial that the difference between a gate and a sentence has mattered. The
fourth instalment's subject was two gates that were never built — tag monotonicity and dated-record
exclusion. This week adds two more that were written as sentences and never became gates: "candy is not
estate" and "the absorbed map has no long-package entries".

---

## 6. The server could not start

The 25 November session begins with a sentence that has no softening in it:

> Owner directed the repair after re-verification showed the MCP server could not start at HEAD.

Source: `docs/controlfiles/DIARY.md`, *"2026-11-25 — session: restore the MCP server + wire in the 19
unwired tools"*.

The mechanism:

> The Nov 23 candy move left 81 of the 122 `tools.*` modules the server
> expects stranded in `candy/mcp_tools/`; `verify_mcp.py` died on import
> (`ModuleNotFoundError: tools.mem20datalocalityoptimizerz_tools`).

Eighty-one of one hundred and twenty-two. Two-thirds of the server's tool modules were in quarantine. The
server imports them by name, at module scope, before it can answer a single request. So the server did not
degrade; it did not start. And it did not start for a day and a half, because nothing in CI exercises a
cold start of the full server on every push except the `MCP handshake (shallow clone)` job — and that job
was red on `df78c415` and stayed red on every commit for the rest of the window.

That is worth sitting with. The check that catches "the server is broken" existed, ran on every push, and
was red. And the work continued for six days with it red, because a red check with a familiar name stops
being read. The previous instalment already noted this pattern with the `artifact evidence` gate failing
every CI-maintenance push by construction. Here it is the other way round: the gate that would have said
*the product does not start* was correctly red, and was treated as background noise.

### The four modules that were never there

The next finding is the one that most repays attention, because it is a case of a plausible story being
false.

The first read of the situation is obvious: the candy move stranded 85 modules, 81 came back, and 4 are
missing. The diary records what actually happened:

> The 4 "missing" modules (`mem20predictiverecallenginez`,
> `mem20sensorymemoryingestz`, `mem20skillmemorytransferz`,
> `mem20personalcognitivesearchz`) were NOT lost in the candy move: they did
> not exist at the pre-move commit either. They were deleted in the Nov 22-23
> dewire sequence. Their exact contents were recovered from the Nov 21 commit
> `7668e1d691` and restored (commit `56e33a13`) — no regeneration, no stubs.

Four modules, deleted by the same sequence that created them. Look at the fold-in commit list again: those
four subsystems are the ones being folded *into* `memory_engine` — predictive recall via `mem20prez`,
sensory ingest, skill transfer, cognitive search. Each was moved into the engine and then its MCP tool
module was deleted, in a commit titled *"remove predictive MCP tools (API is on memory_engine now)"* and
three siblings. That is coherent. That is what a fold-in looks like.

Then the surface count required them back, because the tool names were still part of the 487 that the
server was supposed to serve. So they were restored — from history, byte-identical (`56e33a13`, four files,
96 lines, all additions) — and now the repository has MCP tool modules whose only job is to call into
`mem20predictiverecallenginez.domain`, a package that does not exist.

**What broke.** A restore and a fix were confused. The modules were restored to their pre-deletion state,
which is the state they were in when their backing packages were being deleted. Restoring the caller does
not restore the callee.

**What we learned.** When you restore a file from history, restore the invariant it depends on too, or
record that you did not. The diary does the second thing, and that is the difference between this being an
entry in the ledger and being a defect nobody knows about:

> `mem20sensorymemoryingestz`, `mem20skillmemorytransferz`,
> `mem20personalcognitivesearchz` have NO `domain.py` at all (verified: it
> never existed, not even at Nov 21). Their `__init__`/`runtime` reference a
> `domain` module that is absent, so their status/doctor tools can never
> succeed on call. Flagged, not fixed — writing those three `domain.py`
> implementations is real feature work, not wiring.

Verified at the frontier, six days later:

```
$ for d in candy/absorbed/mem20fabricz__mem20sensorymemoryingestz/mem20sensorymemoryingestz \
           candy/absorbed/mem20fabricz__mem20skillmemorytransferz/mem20skillmemorytransferz \
           candy/absorbed/mem20famz__mem20personalcognitivesearchz/mem20personalcognitivesearchz; do
    echo "-- $d"; ls $d; done
-- candy/absorbed/mem20fabricz__mem20sensorymemoryingestz/mem20sensorymemoryingestz
__init__.py  __main__.py  ecosystem.py  runtime.py  tests  web
-- candy/absorbed/mem20fabricz__mem20skillmemorytransferz/mem20skillmemorytransferz
__init__.py  __main__.py  ecosystem.py  runtime.py  tests  web
-- candy/absorbed/mem20famz__mem20personalcognitivesearchz/mem20personalcognitivesearchz
__init__.py  __main__.py  ecosystem.py  runtime.py  tests  web
```

No `domain.py` in any of the three. `__init__.py`, `__main__.py`, `ecosystem.py`, `runtime.py`, a `tests`
directory and a `web` directory — a complete packaging skeleton with nothing at the centre. And the
restored tool module loads exactly that centre:

```python
def _load():
    p=os.path.join(_REPO_ROOT,"mem20sensorymemoryingestz")
    if p not in sys.path: sys.path.insert(0,p)
    import mem20sensorymemoryingestz.domain as domain  # type: ignore
    return domain
```

`_REPO_ROOT` is computed by walking three directories up from the tool module, which lands on the
repository root. It then looks for `mem20sensorymemoryingestz` at the root — and there is no such
directory, because the package lives at `candy/absorbed/mem20fabricz__mem20sensorymemoryingestz/
mem20sensorymemoryingestz`. So `_load()` fails before it ever reaches the missing `domain.py`. The tool
reports an error and the error is a `ModuleNotFoundError`, not a `FileNotFoundError`, because the import
system finds nothing at all.

Two separate defects, compounding:
1. The tool module resolves its package by a hard-coded root-relative path that the candy move invalidated.
2. The package it would find, if it found it, has no `domain.py`.

Only the second was flagged. The first is visible in the file and was not mentioned in the entry, because
at the time of writing the entry the absorbed map had been re-pointed and the author believed the import
path was solved. It was solved for the map-driven finder, which is a different mechanism from this
module's own `_load()`.

**What broke.** The absorbed-map re-point was applied to one import mechanism and assumed to cover the
others. Each tool module carries its own path setup, and those were not audited.

**What we learned.** Three import mechanisms, three fixes. `_mem20_absorbed_finder` reads the map;
`tools/*_tools.py` modules compute `_REPO_ROOT` and insert paths themselves; `_bootstrap.py` files compute
`REPO_ROOT` from `parents[N]`. A repair to any one of them leaves the other two broken, and the diary entry
that reports "the map is re-pointed" reads as though the problem is solved when it is solved for one third
of the callers.

### The bootstrap off-by-two

Which is exactly what the next finding is:

> Lattice/eventstream `_bootstrap.py` computed `REPO_ROOT` as
> `parents[2]`, which lands in `candy/absorbed/` under the new layout.
> Now walks up to the dir containing `.git` or `mcp/server.py`, with the old
> value as fallback.

`parents[2]` is the third ancestor of `__file__`. Under the old layout — package at the root, file at
`<pkg>/<pkg>/_bootstrap.py` — three levels up is the repository root, which is right. Under the new layout
the file is at `candy/absorbed/<parent>__<member>/<member>/_bootstrap.py`, so three levels up is
`candy/absorbed/`, which exists, which is not the repository root, and which therefore resolves silently
to a directory with no `mcp/` in it.

This is the worst kind of path bug: it does not raise at the point of the mistake. It produces a
`REPO_ROOT` that is a real directory, and the failure surfaces later as an import that cannot find a
sibling.

The fix is the right one — walk up until you find `.git` or `mcp/server.py`, and keep `parents[2]` as a
fallback so the old layout still works. That is belt and braces, and it costs four lines.

The same class of bug appears again on 28 November, six days later, in a different package:

```
3657becf Fix clicheck import: governance repo-root was parents[2], now parents[4] (gateway moved under candy/)
```

`parents[2]` → `parents[4]`. Same off-by-two, different depth, different package, found by a different
session, six days later. The first fix walked up until it found a landmark; the second hard-coded a deeper
integer. Both work today. Only one of them survives the next move.

**What broke.** `parents[N]` is a positional assumption about directory depth. It is correct exactly until
something moves.

**What we learned.** Resolve a root by landmark, not by depth. `parents[4]` is a number that will be wrong
again; `while not (d / ".git").exists(): d = d.parent` is a rule. The 25 November fix understood this. The
28 November fix did not, and `3657becf` is a one-line change that will have to be made again.

---

## 7. The gate that could not see what it was counting

Registering a tool is not the same as wiring it. The repository has known this since 2026-11-01, and
`web/scripts/extract-tools.py` says so in its docstring, which is the single most instructive paragraph in
the repository this week:

> **WIRING GATE (added 2026-11-01)**
> A `mt.Tool(...)` declaration is not a tool. It only becomes one if the mixin
> class that declares it is actually inherited by `Mem20MCPServer` in
> `mcp/server.py` — that inheritance is what runs `register_*_tools()` and
> populates `self.tools`. Two modules (`eventstream_tools.py`,
> `lattice_tools.py`, merged in PR #161) declared 10 tools whose mixins were
> never added to the class bases, so the catalog advertised 282 tools while the
> running server served 272. The catalog is the surface users trust, so it must
> count what the server can actually answer, not what the source tree mentions.
>
> This script therefore parses `mcp/server.py`, collects the base classes of
> `Mem20MCPServer`, maps each mixin class to the module that defines it, and
> counts only tools from wired modules. Orphaned declarations are reported on
> stderr and in the payload's `unwired` field so the gap stays visible instead
> of silently inflating the count.

Two numbers, 282 and 272, ten tools apart, and the gap is exactly the ten declarations in the two modules
whose mixins were never added to the class bases. The paragraph is dated, it names the PR, it names both
modules, it states the fix and the reason for it.

Now read the scanner's own opening lines:

> Scanned modules (the registry is NOT confined to mcp/tools/):
>   mcp/tools/*.py   per-domain mixins (world, vcs, fs, db, cloud, ...)
>   mcp/*.py         core mixins + server (memory 52, cognitive 19, roadmap 4,
>                    job 2). These were missing from the first version of this
>                    script, which reported 203 tools instead of 270.

So the scanner looks at `mcp/tools/*.py` and `mcp/*.py`. Nothing else. Which means:

> While `lattice_tools.py`/`eventstream_tools.py` sat in candy/, their 10
> declarations were invisible to the gate: the unwired count read 9 instead
> of the true 19. Moving them back made the gate honest again. Lesson: a
> tool hidden from the scan is not a tool fixed — the gate can only see what
> is under `mcp/`.

This is the second-order version of the same defect. The 2026-11-01 gate was built to catch declarations
that were not wired. On 23 November, ten declarations were moved out of the scanned tree entirely — two of
them being *precisely* the ten that the gate was built for, the ones from PR #161 — and the gate's unwired
count went *down*, from 19 to 9, while the real number stayed at 19.

A gate that counts orphans will under-report orphans if you delete the orphans from its field of view.

The sequence at the frontier, with the counts:

```
487 tools / 129 domains, 19 unwired   (7662a99f — after restoring the modules, before wiring)
506 tools / 133 domains, 0 unwired    (924418d2 — the 19 wired in)
527 tools / 135 domains, 0 unwired    (ba6a7123 — assistz + schoolz, 21 more)
```

Sixty-one tools added across two commits, and the number to hold in mind is 19: the count that was wrong
by ten when the modules were in quarantine, and correct again only once they came back into the scanned
directory.

The nineteen, by family: gateway 3, lattice 5, memory_engine 6, stream 5.

**What broke.** The scanner's scope was the gate's scope. Anything outside `mcp/` did not exist to it.

**What we learned.** A gate's blind spot is its scan list, and the scan list is the first thing a
reorganisation invalidates. When a check reports an improving number immediately after a large move,
suspect the move before believing the number.

### Inventories that shrank by 44,695 lines

The wiring commit `924418d2` regenerates `toolchest/inventory.json` and the diff is:

```
toolchest/inventory.json | 46163 +------------------
21 files changed, 2272 insertions(+), 44695 deletions(-)
```

Forty-four thousand six hundred and ninety-five deletions against two thousand two hundred and seventy-two
insertions, for a commit that added thirteen tools. The explanation is in the 25 November diary and it is
not a defect, but it is exactly the kind of thing that looks like one:

> surface manifest + toolchest inventory regenerated (inventory now mcp=506, cli=20, subsystem=69,
> total=595 — the cli count dropped from the old file's 1356 because refresh counts binaries found
> on-box, not the old file's scope).

`cli: 1356 → 20`. The inventory had been recording a CLI count of 1,356, which is not a plausible number of
mem20 command-line tools; it is a number of files matching a glob on one particular machine at one
particular time. On the 25th it was regenerated on a host where the glob matched twenty. The inventory
therefore shrank by forty-four thousand lines while the product grew by thirteen tools.

At the frontier the counts are:

```
$ python3 -c "import json;d=json.load(open('toolchest/inventory.json')); print(d['counts'])"
{'mcp': 527, 'cli': 21, 'subsystem': 69, 'total': 617}
```

`mcp 527`, `cli 21`, `subsystem 69`, `total 617`. And 527 + 21 + 69 = 617. The arithmetic closes. That is
not nothing: an inventory whose categories sum to its total is an inventory you can check by hand.

But the `cli` figure is a host artifact. It went 1356 → 20 → 21 across three days, not because any CLI was
added or removed but because the generator was run on different machines. The `host` field in the file
changed with it, from `localhost` to `htch-runtime`.

**What broke.** A count of local binaries was presented in the same object as counts of repository
artifacts, with nothing to distinguish them.

**What we learned.** A generated inventory is evidence about the machine that generated it. The `mcp` and
`subsystem` counts are properties of the tree; the `cli` count is a property of the box. When they live in
the same `counts` object and sum to a `total`, the transient one contaminates the durable one.

---

## 8. Twenty-one empty files, and one that was a genuinely empty school

On 25 November, after the server was back, someone asked what "the 19 and 21" were. The answer is a small
masterpiece of a finding:

> The 19 and the 21: `candy/mcp_tools/` holds 19 files (18 two-line stubs plus
> `mixedinitiativefocusenginez_tools.py`, 17 lines, a plain helper, not an MCP
> module). None of the 19 declares a mixin or a tool. The other 2 stubs are in
> `mcp/tools/` itself: `mem20assistz_tools.py` and `mem20schoolz_tools.py`,
> each just a docstring and one import line. 19 + 2 = 21 empty tools files doing
> nothing.

Twenty-one files that exist, are tracked, are named like tool modules, and declare no tools. Eighteen in
quarantine and two in the live tree, each two lines. Plus one seventeen-line helper with a real function in
it that a length rule swept up.

Then the two live ones were filled in, and the two have completely different stories.

### assistz: the subsystem was real, the wiring was not

> Assists (mem20assistz): the subsystem was real — `domain.estate_context()`
> and `ecosystem.probe()` both existed. Wrote `mcp/tools/mem20assistz_tools.py`
> (status -> estate_context, doctor -> probe). The doctor first reported 3/6
> peers reachable (ok False): the toolchest peer called `load_inventory()` with
> no path (it requires one), and the sitemapz peer imported
> `mem20sitemapz.policy` without the src layout on sys.path. Fixed both in
> `mem20assistz/ecosystem.py` (pass the inventory path; insert
> `mem20sitemapz/src` before importing). Also fixed `domain.estate_context()`
> to read the total from `counts.total` when the top-level `total` key is
> absent (the refreshed inventory nests it). Doctor now reports 6/6, ok True.

Note the progression: 3/6, then 6/6. And note that the 3/6 was not a bug discovered in the tool. It was a
bug *revealed* by writing the tool. For as long as `mem20assistz_tools.py` was two lines, nothing called
`probe()`, so nothing knew that two of six peer checks were broken. The moment the doctor tool existed, it
reported honestly, and its honest report was that a third of the estate was unreachable.

That is the value of the stubs being a defect. A stub is not neutral: it hides the state of the thing
behind it, because nothing exercises it.

Also worth noting: `estate_context()` read `total` from the top level of the inventory, and the refreshed
inventory nests it under `counts`. Same shape as the `_bootstrap` bug — a consumer reading a field at the
level it used to be at. Two independent instances in one week.

### schoolz: the subsystem did not exist

> Schoolz (mem20schoolz): the subsystem was broken, not just stubbed. Its
> `__init__.py` imported `Kiln, KilnError, OpFailed, EngineMissing,
> ValidationFailed` from itself (a self-import that can never resolve) and
> fourteen domain functions from a `domain.py` that never existed — not at
> HEAD, not at Nov 21 either. The three source subsystems it claims to
> consolidate (`mem20apprenticeshipruntimez`, `mem20trainingz`,
> `mem20certificationz`) exist nowhere in the tree.

A package whose `__init__.py` imports from itself. That is not a typo you can fix with a rename; it is a
statement that the module's contents were meant to come from somewhere that was never written. And the
three subsystems it claims to consolidate do not exist anywhere. The package was a name, a docstring, a
version string, and an import graph pointing at nothing.

So 621 lines were written from scratch:

```
$ wc -l mem20schoolz/mem20schoolz/domain.py
621 mem20schoolz/mem20schoolz/domain.py
```

And the diary describes what is in it, with the one sentence that matters most:

> a JSON store (`~/.mem20/mem20schoolz/state.json`, `MEM20_SCHOOLZ_STORE` override) with courses,
> lessons, learning paths, progress, exams, attempts, credentials (hash-verified), mentors, sessions,
> evaluations, skill levels 0-5 (points = lessons + 2 x passed exams), and progression plans. Nothing
> seeded, nothing faked — an empty catalog is an empty school.

*Nothing seeded, nothing faked — an empty catalog is an empty school.* That is the sentence the whole
project's culture is built on, and it is being applied to a school. The easy version of this commit would
have been to seed a demo course so the storefront looked alive. The version that shipped returns an empty
list from `list_courses()` on a fresh install.

The level formula is in the file and it is auditable:

```python
def skill_level(skill: str, learner: str | None = None) -> dict:
    """Level 0-5 for ``skill``.
    ...
    points = completed lessons + 2 x passed exams (0 -> 0, 1-2 -> 1, ...
        1: "1-2 points",
        2: "3-4 points",
        3: "5-7 points",
        4: "8-11 points",
        5: "12+ points",
```

```
points = lessons + 2 * exams
```

A passed exam is worth two completed lessons. The bands are 0, 1–2, 3–4, 5–7, 8–11, 12+. Monotonic,
non-overlapping, no gaps. Someone thought about it.

### The Kiln correction

The other half of that entry is a correction from the owner, and it belongs in this post because it is a
rare case of a fact being wrong in a way that only a person could catch:

> Kiln: Jesse corrected that Kiln is native mem20, the AI 3D modeler (mem20kilnz), not absorbed and not
> part of schoolz. Verified: kilnz is not in the absorbed map, it lives at the repo root, and its tools are
> already on the surface via kilnz_tools.py. The schoolz Kiln import was a stray copy-paste; removed it and
> the Kiln names from schoolz `__all__`.

An agent writing a training subsystem from scratch imports a Kiln — a teaching kiln, a furnace, somewhere
you fire things. It reads as domain-appropriate vocabulary. It is in fact the name of the project's own 3D
modeler, and importing it into `schoolz` created a dependency on a renderer from a school.

The verification method is the part worth copying: *"Verified: kilnz is not in the absorbed map, it lives
at the repo root, and its tools are already on the surface via kilnz_tools.py."* Three checks, each one
mechanical, and if any of them had gone the other way the correction would have been wrong.

The `__init__.py` at the frontier carries the correction as a comment:

```python
# The Kiln (Kiln, KilnError, OpFailed, EngineMissing, ValidationFailed) is the
# native mem20kilnz AI 3D modeler, not part of schoolz — it lives in
# mem20kilnz and is exposed by kilnz_tools.py. Do not re-export it here.
```

**What broke.** An agent's plausible-sounding domain vocabulary collided with a real product name.

**What we learned.** Plausibility is not evidence of correctness, and the way to check a name is to grep
for it as a package, not to reason about whether it belongs. The correction cost three greps.

### The gate that disagreed with the runtime, three times

Wiring a tool in this repository requires changing three lists:

> Added `ShapeShiftToolsMixin`, `MemoryEngineToolsMixin`, `LatticeToolsMixin`,
> `EventStreamToolsMixin` to `_MIXIN_SPECS`, to the `if False:` static class bases (the extractor's source
> of truth), and to `_setup_tools` register calls — all three lists, or runtime and gate disagree.

Three lists. `_MIXIN_SPECS` is what the server actually builds; the `if False:` class bases are what the
AST extractor reads; `_setup_tools` is what registers. Omit the second and the tool works but the catalog
does not list it. Omit the first and the catalog lists a tool the server cannot answer — which is precisely
the 282-vs-272 defect that the wiring gate was built to catch.

And then the sentence that tells you how fragile the mechanism is:

> Note the register calls live inside the `_src` string literal in
> `_build_mem20_server_class`, so they are literal `\n` in the file, not real newlines.

The server's class is built from a string literal. The registration calls are text inside that string.
They are not code until the string is evaluated. Which means the file that defines the server is, in part,
a generator for the file that defines the server, and an editor that reformats it would silently change
what the server does.

This is the third instalment in a row where the wiring mechanism is the interesting thing. The first
covered the class-bases-plus-register-calls pair. The second covered the gate that was never built. This
one covers the third list — the AST-visible one — and the fact that all three have to be edited by hand in
the same commit or the gate and the runtime diverge.

**What broke.** Nothing, this time. All three lists were edited correctly, and the surface count moved as
predicted.

**What we learned.** A registration that must be made in three places is a registration that will one day
be made in two. The only defence is a gate that compares the two derived views — which exists
(`surface_manifest.py --check`) and which was run.
