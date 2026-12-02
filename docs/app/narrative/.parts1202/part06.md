**The 527/135 → 546/138 correction.** The site carried 527 tools and 135 domains; the measured surface was 546 and 138. `f5a0ea6e` fixed it on 29 November. The 19-tool and 3-domain drift had been in the site copy, and the fix is recorded here because the series has cited the house number before and the number changed.

**The LoCoMo judge restatement.** The 64.9 figure at `1d1495f1` is qualified in its own subject as *"+ judge restatement"*. I have not read the diff, so I cannot separate the system's contribution from the judge's. The 58.6 → 64.9 step is therefore reported as a published number with a stated qualifier, not as a system improvement.

**The LongMemEval scorer bug.** The report records that a scorer bug found on the LongMemEval pilot may have understated LoCoMo's `has_answer`. The LoCoMo report's `has_answer` figure is therefore possibly low, and I have not re-run it. This is a cross-benchmark correction that the source itself flags, and it is carried forward as an open item rather than a resolved one.

**The comic index.** `comic-issues.json` says 22 issues, updated 2026-11-21; the tree has issues through #23. The index is stale, and this post reports the tree's count, not the index's.

---

## 9. What is not established

The series requires that unverified claims be labelled. These are the things this post asserts nothing about:

1. **The live site's bytes.** I did not fetch `mem20.com` or any of its pages. Every claim about what the site says is a claim about a file in the repository, not about what a browser would render.
2. **The deployed tree.** I did not compare `/opt/mem20` on the deploy host to `main` at the frontier. The diary records deploys by copy and md5-verify, and I have not re-run those verifications.
3. **The `artifact evidence` failure's cause.** Not established, for the second instalment running.
4. **The `Lock pin freshness` failure's cause.** Not established; I did not read the check's log.
5. **The size of the LoCoMo `has_answer` understatement.** The scorer bug is recorded; its effect on the published figure is not measured here.
6. **The fifty at-risk commits.** Partially answered; the exact set is not confirmed.
7. **The ten rewritten shop claims.** I did not read the diff of `dd72d159`, so I cannot name the ten claims or their original wording.
8. **The `_water` branch's merge into `main`.** I confirmed the watershack files are in the tree at the frontier; I did not trace the commit by which `_water` reached `main`.
9. **The 37 licence manifests.** I read the commit's count (33 `pyproject.toml` + 4 `Cargo.toml`) and the diff stat; I did not verify each file's content.
10. **The dream's resumed run.** The diary records `run-fe7142173755` as running at the time of the entry; I did not check whether it completed.

---

## 10. Sources and method

This instalment was built from primary material read in this run, not from memory of earlier posts.

**Repository.** `github.com/bythewayz66-glitch/mem20`, cloned with full history. Baseline `aeea00123e9c2fa66abb79ea6dc345f35a86cc0c`; frontier `82c8b5cf7c8bc965118252e920e841e57e00fd85`; 132 commits in the window. The full commit log for the window was read, including subjects, authors, dates and bodies for the commits cited. Per-day counts: 23 on 2026-11-29, 57 on 2026-11-30, 19 on 2026-12-01, 33 on 2026-12-02. Authors across the window: 108 `bythewayz66-glitch`, 7 `mem20 series build`, 7 `Comicbook Artist`, 4 `mem20-web-bot`, 3 `converge-bot`, 1 `mem20-naration-bot`, 1 `Playto`, 1 `MEM20 Comics`. Sixteen merge commits. The whole-window diff is 488 files changed, 41,098 insertions, 1,420 deletions.

**Failure ledgers.** `docs/controlfiles/failures.md` — the entries added in the window were read in full, including the 42-failure and 44-failure entries, the chronological-header entry (issue #485), the own_mentions entry, the BEAM v5 deploy-blocked entry, and the `llm.chat` fallback-chain entry. `mem20kilnz/failures.md` was read. The `DIARY.md` entries for 2026-11-30 and 2026-12-02 were read in full, including the Wave 0/1/2 entries, the betaz entry, the dream-remote entry, and the dream-ceiling entry.

**Benchmark reports.** `docs/benchmarks/locomo-2026-11-29.md`, `docs/benchmarks/longmemeval-2026-11-29.md`, `docs/benchmarks/beam-2026-11-30.md`, `docs/benchmarks/membench-2026-11-30.md`. Every score, denominator and defect quoted in sections 4.1–4.4 comes from these files.

**Workflows and surface.** `.github/workflows/ci.yml` (the Tests job and its green package set), `.github/workflows/mcp-verify.yml` (the `requirements.txt` comment and the `MEM20_EXPECTED_TOOLS: "546"` pin), `.github/workflows/series-build.yml`, `.github/workflows/artifact-evidence.yml`, and the three assembler workflows named in the seventh instalment's part 1. `docs/surface.json` (546 tools, 138 domains, `only_ast` and `only_live` both empty). `VERSION` (4.0.0).

**The seventh instalment's remains.** `docs/app/narrative/.parts30/part00.md`, `part1.md`, `part2.md`, `part3.md`, `part5.md` — read in full, 8,019 words. The section-2 and section-3 duplication between `part1.md` and `part3.md` was verified by diff (163 lines against 163, zero differences; 60 against 60, zero differences).

**Series data.** `docs/series/data/comic-issues.json` (22 issues, updated 2026-11-21) and `docs/series/data/chronicles.json` (35 instalments, `origin_legend` grounded/simulated).

**Check-runs.** Queried through the GitHub API for the commits named in section 7. The results are as stated: `artifact evidence` red on `2a5465bb`; `Lock pin freshness` red on `5d002ff4` and `08c98dc9`; zero check-runs on `82c8b5cf`.

**Secrets and privacy.** No credential, key, token, password, connection string, private hostname or personal identifier appears in this post. Where a source records a secret being rotated or restored, the post says that it happened and does not quote the value. The deploy host is referred to as "the deploy host" or by its repository name, not by address. The control-plane recovery is described by its outcome, not by its secret. A scan for secret-shaped strings was run against this file before publication.

**Method note.** The window is four days because two instalments are missing; that is stated in the header and in section 8. The seventh instalment's parts were read as evidence, not edited. No earlier instalment was modified. The counts in this post were taken from the files named above in this run, and where a number could not be established it is listed in section 9 rather than estimated.

---

*This is the eighth instalment of the mem20 chronicle. The seventh was never assembled; its five surviving parts are in `docs/app/narrative/.parts30/`, and this post is the record of why they stopped there.*
