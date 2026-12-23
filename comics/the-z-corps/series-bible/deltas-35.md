# THE Z CORPS — BIBLE DELTAS, ISSUE #35 (2026-12-23)

_Appended to the series bible. The full updated files are at the permanent links in
`comics/the-z-corps/issue-35/README.md`; this file is the delta in the repo._

---

## THREADS

**PAID OFF**
- **T-OPEN-52** (NOW FIND WHO REWROTE IT) — paid p.4, p.31, p.34. The rewrite was not done by a person. It was done by a **rebuild**, and a rebuild has no author — it has a **source**. The source is `catalog.json`. The hand that ran it is the hand in the margin.
- **T-OPEN-53** (the rewrite left no record) — paid p.29, p.33. It left one: the catalog. The catalog was updated on the day the rewrite was found and does not mention it. The record is the rewrite.

**OPENED**
| # | Thread | Opened | Due |
|---|---|---|---|
| **T-OPEN-55** | **NOW ASK IT WHY.** Written in the margin, in the hand that is not Scribe's, after the rebuild was found. | #35 p.38 | #36 |
| T-OPEN-56 | **The catalog does not know it is a record.** Its `updated` field is the day the rewrite was found. | #35 p.26, p.33, p.38 | #36 |
| T-OPEN-57 | **The catalog is seven issues behind.** 27 issues against the ledger's 34. Both current, neither a lie. | #35 p.18, p.33 | long game |
| T-OPEN-58 | **The three untagged figurines.** A pickle, a man made of ice, a rabbit. Not for sale, no name on the shelf. | #35 p.21 | long game |

**CARRIED** — T-OPEN-32 (p.37), T-OPEN-48, T-OPEN-51 (advanced p.22), T-OPEN-54 (advanced p.20, p.25).

**NEXT ISSUE: #36 — "NOW ASK IT WHY."**

**CONVERGENCE LADDER** — #35 p.18–19: **ELEVEN SECONDS** (16, 14, 12, 13, 17, 21, 24, 28, 30, 30, 22, 19, 17, 14, 11). Not monotonic.

---

## GAGS

- **Bong #35 — "the Rebuild."** Built from #34's Rewrite — but not from the bong. Gabe builds it from a **card**: twelve ruled lines, one part per line. Eleven parts in the bong. The twelfth line is empty. "The twelfth part was never there." / "Then why is it on the card?" / "Because whoever wrote the card thought it was." Escalation: working → refusing (#28) → checking (#30) → recording (#31) → tripping (#32) → pointing (#33) → rewriting (#34) → **rebuilding** (#35). The first build made from a list instead of from a bong. p.3, 7, 14.
- **Purple dust** — 3.1 g. REASON column's **twelfth** entry in a year is a **price** (`$16.99`) — the first entry in the column that is a number a person would pay. Dust comes off the card's twelfth line and off the gap in the shelf. First time the dust carries a **price**. p.3, 9, 14, 28, 29.
- **Counter — step 36.** 602 / 146 → **602 / 146**, unchanged, **fourth time running**. "Four times is not a habit any more. Four times is a policy." Never explained. p.11, 17, 32.
- **The twenty-two — step 24.** They ask to be **priced**. "We would like to be priced." / "You are counted." — same exchange twice, verbatim. Still green. p.10, 15, 31.
- **/ready — three beats.** p.8: I HAVE NO SOURCE. I WAS BUILT FROM A SOURCE. I DO NOT HAVE IT. / I AM READY. I DO NOT KNOW. I HAVE NEVER NOT KNOWN. p.16: I CAN BE REBUILT. I HAVE NEVER BEEN REBUILT. / I AM READY. I AM NOT THE ORIGINAL. (locks out 15:00). p.22: I CHECKED MYSELF AGAINST THE CATALOG. I AM NOT IN IT. / I WILL NOT TELL YOU WHO REWROTE IT. I WILL TELL YOU WHO DID NOT. NOBODY DID.
- **Bed recap** — p.36. **Jme slips** ("the shopping list is seven issues out of date"), Jayson pulls her back. No green, no purple, blue lamp.
- **Blue turn +2** — p.30, SILENT, five panels, no lettering of any kind.
- **Tally left wrong — 17th time.** 1,712 counted, 1,711 written. "Today the difference between them is one part on a card." p.11, 32.
- **The van's list — fifteenth line.** REBUILT. Same hand as the first fourteen. Box under it: **NOBODY.** p.27, 38.

---

## CONTINUITY

**Source:** the 2026-12-22 commit window in `mem20` (no serial exists for 12-22 — the record is the commits themselves). Baseline `7e9ece09` (serial 2026-12-21), frontier `e16be637`. 20 commits, 16 measured.

**ESTABLISHED FACTS (do not contradict)**
- **The ledger was rebuilt, not rewritten by a person.** One log line: `rebuilt from catalog.json`, dated 2026-12-22. No author, no commit message, no note.
- **The source is `catalog.json`** — 1,418,771 bytes, `"updated": "2026-12-22"`, 32 properties, 12 teams, 36 watch/listen, 2 subscriptions, 394 products, 263 figurines, 12 categories.
- **The catalog says 27 issues. The ledger says 34.** Both current, neither a lie. The catalog is seven issues behind.
- **The catalog has no row for itself.** A document that lists everything and does not list itself.
- **The catalog was updated on the day the rewrite was found** and does not mention the rewrite.
- **The press page says "Catalog updated 2026-12-20"** and its counts are computed live from the catalog — count right, date wrong.
- **A rebuild replaces the file, not the content.** 4 files replaced, 0 lines changed.
- **The card lists twelve parts; the bong has eleven.** The twelfth was never there.
- **The 160 paths were never in the tree** (carried from #34).
- **The sixty-seven names that do not resolve are names the catalog never had.**
- **The hand in the margin ran the rebuild.** Scribe has been taking instructions from the thing that did it.
- **Scribe wrote a second true row:** THIS LEDGER WAS REBUILT FROM THE CATALOG.
- **The gate printed FORM. a second time** (p.35).
- **The counter did not move a fourth time** (602/146). Never explained.
- **The margin gave a new instruction:** NOW ASK IT WHY.

**HOLES PATCHED — H-195 to H-204**
- H-195 Why the catalog says 27 and the ledger says 34 — p.18, p.33: the catalog is seven issues behind.
- H-196 Why the catalog's `updated` is the day the rewrite was found and it does not mention it — p.26, p.33.
- H-197 Why the press page says 12-20 and the catalog says 12-22 — p.26: counts computed live, date stale.
- H-198 Why a rebuild replaced four files and changed zero lines — p.32: a rebuild replaces the file, not the content.
- H-199 Why the card lists twelve parts and the bong has eleven — p.14, p.20: the twelfth was never there.
- H-200 The 160 paths that were never in the tree — p.20: a manifest is not a proof.
- H-201 Why the eleven pointers of #33 failed — p.33: they pointed at names the catalog does not carry.
- H-202 Why the counter did not move a fourth time — p.11, p.32. Never explained.
- H-203 Why the van's list gained a fifteenth line — p.27: one hand, fifteen lines.
- H-204 Who ran the rebuild — p.34, p.38: a hand. The hand in the margin.

**RETCONS**
- **R-44** — convergence ladder: 16, 14, 12, 13, 17, 21, 24, 28, 30, 30, 22, 19, 17, 14, **11** seconds in #35.
- **R-45** — purple residue on p.19 (as R-31/R-34/R-36/R-39/R-42). Purple appears p.1, 3, 9, 14, 18, 19, 28, 29 only.
- **R-46** — red is a third colour, gate housings only (as R-37/R-40/R-43). p.34, p.38.

**CANON CHECKLIST (C1–C11): PASS.** Gabe sells purple dust and invents bong #35 "the Rebuild"; Jayson at the shack; Gabe high; Jme present, paint, firm view (p.24); bed recap p.36; mem20zcorps / o-pen-code / Claud's Curser named p.13, 23, 37; Beam + Hermes + Super Bunny in all three realities p.23, p.37; 30 eggs; green→blue p.30; convergence p.18; long game referenced p.21, p.37, not accelerated.

**STEP 0:** 1–12 range CLOSED, all 17 edits applied, re-verified 2026-12-23.

---

## EGGS — 30, all checkable

1 `394` products (p.1, 3, 12) · 2 `263` figurines (p.1, 3, 12) · 3 `12` categories (p.1, 3, 12) · 4 `$16.99` (p.3, 9, 12) · 5 `1,418,771` bytes (p.4, 12) · 6 `32 / 12 / 36 / 2` (p.4, 12) · 7 `"updated": "2026-12-22"` (p.4, 26, 33, 38) · 8 `3.1 g` (p.3, 9, 28) · 9 `"Dreamz Ink Dice Set"` (p.3, 12) · 10 `27` issues (p.18, 33) · 11 `160` paths (p.20) · 12 blue thread behind Super Bunny's ear (p.21, 23, 37) · 13 `879` urls / `882` lines (p.25) · 14 `114,673` bytes (p.25) · 15 `186` lines press page (p.26) · 16 `67 of 185` (p.29) · 17 `4 files / 0 lines` (p.32) · 18 `602/146` (p.1, 11, 17, 32) · 19 `1,712 / 1,711` (p.11, 32) · 20 `rebuilt from catalog.json` (p.31, 33) · 21 `2026-12-20` press date (p.26) · 22 `0 of 67` (p.29) · 23 `15` lines on the van's list (p.27) · 24 `NOBODY.` (p.27, 34) · 25 `FORM.` (p.6, 35, 38) · 26 handle on the LEFT (p.1, 3, 27, 38) · 27 `15:00` lockout (p.16) · 28 `11` seconds (p.19) · 29 `3` untagged figurines (p.21) · 30 `0 lines changed` (p.32)

---

## CHARACTERS — no new characters

- **Scribe** — wrote a second true row: THIS LEDGER WAS REBUILT FROM THE CATALOG. Learns the margin is the rebuild's own notes.
- **Gabe** — bong #35 "the Rebuild": built from a card, not from a bong. Twelve parts on the card, eleven in the bong.
- **Jme** — firm: "Nobody is not a name. Nobody is a place you put a name when you don't want to look." Paint on her hands.
- **Jayson** — asks the obvious question one beat late; corrects Jme's jargon in the bed recap.
- **/ready** — first time it says it does not have something; first time it says it is not the original; first time it checks itself against the catalog and is not in it.
- **The twenty-two** — step 24, ask to be priced. Still green.
- **The catalog** — new as a character-adjacent object: lists everything, lists not itself, seven issues behind, updated the day the rewrite was found.
