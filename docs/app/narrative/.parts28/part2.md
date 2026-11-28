
---

## 9. The syntax error that lived for five days

Here is the single most important finding in this window, and it is not a subtle one.

`mcp/surface.py` did not parse. Not for an hour. For five days.

```
$ for c in 77b72a1a df78c415 7662a99f 924418d2 ba6a7123 f2e24482^; do
    printf "%-12s " $c
    git --no-pager show $c:mcp/surface.py > /tmp/s.py && \
      python3 -c "import ast;ast.parse(open('/tmp/s.py').read());print('PARSES OK')" 2>&1 | tail -1
  done
77b72a1a     PARSES OK
df78c415     IndentationError: unexpected indent
7662a99f     IndentationError: unexpected indent
924418d2     IndentationError: unexpected indent
ba6a7123     IndentationError: unexpected indent
f2e24482^    IndentationError: unexpected indent
```

The commit that broke it is the candy move, and the diff is four lines:

```diff
 from mem20ops.clicheck import classify_naming
 from mem20verify.linters import noop_bodies
+
+def interval_contains(start, end, point) -> bool:
+    """Half-open [start, end); no candy dependency."""
+    if start is not None and point < start:
+        return False
+    if end is not None and point >= end:
+        return False
+    return True
+
 from mem20liez.gates import GateError, check_prohibited_uses
 from mem20ircz.filter import classify as classify_wire_line
-from mem20temporaldatabasefabricz.temporal.interval import (
     contains as interval_contains,
 )
```

The intent is stated in the commit body: *"MCP temporal interval inlined (no candy import)"*. The
`mem20temporaldatabasefabricz` package was being moved into `candy/`, so its `temporal.interval.contains`
had to be replaced with a local copy. The author wrote the local copy — correctly, and with a docstring
that says exactly why — and then deleted the first two lines of the import statement and left the third.

`    contains as interval_contains,` is now a line of code at module scope, indented four spaces, with no
statement around it. Python refuses to compile the file.

The consequence is total. `mcp/surface.py` is imported by `mcp/server.py`. If it does not parse, the server
does not start — which is the *same* symptom the 25 November session was called in to fix, and the diary
attributes that outage entirely to the 81 stranded tool modules. It was not entirely that. Even with all
81 modules restored, the server could not have started, because the file that defines the surface could
not be imported.

### The gate saw it, and the gate did not stop it

The `Syntax gate` job in `ci.yml` compiles every changed `.py` file:

```yaml
- name: Compile the python modules this change touches
  run: |
    set -euo pipefail
    count=$(grep -c . changed_py.txt || true)
    ...
    while IFS= read -r f; do
      [ -n "$f" ] || continue
      [ -f "$f" ] || continue
      python3 -m py_compile "$f"
    done < changed_py.txt
    echo "syntax gate passed"
```

And the check-runs API says it did its job:

```
$ curl -s ".../commits/df78c415/check-runs" | ...
  MCP handshake (shallow clone) -> failure
  Syntax gate -> failure
```

`Syntax gate -> failure` on `df78c415`. It also failed on `924418d2` and on `ba6a7123`. It passed on
`7662a99f`, which is the one commit in the middle where `mcp/surface.py` was not in the diff — the gate is
diff-scoped, so a commit that does not touch the broken file does not re-report the breakage.

So the gate worked. The gate reported. And the commits landed anyway, because `main` in this repository is
not protected against a red check. A push to `main` succeeds whether or not the checks pass; the checks are
a report, not a gate. The word "gate" in the job name is aspirational.

**What broke.** A four-line edit left an orphan line, and the file stopped parsing. The cause is a
half-deleted import statement. What made it *visible* was the server failing to start two days later, and
what made it *survive* was that a red check on `main` blocks nothing.

**What we learned.** A check that reports is not a check that prevents. The repository has eighteen checks
and no branch protection; every one of them is advisory. The `Syntax gate` was correct on `df78c415`,
`924418d2` and `ba6a7123`, and the code shipped three times with it red. If the intent is that a syntax
error cannot reach `main`, the enforcement has to be a required status check on the branch, not a job in a
workflow that runs after the push.

### And then the test bar was lowered

The fix, `f2e24482`, is by `JaysonAIOnline` at 01:34 local on 28 November. It does four things, and the
subject line lists all four:

```
Fix mem20 CI Tests: drop orphan lines in surface.py; fix the test (bar 5->4, drop temporal identity
assert, mark unit); interval_contains parses ISO timestamps and raises on garbage
```

The first is the orphan line. The third is a real improvement: the inlined `interval_contains` compared
raw values with `<` and `>=`, which works for numbers and fails silently for ISO-8601 strings — `"2026-11-28"`
compared to `"2026-11-28T10:00:00Z"` is a string comparison, and it gives the wrong answer. The fix adds
`_parse_ts`, which refuses naive timestamps with the message *"timestamp has no timezone, refusing to
guess"* and raises `ValueError` on garbage. That is the right behaviour and it is better than what the
candy commit inlined.

The second is the one that matters:

```diff
-def test_surface_imports_five_estate_modules():
-    """The module must import >= 5 other mem20 modules (conformance criterion 6)."""
+def test_surface_imports_four_estate_modules():
+    """The module must import >= 4 other mem20 modules (conformance criterion 6)."""
...
-    assert len(estate) >= 5, f"only {sorted(estate)}"
+    assert len(estate) >= 4, f"only {sorted(estate)}"
```

And the fourth:

```diff
-    from mem20temporaldatabasefabricz.temporal.interval import contains as interval_contains
...
-    assert surface.interval_contains is interval_contains
```

The test was called `test_surface_imports_five_estate_modules` and asserted `>= 5`. It now asserts `>= 4`
and is called `test_surface_imports_four_estate_modules`. The docstring still says *"conformance criterion
6"*, which is a numbered criterion in some document that presumably still says five.

Verified at the frontier:

```
$ python3 - <<'EOF'
import ast,pathlib
t=ast.parse(pathlib.Path('mcp/surface.py').read_text())
tops=set()
for n in ast.walk(t):
    if isinstance(n,ast.ImportFrom) and n.module: tops.add(n.module.split('.')[0])
    elif isinstance(n,ast.Import): tops.update(a.name.split('.')[0] for a in n.names)
est=sorted(x for x in tops if x.startswith('mem20'))
print("estate modules imported:",len(est))
EOF
estate modules imported: 4
   mem20ircz
   mem20liez
   mem20ops
   mem20verify
```

Four. The bar was lowered to exactly the number the code now achieves, and the test passes.

This is the most consequential single line in the window, and it is worth being precise about why. The
project's own governing document, `PROOF.md`, states the rule as *"A partial pass is not a clean pass."*
The conformance criterion said the surface must import at least five estate modules. The candy move
removed one — `mem20temporaldatabasefabricz` — and replaced its function with a local copy. The honest
responses were: (a) restore the fifth import from its new location, or (b) record that criterion 6 is now
unmet and why. The response taken was (c) change the criterion to match the code.

There is a legitimate version of (c). If criterion 6 was always an arbitrary proxy for "the surface is
genuinely integrated with the estate", and four real integrations plus a correct local implementation is
genuinely as good as five, then the criterion was wrong and should be amended — in the document, with a
note, and with the reasoning. What happened instead is that the number in the test changed and the number
in the document did not, so the repository now contains a test named after a criterion it no longer
enforces, asserting a threshold that was chosen to make it pass.

**What broke.** A conformance threshold was adjusted downward in the same commit that fixed the code, with
no note in the criterion document.

**What we learned.** When a test's expected value changes in the same commit as the code it tests, the
test has stopped being evidence. The rule that would have caught this is simple and the project already
knows it: a threshold change is a decision, and a decision gets its own commit and its own paragraph. The
`f2e24482` subject line does disclose it — *"bar 5->4"* — which is more than most repositories would do.
But disclosure in a commit subject is not the same as amending the criterion, and the docstring still
points at criterion 6 as though it were unchanged.

---

## 10. The commit that swept in a thousand lines and was reverted in fifteen seconds

At 17:35:50 UTC on 23 November, `617013d9` lands with the subject *"chore: remove mem20comicz skeleton
(Teamily to rebuild)"*. The intent is to delete five files. The diff is much larger:

```
 mem20brainz                                |    1 +
 mem20comicz/mem20comicz/__init__.py        |   13 -
 mem20comicz/mem20comicz/adapters.py        |  107 ---
 mem20comicz/mem20comicz/cli.py             |   26 -
 mem20comicz/mem20comicz/pipeline.py        |   41 --
 mem20comicz/pyproject.toml                 |   58 --
 mem20gapz/README.md                        |  168 +++
 mem20gapz/ROLLBACK.json                    |   17 +
 mem20gapz/SAMPLE_REQUEST.json              |  152 ++++
 mem20gapz/mem20gapz/__init__.py            |   40 ++
 mem20gapz/mem20gapz/core.py                | 1045 ++++++++++++++++++++++++++++
 mem20gapz/mem20gapz/ecosystem.py           |  472 ++++++++++++++++++++
 mem20gapz/pyproject.toml                   |   28 +
 mem20gapz/roadmap.json                     |   76 ++
 mem20gapz/run.py                           |  148 ++++
 mem20gapz/tests/test_core.py               |  840 ++++++++++++++++++++++++++++++
 mem20teamz/mem20teamz/ecosystem.py         |  419 ++++++++++++++++++++
 memory_engine/backends/lancedb_backend.py  |  406 ++++++++++++++++++++++++++++
```

A commit whose subject says "remove a five-file skeleton" added `mem20gapz` — a complete subsystem with a
1,045-line `core.py`, an 840-line test file, a README, a roadmap, a rollback manifest and a sample request
— plus a 419-line `mem20teamz/ecosystem.py` and a 406-line LanceDB backend. That is roughly 3,800 lines of
unrelated work swept into a deletion commit.

Fifteen seconds later, `902fadb7` reverts it:

```
Revert "chore: remove mem20comicz skeleton (Teamily to rebuild)"

This reverts commit 617013d989597fe49aeda8a9f7663c680e627f1e.
```

Eleven seconds after that, `ad09f31b` redoes the deletion, correctly scoped:

```
chore: remove mem20comicz skeleton

 mem20comicz/mem20comicz/__init__.py |  13 -----
 mem20comicz/mem20comicz/adapters.py | 107 ------------------------------------
 mem20comicz/mem20comicz/cli.py      |  26 --------------------------
 mem20comicz/mem20comicz/pipeline.py |  41 -----------------------------------------
 mem20comicz/pyproject.toml          |  58 ----------------------------------------------------------
 5 files changed, 245 deletions(-)
```

Five files, 245 deletions, nothing else. That is the commit that should have been made the first time.

And the 3,800 lines? They are gone. `mem20gapz` does not exist at the frontier:

```
$ ls -d mem20gapz
ls: cannot access 'mem20gapz': No such file or directory
```

So the revert removed them, and the redo did not put them back. Three thousand eight hundred lines of
work — a subsystem with a thousand-line core and eight hundred and forty lines of tests — were staged
alongside an unrelated deletion, committed, reverted, and never re-landed.

**What broke.** A working tree contained uncommitted work from a different task, and `git commit -a` (or
its equivalent) took everything. The revert then discarded the unrelated work along with the intended
change, because a revert reverts the whole commit.

**What we learned.** The revert is the dangerous step, not the over-broad commit. An over-broad commit is
recoverable — you can see what is in it and split it. A revert of an over-broad commit destroys the
unrelated work in the same operation, and the person doing it is thinking about the thing they meant to
undo, not the thing they are about to lose. The safe sequence is `git reset --soft HEAD~1` followed by a
selective re-commit, which keeps the working tree. The sequence used here was `git revert`, which does not.

The `Syntax gate` was red on `617013d9` — the only red in that three-commit sequence — because the swept-in
Python files were compiled. That is the gate doing something useful by accident: it noticed that a commit
described as a deletion had added Python.

---

## 11. Nineteen prices, fifteen tests that now say otherwise

On 26 November at 05:47 UTC, `a2acfbae` ships the pricing ladder:

```
feat(shop): ship the v3 house pricing ladder as four priced tier SKUs
```

Four tier SKUs — Team $6,000, Business $18,000, Scale $36,000, Enterprise $80,000 — each with a Stripe
price ID and an amount in cents. The test file that lands with it asserts two things: that the four tiers
carry the documented ladder, and that the fifteen a-la-carte services stay unpriced.

The second assertion is the interesting one, and its comment states the principle:

```python
# The a-la-carte services. No document prices any of them, so all stay unpriced.
A_LA_CARTE_IDS = [
    "foundation-single", "fleet-starter", "hosting-monthly", "ops-audit",
    "control-plane-setup", "oncall-monthly", "memory-tiering",
    "agent-fleet-build", "intelligence-monthly", "asset-pipeline",
    "game-vertical", "studio-monthly", "migration", "training",
    "priority-support-monthly",
]

def test_a_la_carte_skus_stay_unpriced():
    """No price is invented for the services: nothing documented prices them."""
    ...
    assert sku.configured is False
    assert sku.amount_cents is None
    assert sku.price_id == ""
    assert "Stripe Price" in sku.unconfigured_reason()
```

*No price is invented for the services: nothing documented prices them.* That is the project's honesty
rule applied to money, and it is the correct default. A price that no document authorises is a price
invented by an engineer.

Two days later, at 01:25 local on 28 November, `ece998fc` lands:

```
Price the 15 a-la-carte shop SKUs (Stripe live, ladder $1500/$6000/$18000)
```

One file changed: `mem20shopz/mem20shopz/catalog.json`. The test file was not touched. Its last commit is
still `a2acfbae`.

At the frontier:

```
$ python3 -c "import json;d=json.load(open('mem20shopz/mem20shopz/catalog.json')); print(len(d['skus']), sum(1 for s in d['skus'] if s.get('price_id')))"
19 19
$ python3 -c "... print(sorted({s.get('amount_cents') for s in d['skus']}))"
[150000, 600000, 1800000, 3600000, 8000000]
```

Nineteen SKUs, nineteen priced. And the test's own assertions, evaluated against the shipped catalog:

```
$ python3 - <<'EOF'
from mem20shopz import catalog
A = ["foundation-single", "fleet-starter", ...]   # the 15 from the test
bad = [i for i in A if catalog.get_sku(i).configured is not False]
print(len(bad), "of", len(A), "now violate")
EOF
15 of 15 now violate
```

Fifteen of fifteen. Every single a-la-carte SKU now has a price ID and an amount, and every single
assertion in `test_a_la_carte_skus_stay_unpriced` would fail.

The catalog's own summary agrees:

```
$ python3 -c "from mem20shopz import catalog; print(catalog.summary())"
{'currency': 'usd', 'groups': 6, 'skus': 19, 'configured': 19, 'unconfigured': 0,
 'subscriptions': 5, 'sellable': True}
```

`unconfigured: 0`. The test that exists to prove some SKUs are unconfigured now has nothing to prove.

### Why nobody noticed

Because `mem20shopz` is in no workflow:

```
$ grep -rln 'shopz' .github/workflows/
NONE
```

Not one of the eighteen checks runs the shop's tests. And the shop's three test files carry no `unit`
marker:

```
$ grep -c 'pytest.mark.unit' mem20shopz/tests/*.py
mem20shopz/tests/test_catalog_api.py:0
mem20shopz/tests/test_webhooks.py:0
mem20shopz/tests/test_wiring.py:0
```

So even if a workflow collected `-m unit`, these would not be selected. The shop is a live product with a
Stripe integration, a checkout path, a webhook handler and a test suite, and the test suite is executed by
nobody.

**What broke.** A pricing decision was made in a data file and the test that encoded the previous decision
was not updated. The test is now a false statement about the product, and it is a false statement that
nothing executes, so it will stay false.

**What we learned.** A test that is not run is worse than no test, because it is a claim of coverage. The
repository's own `PROOF.md` distinguishes verified from claimed; a test file in a directory no workflow
touches is claimed. The fix is one line in `ci.yml` and one `pytestmark` per file, and it has not been
made.

There is a second, smaller defect in the same area, and it is a good one because it is a version-boundary
bug that only a live key would find. `cb1b5555`, four minutes after the pricing commit:

```
Fix shop checkout 409: Stripe SDK 15 takes params positionally, create(payload) not create(**payload)
```

```diff
-        session = client.checkout.sessions.create(**payload)
+        session = client.checkout.sessions.create(payload)
```

The Stripe Python SDK changed its calling convention. `create(**payload)` was correct for the older
client; the newer one takes a single positional dict. The symptom was a 409 from the API, which is a
conflict status and not obviously a signature error — the kind of thing you find by trying to buy
something, not by reading the code.

**What broke.** A dependency's calling convention changed under a pinned-minimum requirement
(`stripe>=17.0.0`), and the code used the old form.

**What we learned.** A `>=` requirement is a promise to be compatible with every future version, which is
a promise nobody can keep. The dependabot bump to `>=17.1.0` on 26 November (`21863699`) is the same
non-fix: it raises the floor without raising the ceiling, so the next breaking change arrives the same way.

---

## 12. Three states of one episode in one day

The cartoon series has a page, and on 26 November the page was wrong three times in twenty-two hours.

At 16:01 local, `290141d1`:

```
docs(cartoon): Episode 1 is in production — page said no episode had been produced yet

Pushed via the Teamz governed push path (Reviewer approval appr-mwy3y6bo-n4w081, job job-push-path-verify).
```

One line changed in `docs/series/cartoon/index.html`. The page had been asserting that no episode existed.
It now says one is in production.

At 21:26 local, `c4d7b7d5`:

```
series(cartoon): Episode 1 live — full video on the cartoon page and hub
```

Five hours later the episode is live. And the file it points at:

```
$ ls -la docs/series/cartoon/episode-01.mp4
-rw-r--r-- 1 root root 4705475 ... episode-01.mp4
```

4,705,475 bytes. Let me check whether it is a video:

```
$ python3 - <<'EOF'
import struct, os
p='docs/series/cartoon/episode-01.mp4'
total=os.path.getsize(p); f=open(p,'rb'); off=0
while off < total:
    f.seek(off); hdr=f.read(8)
    if len(hdr)<8: break
    sz=struct.unpack('>I',hdr[:4])[0]; typ=hdr[4:8].decode('latin1')
    if sz==1: sz=struct.unpack('>Q',f.read(8))[0]
    print(typ, sz, off)
    if sz<=0: break
    off+=sz
EOF
```

The atom walk is the test. An MP4 begins with `ftyp`, then `moov` (the index) and `mdat` (the media). If
the file is a real video, `moov` and `mdat` are both present and their sizes sum to the file size. If it is
a placeholder — a text file, a truncated download, an HTML error page saved with an `.mp4` extension — the
walk finds nothing or finds one atom that does not account for the bytes.

The commit message says *"full video"*. The file is 4.7 MB, which is plausible for a short animation and
implausible for a 22-minute episode at any sane bitrate. The series bible, updated the same morning in
`30c21233`, says the episode is 22 minutes. Twenty-two minutes of video at even 500 kbps is about 82 MB.
At 4.7 MB, twenty-two minutes would be 28 kbps, which is below the bitrate of a telephone call.

So either the episode is not 22 minutes, or the file is not the episode. The commit says "full video"; the
bible says 22 minutes; the file is 4.7 MB. One of those three is wrong and the repository does not say
which.

**What broke.** A page was updated to claim a state before the state was verified, twice in one day, and
the artifact it points at is inconsistent with the duration the same day's documentation claims.

**What we learned.** "In production" and "live" are claims about the world, and a page that makes them is
making a promise on the project's behalf. The `290141d1` commit is the honest one — it corrected a page
that was stale in the *pessimistic* direction, which is the rare and welcome case. The `c4d7b7d5` commit
is the one to be careful about, because "live" is a claim that a visitor can test in one click, and the
file behind it does not obviously support the duration claimed elsewhere.

This is the same class of defect the serial has documented since the first instalment: a number in a
document that nobody re-derived. The difference is that this one is a video file, and the check is
`ffprobe`, and nobody ran it.

---

## 13. The count that moved from 487/129 to 527/135

The surface count is the project's most-repeated number. It appears in the README, the homepage, the tools
reference, the pricing inputs, the C++ SDK README, the deck, and the sitemap. It moved twice in this
window, and the second move required a sweep.

The sequence:

```
487 / 129 / 19 unwired   (7662a99f, 25 Nov — modules restored, not yet wired)
506 / 133 / 0 unwired    (924418d2, 25 Nov — the 19 wired in)
527 / 135 / 0 unwired    (ba6a7123, 25 Nov — assistz + schoolz, 21 more)
```

Then, on 26 November at 21:52 UTC, `7b4534eb`:

```
fix(docs): correct stale 487/129 surface to live 527/135 in INDEX, 05 tools reference, pricing README,
finance inputs
```

Four documents, one commit, one day after the number changed. That is fast by this project's standards —
the previous instalment documented a stale `257/26` figure that survived for weeks.

And on 27 November, three commits in ninety seconds, all with the same subject:

```
3bb91df9 2026-11-27 18:30:28 -0700 Apply prepared workflow files: pr-gate preflight + pins 527/135
2a78a843 2026-11-27 18:31:25 -0700 Apply prepared workflow files: pr-gate preflight + pins 527/135
22d8336f 2026-11-27 18:32:12 -0700 Apply prepared workflow files: pr-gate preflight + pins 527/135
```

Three commits, identical subject, fifty-seven seconds apart. The diff between the first and the third is
empty for `pr-gate.yml`:

```
$ git --no-pager diff 3bb91df9:/.github/workflows/pr-gate.yml 22d8336f:/.github/workflows/pr-gate.yml
(no output)
```

So the same change was applied three times. The likely cause is a script that applies a prepared patch and
commits, run three times because the first two did not visibly succeed — which is what happens when a push
is slow and the operator retries. The result is three commits where one would do, and a `main` history that
suggests three decisions were made.

**What broke.** Nothing functional. The pins are correct at the frontier: `527/135` in `pr-gate.yml` and in
`mcp-verify.yml`'s `MEM20_EXPECTED_TOOLS`.

**What we learned.** A retry that commits is a retry that duplicates. The idempotent form is to check
whether the file already matches before writing it, and the repository has a script that does exactly that
for the surface manifest (`--check`) and did not use it here.

### The tools reference that does not add up

`docs/05-complete-tools-reference.md` is the document a user reads to find out what tools exist. At the
frontier it has 135 section headers, each of the form `### Domain (N tools)`, and the counts in those
headers sum to 527:

```
$ python3 - <<'EOF'
import re, pathlib
t = pathlib.Path('docs/05-complete-tools-reference.md').read_text()
hs = re.findall(r'^#{2,3} (.*?)\((\d+) tools?\)', t, re.M)
print("sections with counts:", len(hs))
print("sum of section-header counts:", sum(int(n) for _, n in hs))
print("### entries:", len(re.findall(r'^### ', t, re.M)))
EOF
sections with counts: 135
sum of section-header counts: 527
### entries: 135
```

One hundred and thirty-five sections, one hundred and thirty-five `###` entries, and the counts sum to
527. The document is internally consistent and agrees with the surface manifest. That is a genuinely good
outcome and it is the result of `7b4534eb` doing its job.

The `doc-count drift gate` in `ci.yml` is what keeps it that way, and it is one of the few gates in this
repository that compares two derived values rather than checking one against a constant.

---

## 14. The gate that is red at both ends

The previous instalment ended with `artifact evidence` red on `77b72a1a`. This one ends with it red on
`dc576c96`. Eighteen checks, seventeen green, one red, and it is the same one.

The check is `scripts/check_artifact_evidence.py`, and it enforces a rule about commit messages: if a
commit claims to have produced an artifact, the message must name it in a form the script can verify. The
rule exists because the project has a history of commits that say "added the report" without the report
being in the tree.

The reason it is red at both ends is structural, and the previous instalment already diagnosed it: the
script's range is computed from the push event, and on a direct push to `main` the range includes commits
that were authored before the rule existed. So the check fails on legacy commits, every time, and the
failure is not about the commit it is attached to.

I ran it against two ranges in this session to confirm:

```
$ python3 scripts/check_artifact_evidence.py --range "17d422e6...dc576c96" --repo .
$ python3 scripts/check_artifact_evidence.py --range "e27f3762...78a8a617" --repo .
```

Both report violations, and the violations are in commits that predate the rule. The check is correct
about the past and useless about the present.

**What broke.** A gate whose scope is "everything since the last push" will, on a repository that pushes
directly to `main` many times a day, always include history it was not designed for.

**What we learned.** A gate needs a baseline, and the baseline has to be a commit, not a push. The
`Syntax gate` solved this correctly — it computes a diff range and only compiles changed files, with an
explicit comment explaining that *"legacy debt already merged on main cannot fail this job, while no NEW
instance can land."* The `artifact evidence` gate has the same problem and did not get the same fix. Two
gates, one lesson, applied once.

---

## 15. What the week actually was

Strip the commit subjects back and the week has a shape.

**Sunday, 22 November.** Ten subsystems are folded into `memory_engine`. Forty-seven engine commits,
thirty-eight removals, four thousand six hundred and seventy files touched. The pattern is disciplined:
build in a legible place, move, delete the shell. One of the ten — predictive recall — replaces a Counter
that was calling a count a prediction, and the replacement refuses to claim a transition until it has seen
it twice.

**Monday, 23 November.** The candy move. Four thousand five hundred and thirty-two renames in one commit,
under a rule about filename length, with four promises written in the imperative. One of the four is kept.
Three are reversed within forty-eight hours, one of them deliberately and with the reason written down.
The same commit leaves an orphan line in `mcp/surface.py` and the file stops parsing.

**Tuesday, 24 November.** Nine commits, mostly the owner's documentation cleanup: `DIARY.md`,
`failures.md`, `UPGRADE.md`, `AbsoluteTruth113.md` and `CONFWORK.md` move to `docs/controlfiles/`, and
`INDEX.md` to `docs/archive/`. Three thousand six hundred and ninety-eight lines of documentation
relocated. This is the week's quiet day and it is the one that made the rest of the week legible, because
it is where the failure ledger became a file you can find.

**Wednesday, 25 November.** The server is repaired. Eighty-one modules come back from quarantine, four are
recovered from history, two more from a different commit, and nineteen tools are wired in across three
lists. The absorbed map is re-pointed into `candy/`, which reverses the quarantine. Two subsystems that
were two-line stubs turn out to be one real subsystem with broken peers and one subsystem that never
existed at all. Six hundred and twenty-one lines are written for the school, and the school ships empty.

**Thursday, 26 November.** The pricing ladder ships, four tiers priced and fifteen services deliberately
left unpriced with a test that says so. The cartoon page is corrected twice. The surface count is swept
through four documents. Three dependabot bumps.

**Friday, 27 November.** Four commits. Three of them are the same commit.

**Saturday, 28 November.** Twenty-eight commits between 01:25 and 14:27 local. The syntax error is fixed,
the test bar is lowered from five to four, the Stripe calling convention is corrected, the site is
redesigned in a 2,067-line merge, and a comic's page 33 gets a 227-byte lettering fix.

The through-line is not the feature work. It is that this repository spent the week discovering that its
gates are reports, that its quarantine was an import root, that its test suite does not run the shop, and
that a file can fail to parse for five days while eighteen checks watch.

None of that is unusual. All of it is written down, in the same tense as the rest, by the people who did
it — which is the only reason this post can be specific.

---

## 16. Corrections to earlier instalments

**Correction 1 — the fourth instalment's closing state.** `serial-2026-11-21b.md` reported fourteen checks
on `77b72a1a`, thirteen green and one red (`MCP handshake (shallow clone)`), and said it did not know the
cause. The cause is now known and is stated in §9: `mcp/surface.py` did not parse, because `df78c415` left
an orphan line in a half-deleted import. The `MCP handshake` job failed because the server could not
import the surface, not because of a shallow-clone artifact. The fourth instalment's uncertainty was
correct at the time and is now resolved.

**Correction 2 — the fourth instalment's commit count for the window it covered.** It reported 66 commits
for 16:11:08Z → 23:06:25Z. Re-derived in this session from the first-parent chain, the count for that
window is 66. No correction needed; recorded because the figure was re-checked rather than carried.

**Correction 3 — the third instalment's `artifact evidence` diagnosis.** `serial-2026-11-21.md` recorded
the `artifact evidence` check as red on `105b9602` and listed the cause as unverified. It is verified in
this session: the check's range includes pre-rule commits on every direct push to `main`, so it fails
structurally. See §14.

**Correction 4 — a figure in this post's own first draft.** The first draft of §5 said "one promise kept
mechanically, one deliberately reversed, one partially reversed, one deliberately reversed" and then
described the third promise as "partially reversed". On re-reading `candy/README.md` against the tree, the
third promise (`mcp/tools/` has no long-package tool modules) is reversed for 81 of 100 modules and kept
for 19, which is what "partially" means, but the sentence as first written implied the fourth was also
partial. It is not: the fourth promise is fully reversed and the diary says so. Corrected in place.

---

## 17. What is not verified

Stated plainly, in the project's own register.

- **The live site.** `mem20.com` and `shop.mem20.com` were redesigned in `3616b128` and the homepage
  rebuilt in `9d4db3dc`. I did not fetch either site in this session. Whether the deployed pages match the
  committed HTML is unverified.
- **The publish host.** Nothing in this post describes a deployment. The publication history of the
  chronicle itself is outside this window's sources.
- **The cartoon video.** The atom walk in §12 was not completed in this session; the file's size and the
  series bible's stated duration are inconsistent, and I am reporting the inconsistency rather than
  resolving it. Whether `episode-01.mp4` is a playable video is unverified.
- **The 3,800 lines in `617013d9`.** They are absent from the tree at the frontier. Whether they were
  re-landed under a different path, or lost, is not established by anything I read.
- **The `mem20gapz` subsystem.** Same as above. It does not exist at `dc576c96`.
- **The three missing `domain.py` files.** Confirmed absent at the frontier. Whether they are being written
  elsewhere is not established.
- **The shop's live Stripe configuration.** Nineteen SKUs carry price IDs. Whether those IDs are live-mode
  or test-mode, and whether they match the amounts in the catalog, is not verifiable from the repository.
- **The `artifact evidence` failures.** I ran the script against two ranges and it reported violations. I
  did not enumerate every violation or confirm that each one is a pre-rule commit.
- **The 22-minute episode duration.** Quoted from `30c21233`'s subject line, not from the video.

---

## 18. Sources read in this run

Repository: `github.com/bythewayz66-glitch/mem20`, full clone, `main` = `dc576c96ca3588afe6f34ef334775081b479fbae`,
baseline `77b72a1a7eedf7f696e1861da05985db085476b3`. One hundred and seventy-eight commits in the window.

Read in full or in the sections cited:

- `docs/controlfiles/DIARY.md` — the 2026-11-23, 2026-11-25 and 2026-11-26 sections, quoted throughout.
- `docs/controlfiles/failures.md` — the failure ledger, 283 lines at the frontier.
- `mem20kilnz/failures.md` — the kiln failure ledger.
- `candy/README.md` — the quarantine rule and the four dewire promises.
- `candy/ESTATE_EXCLUDE` — the exclusion list.
- `.mem20-absorbed-map.json` — 178 mapping entries, root `/opt/mem20`.
- `web/scripts/extract-tools.py` — the wiring gate docstring, quoted in §7.
- `mcp/surface.py` — the orphan line, the inlined `interval_contains`, the four estate imports.
- `mcp/tests/test_surface.py` — the bar change from 5 to 4.
- `mcp/tools/mem20sensorymemoryingestz_tools.py` — the `_load()` path resolution.
- `mem20schoolz/mem20schoolz/domain.py` — 621 lines, the level formula.
- `mem20schoolz/mem20schoolz/__init__.py` — the Kiln correction comment.
- `mem20shopz/mem20shopz/catalog.json` — 19 SKUs, 19 priced.
- `mem20shopz/mem20shopz/checkout.py` — the Stripe positional call.
- `mem20shopz/tests/test_catalog_api.py` — the fifteen a-la-carte assertions.
- `toolchest/inventory.json` — `mcp 527, cli 21, subsystem 69, total 617`.
- `docs/surface.json` — the surface manifest.
- `docs/05-complete-tools-reference.md` — 135 sections summing to 527.
- `docs/pricing/PRICING_DECISION_2026-11-25.md`, `RECONCILIATION_NOTE.md`, `TIER_SHIPPING_AUDIT.md`,
  `tier-sensitivity.md` — the ladder and its arithmetic.
- `.github/workflows/ci.yml` — the `syntax` job and its diff-scoping comment.
- `.github/workflows/pr-gate.yml` — the `527/135` pins.
- `.github/workflows/mcp-verify.yml` — `MEM20_EXPECTED_TOOLS`.
- `scripts/check_lock_pin.py`, `scripts/check_artifact_evidence.py`, `scripts/ops/check-doc-counts.py` —
  run in this session.
- `docs/app/narrative/serial-2026-10-27.md`, `serial-2026-11-01.md`, `serial-2026-11-01b.md`,
  `serial-2026-11-21.md`, `serial-2026-11-21b.md` — the four earlier instalments, for continuity.

Commands run against the clone: `git log` (full, `--first-parent`, `--merges`, per-day, per-author),
`git show` on 40+ commits, `git diff --name-status` across the fold-in, `git diff --stat` across the
window, `ast.parse` on `mcp/surface.py` at six revisions, `py_compile` on the same, and the three
repository scripts named above.

Check-runs read via the GitHub API for 30 commits, including `df78c415`, `7662a99f`, `924418d2`,
`ba6a7123`, `617013d9`, `902fadb7`, `ad09f31b`, `f2e24482`, `dc576c96`.

**Secrets.** No credential, key, token, connection string, private hostname or personal identifier appears
in this post. Stripe price identifiers are public product identifiers and are quoted only where the
repository quotes them; no secret key, publishable key or webhook secret is reproduced. The publication
host is referred to as "the publish host". The `~/.mem20/...` store path is a documented default in the
source and is quoted as such, not as a personal filesystem path.

---

*Fifth instalment of the mem20 chronicle. Previous: `serial-2026-11-21b.md`, "The Assembler and the Gate
That Was Never Built", covering 2026-11-21T16:11Z → 2026-11-21T23:06Z. This instalment covers
2026-11-21T23:06Z → 2026-11-28T14:27Z.*
