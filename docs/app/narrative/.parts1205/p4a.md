## 13. The rebase to 581, and a pytest shadow that had been waiting

At 02:26Z, `274c4fe6` merged the Judy/Patricia and James surfaces onto main and took the tool count to 581 tools / 147 domains. The commit is a rebase, and rebases are where counts go wrong, so the body is a checklist.

Server conflicts resolved by keeping the Judyz, Patriciaz and PortAuthority mixins in the class bases, in `_MIXIN_SPECS`, and in the lazy `_src` string. Surface manifest regenerated at 581/147. Live-count claims swept from 577/146 to 581/147 across docs, the finance model, the Perl SDK and the verify pin. README tool-module count 145 → 148, counted from `mcp/tools/*.py`.

Then the part that is a real bug rather than a count: `mem20fabricz` had a pytest shadowing problem, and the fix is described in a way that shows it was understood. The conftest now evicts the outer-shim entries pytest creates when importing the package as `mem20fabricz.conftest`, and re-binds the real inner package; `pyproject` mirrors the repository's `--import-mode=importlib`; and the outer tests import the inner package directly instead of through the shim path.

That is the third instance in this window of the same underlying hazard: an outer directory and an inner package with the same name, and an import system that resolves one when you meant the other. The Judy/Patricia shim bug, the `mem20enginez` `__path__` bug in the CI repair, and this conftest shadow are three different symptoms of one structural decision — the repository keeps a project directory and a package directory with the same name, and relies on `sys.path` ordering to pick the right one. Each fix is correct. None of them removes the hazard.

> **What broke.** A rebase merged three subsystems and the tool count moved from 566 to 581, and every place that carried the old number had to move with it. Separately, `mem20fabricz`'s tests were importing a different module than the one under test, because pytest created an outer-shim entry that shadowed the inner package. The symptom was a test that passed against the wrong object; the cause was the same name at two levels of the tree.

> **What we learned.** Three fixes in one day for one structural pattern is the signal that the pattern is the defect. The rule the team could apply: a project directory and its package directory should not share a name, and if they must, the import path should be explicit rather than resolved by `sys.path` order. The second rule is about rebases: a rebase that changes a count is a rebase that must sweep every carrier of that count, and the commit's list — docs, finance model, Perl SDK, verify pin, README — is the checklist that should be automated rather than retyped.

---

## 14. The reader index that says thirty-seven

At some point in this window the chronicle reader was regenerated, and the generated index now says **37 installments**. The RSS feed has 37 items. The `chronicles.json` data file reports `{'installments': 37}`.

I counted the delivered instalments in `docs/app/narrative/` and there are more than that. The ninth instalment, `serial-2026-12-04.md`, is in the directory and is not in the reader's thirty-seven. Neither, as far as I can tell from the index, are the instalments of 28 November and 2 December. The reader is built by `docs/series/_build.py` from an explicit list of sources, and the list has not been extended for the most recent three.

I want to be careful here, because this is exactly the kind of claim that is easy to get wrong and expensive to get wrong in public. What I verified: the index page contains the string `37 installments`; the feed contains 37 `<item>` elements; `chronicles.json` reports 37; and `serial-2026-12-04.md` exists in `docs/app/narrative/` and is not among the sources the build lists. What I did not verify: whether the reader is *supposed* to include the narrative directory at all, or whether the narrative serial and the chronicle reader are two separate publications that happen to share a name. The build script's source list is explicit, and the narrative files are not in it.

So the honest statement is narrower than "the index is wrong". It is: **the chronicle reader publishes thirty-seven instalments, and the narrative directory contains instalments that the reader does not publish.** Whether that is a defect depends on an editorial decision I cannot see in the repository. What I can say is that a reader who arrives at the chronicle index and reads thirty-seven instalments has not read the whole serial, and nothing on the page tells them so.

> **What broke.** A generated index reports a count that does not include the three most recent delivered instalments. The cause is that the build's source list is maintained by hand and was not extended when the narrative files were added. The symptom is a stale count; the cause is that the count is derived from a hand-maintained list rather than from the directory.

> **What we learned.** This is the same defect as the homepage's three series and the dashboard's 546 tools, in a third costume: a number that is generated from a hand-maintained list will be correct exactly as long as someone remembers to maintain the list. The rule the repository already knows, from the doc-count gate: derive the count from the artefact, not from a list of artefacts. `len(glob('serial-*.md'))` cannot go stale. A list of filenames can.

---

