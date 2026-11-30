## 5. The manual that is longer than the thing it documents

`99655679` adds `docs/EMPLOYEE-MANUAL.md`, and `f1e1fcec` merges it as PR #483. The file at the frontier is
3,865 lines and 33,922 words:

```
$ wc -l -w docs/EMPLOYEE-MANUAL.md
  3865  33922 docs/EMPLOYEE-MANUAL.md
```

Thirty-three thousand nine hundred and twenty-two words. For scale: the previous instalment of this serial
was 15,029 words, and the fifth was 13,597. The employee manual is more than twice the length of the longest
chronicle instalment, and it is a document whose stated purpose is to stop new arrivals from skimming.

Its opening explains why it exists, and the explanation is an indictment of the previous onboarding method:

> This manual exists because new arrivals were told "go read the code, go read the READMEs" — and every one
> of them skimmed, summarized, and got it partly wrong. So this manual is not a summary. Every claim in it
> was checked against live code, the live MCP surface, or git history, and each section carries a
> verification log naming the exact source for each claim. If a claim is marked **UNVERIFIED**, the code
> does not establish it — do not act on it as fact. If a rule has no enforced penalty, the manual says so
> instead of inventing one.

Three commitments in one paragraph, and each of them is a rule this chronicle has been trying to follow for
seven instalments: check every claim against a source, mark what is not established, and do not invent a
penalty to make a rule sound enforceable. The manual is doing the same work as the serial, for a different
audience, and it arrived at the same method independently.

The manual's most consequential paragraph is the one that settles what "exists" means:

> **Jesse's ruling, Nov 29, 2026: the 555-name list in the workspace scan file (not in the repo) is
> the source of truth for whether a Z-Corps exists. A subsystem exists if and only if its name is on that
> list.** No SITEMAP.md, README, or other document is used as existence proof anywhere in this manual.

That is a ruling about evidence, and it is the right shape: one list, named, dated, attributed, and used as
the sole criterion. It also has two scope notes attached, both of which are the kind of caveat that makes a
rule usable rather than brittle — names containing `__` are composite entries and never listed as corps, and
the list is a `mem20*z*` scan so it does not govern `toolchest`, `gateway`, `braid`, `cog`, `memory_engine`
or `mem20core`, whose existence rests on the live surface and the disk.

The manual also does something no other document in this repository does: it states the bar for "done" as
three legs, and it names the incident that produced the bar.

> A fix is **not done** when the code looks right on your machine. It is done only when all three of these
> have happened:
>
> 1. **Pushed to GitHub.** ... A commit that exists only on your local checkout is unpublished work, not a
>    fix.
> 2. **Deployed to jnet1.** ... A pushed commit that was never deployed has changed nothing for anyone
>    using the live system.
> 3. **Verified live through the real path.** ... not a re-read of your own diff.
>
> This bar was set on November 28, 2026, after Playto reported fixes as working while they were only coded
> locally — not pushed, not deployed, not verified live.

And then, immediately, the sourcing caveat:

> (Note on sourcing: the November 28 incident is recorded in the coordinator's brief and corroborated by
> the curated memory record, which describes "Playto's Nov 28 failure — reporting fixes as
> working while only coded locally"; I did not find a matching record in the repo files I read, so treat it
> as briefed + memory-corroborated history, not as something verified against a repo file. The three-part
> bar itself *is* verified: push is in AGENTS.md and CANONICAL.md, deploy-and-verify-live is the pattern
> recorded in DIARY.md and `docs/controlfiles/failures.md`.)

That parenthetical is the single best paragraph in the window. It states a claim, states what corroborates
it, states what does not, and tells the reader which register to hold it in. It is the exact behaviour
`PROOF.md` asks for, applied to the manual's own history rather than to the code. A document that is willing
to mark its own founding anecdote as *"briefed + memory-corroborated, not repo-verified"* has earned the
right to be believed about the rest.

The manual also catches a live contradiction that nobody else had written down:

> One discrepancy you should know about rather than trip over: README says the license is Apache-2.0;
> CANONICAL.md says MIT. Both files are in the repo root and disagree. Do not assert either one as settled
> until someone resolves it — cite the file you are quoting if it matters.

I checked this, because it is checkable:

```
$ head -3 LICENSE
Apache License
Version 2.0, January 2004
http://www.apache.org/licenses/
$ grep -n -i "license" README.md | head -3
13:- **License:** Apache-2.0
303:Apache License 2.0 — see `LICENSE`.
$ grep -n -i "license" CANONICAL.md | head -3
6:**License:** MIT
20:| License | MIT |
```

So the `LICENSE` file is Apache 2.0, the README says Apache-2.0 twice, and `CANONICAL.md` says MIT twice.
Two of three agree and the odd one out is the file whose name claims to be canonical. The manual's
instruction — do not assert either as settled, cite the file you are quoting — is the correct handling of an
unresolved contradiction, and it is also a small embarrassment: the canonical document is the one that is
wrong, and it has been wrong for long enough that a 33,922-word manual was written around it rather than
fixing it.

> **What broke.** Nothing in the manual. It is the largest and most carefully sourced document in the
> window, and it is the only one that marks its own claims as verified or not.
>
> **What we learned.** The manual's own method is the lesson, and it is stated in its second paragraph:
> *"If a claim is marked UNVERIFIED, the code does not establish it — do not act on it as fact."* The
> repository has had this rule in `PROOF.md` for months and has applied it to test results. The manual
> applies it to prose, which is harder, and it works. The one thing it did not do is fix the contradiction
> it found: `CANONICAL.md` still says MIT at the frontier, and the `LICENSE` file still says Apache 2.0.

---

