## 4. Forty-two failures that were one failure

`e14c301b` is the first engineering commit after the diary backfill, and its subject is a repair:
*"Widen top-level re-exports; install absorbed finder in ecosystem bootstraps"*. The failure ledger records
what it fixed, and the entry is worth quoting in full because it is a model of the register this chronicle
is trying to hold:

> 2026-11-29: 42 pre-existing failures in 6 sub-package suites (rewardforgez top-level + contextcompression
> forge suites x2 absorbed copies each, mem20simz top-level, counterfactual sim suite). Two root causes:
> (1) tests import names from top-level domain/ecosystem modules where they were never re-exported —
> mem20simz.domain lacked branch/replay/counterfactual_report, mem20rewardforgez.domain lacked
> extractive_summary/key_terms/forge_context/compression_report (selfz copy also lacked
> compress/compression_ratio), mem20rewardforgez.ecosystem lacked the forge's six peer functions,
> mem20simz.ecosystem lacked the sim's five; (2) every ecosystem _bootstrap() added sys.path entries for
> top-level peer project dirs that no longer exist (peers live in candy/absorbed), so all peer calls
> returned ok=False.

Two root causes, forty-two failures. That ratio is the whole point of the entry. Forty-two red tests look
like forty-two problems and they were two: a re-export that was never widened, and a bootstrap that pointed
at directories the quarantine had moved. The second cause is a direct consequence of the event the fifth
instalment was named for — the four-thousand-file move into `candy/absorbed/` — and it took eight days to
surface as a test failure, because the tests that exercise peer calls are in suites nobody runs on every
push.

The fix, per the same entry:

> NEXT ACTION: done — widened the top-level __all__ re-exports to the real implementations in both absorbed
> copies, and each of the six ecosystem _bootstrap() functions now installs the estate absorbed finder
> first (mem20_absorbed.py pattern). 6 suites 42 failed / 21 passed -> 63 passed, 0 failed; mcp/tests 137
> passed, memory_engine 225 passed / 1 skipped, surface_manifest --check OK 546/138 (unchanged). Commit
> e14c301, deployed to jnet1 and verified live.

Forty-two failed and twenty-one passed became sixty-three passed and zero failed. The surface did not move
— 546/138 before and after — which is the correct outcome for a change that only widens what a module
exports.

Then the same day, `1e895cf6` did it again for the other five sims, and the entry for that one is where the
interesting detail lives:

> 2026-11-29: the 5 other mem20simz sim suites (businessmodel, ethicalincentive, gamebalance,
> outcomesimulationlab, productledgrowth) fail under --import-mode=importlib (44 failed / 24 passed across
> the 7 sim test files) because their tests import mem20simz.domain and expect it to expose each sim's own
> API ... same missing-re-export family as the 42, pre-existing.

*"Same missing-re-export family as the 42."* The first fix was scoped to the suites that were failing, and
the second fix was needed because the same defect existed in five more suites that were not in the first
set. That is the same shape as the assembler problem in §2: the fix was applied to the instances in front of
the person and not to the family. The difference is that here somebody noticed within four hours and did the
second pass, and the entry says so.

The commit body for `1e895cf6` is unusually good on the question of what was *not* done:

> Pre-existing drift left alone: surface_manifest --check reports web/src/data/tools.json stale — the only
> difference is memory_recall_hybrid gaining instructions_only + chronological, the BEAM Fix A/B schema
> change; counts identical, no tools added/removed. That regeneration belongs to the BEAM coordinator, not
> this change.

That is a correct scoping decision and it was overruled eleven minutes later. The diary entry for 00:42 UTC
records it:

> Jesse overruled the "belongs to the BEAM coordinator" deferral from the widen entry above and told me to
> fix the stale catalog myself. Ran `scripts/surface_manifest.py --write` ... Only web/src/data/tools.json
> changed ... exactly one entry changed, memory_recall_hybrid, gaining instructions_only + chronological
> (the BEAM Fix A/B schema); 546 tools, none added or removed.

And then it happened again. `fb03e760`, subject *"Regenerate web/src/data/tools.json (own_mentions schema)"*,
and the diary entry for 04:28 UTC:

> Jesse approved regenerating the stale catalog after the BEAM v3 report flagged it as an open decision.
> The live surface had gained one parameter since the 00:42 UTC regen: memory_recall_hybrid gained
> own_mentions ... Ran the venv python running `scripts/surface_manifest.py --write` —
> plain system python3 cannot run it (no MCP SDK in the system interpreter, so tools/list exits 1 with no
> response; the venv python is the fix).

Two deferrals, two overrules, in four hours, for the same generated file. The deferral was reasonable both
times — the change belonged to a different workstream — and it was wrong both times, because the file is a
build output that the site reads and a stale one is a site that lies about its own surface. The lesson is
not "never defer". The lesson is that a generated file with no owner will be deferred by everyone who
touches it, and the person who has to overrule the deferral twice in one night is the person who should
have been named the owner.

> **What broke.** Forty-two test failures across six suites, then forty-four more across five more suites,
> all from two causes: names that were never re-exported from the top-level `domain`/`ecosystem` modules,
> and `_bootstrap()` functions that added `sys.path` entries for peer directories the quarantine had moved
> into `candy/absorbed/`. Separately, `web/src/data/tools.json` went stale twice in one night because no
> one owned it.
>
> **What we learned.** The failure ledger's own phrasing is the lesson: *"same missing-re-export family as
> the 42"*. When a fix is described as belonging to a family, the family should be enumerated before the
> fix is called done, or the next suite will find the same defect. And a generated file needs a named
> owner, because "belongs to another workstream" is a true statement that produces a stale artefact every
> time.

---

