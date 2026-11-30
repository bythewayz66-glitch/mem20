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

