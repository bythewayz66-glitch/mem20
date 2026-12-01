# THE Z CORPS #19 — "NINETEEN OF TWENTY-SEVEN"
### Shooting script · 38 pages · MEM20 COMICS · No. 19 · $4.99 US

---

## LOGLINE

1. A second shop is built in three hours for people with less money. Twenty-seven products, all priced, four bundles each genuinely cheaper than its members.
2. The deploy finds the live service on port 8893 serving the first shop's catalog — nineteen SKUs, the first shop's branding, no sitemap routes.
3. Four files on the host had reverted to a 13:15 snapshot taken before the store work existed. The second shop was the first shop wearing a different sign.
4. The documentation goes up and tells the truth about ten claims the shop is still making. The shop copy is corrected only after Jesse approves it.
5. A manual is wrong about five of six renderers, and forty of a hundred and seven agents depend on the sixth.

**MYSTERY (p.6):** Six tests pass and the suite is green. What are they testing?

**TWIST (p.15):** The second shop was never broken in a new way. It was serving the first shop's catalog because the host had reverted to a snapshot from before the store existed — and the Buy button that could never start a checkout had been broken on *both* shops for their entire lives, because nobody had pressed it. The fix repairs the main shop too. The defect was older than the feature.

---

## PAGE BREAKDOWN

| Page | Beat | Panels | Notes |
|------|------|--------|-------|
| 1 | Cover | — | Shopfront at night, sign bolted over an older sign, older one showing at the corners. Trade dress: MEM20 COMICS top-left, No. 19, $4.99 US. |
| 2 | Previously | 3 | /ready answers in 0.0s that the shop is up. It is up. It is the wrong shop. |
| 3 | Cold open | 3 | 16:15. The second shop opens. A hand turns a key. Twenty-seven boxes, all lit, all priced. |
| 4 | The button | 3 | A physical Buy button worn smooth, a paper tag reading 405 tied to it. It has never once started a checkout. |
| 5 | Price wall | 1 | A wall of torn price tags, $14.99 to $199.00. One green tag reads 27. |
| 6 | **MYSTERY** | 4 | Six green ticks. The shelf behind the printout holds nineteen boxes where there should be twenty-seven. |
| 7 | Bundles | 4 | Four boxes, each cheaper than its members. Struck-through member prices. |
| 8 | The hosted card | 2 | "SET UP BY OUR TEAM AFTER CHECKOUT" — the only card that says so. |
| 9 | **SIDE STORY** | 3 | Scribe writes the limit down before the feature. The crossed-out line holds longer than the page needs. |
| 10 | Port | 3 | 8893 lit. 8892 was already a scoreboard. |
| 11 | **THE WORD STOP** | 3 | A worker stops because someone said stop. They meant the 429s. STOP drawn as a physical object. |
| 12 | Ten claims | 10 | Ten shop claims struck through and rewritten. Prices untouched. |
| 13 | Verification | 4 | 22 of 27 verified, 3 with gaps. 19 of 19 verified, 7 with gaps. |
| 14 | **SIDE STORY** | 3 | Gabe swaps two signs. He does not say which is which. Both are correct. |
| 15 | **TWIST** | 4 | Deploy green. Catalog reads 19. The older sign shows at the corners of the new one. |
| 16 | Snapshot | 3 | Four sheets, all stamped 13:15, all older than the work they should contain. |
| 17 | File copy | 1 | Four file cards with md5s. Both shop services restarted. |
| 18 | The button works | 3 | The tag now reads POST. A green light. Both shops lit. |
| 19 | Sitemaps | 4 | One sitemap per host. A sitemap may only list URLs on its own host. |
| 20 | Loopback | 3 | `MEM20SHOP_PUBLIC_URL=http://127.0.0.1:8891` crossed out. A black bar where it would have printed. |
| 21 | Forty-six pages | 1 | A wall of documentation cards. One green card reads LIMITS. |
| 22 | The honest page | 3 | The docs state what is real instead of repeating the claims that failed. |
| 23 | **THE SIXTH RENDERER** | 4 | Five of six carry the mark. The sixth is blank. Forty of 107 agents use graph. |
| 24 | The mark restored | 3 | `[OBSERVED]` appears on the graph fact. Docs and code corrected in the same commit. |
| 25 | **BED RECAP** | 3 | Inverted again: Jme slips into percentages, Jayson makes her say it like a person. No green. Lamp blue. |
| 26 | B-plot | 3 | The van's fourth line, cut from the same side. `T-OPEN-25`. |
| 27 | Page-turn | 3 | Four local commits, unpushed. origin/main moved to 2a5465b. |

> **Note on page count.** The 23 illustrated story pages run p.2–p.24 in the assembled book; the remaining illustrated pages carry the back-matter vignettes and the page-turn. The assembled PDF is 38 pages: title, credits, Part One divider, 23 illustrated pages, Part Two divider, bible intro, 8 cards, back matter, end page.

---

## RUNNING GAGS

- **The counter** (p.23): 546 tools / 138 domains, unchanged. The second shop added 27 products and not one tool. A shop is not a tool.
- **The number that went down** (p.20): 168.5 and 1,694.7 printed side by side, 6.6x and 66.7x, no choice made. The correction is upward — the only time this gag has gone that way.
- **The green that means red** (p.6, p.13): six tests pass and the green is the lie; the deploy is green on the host and serving the wrong shop.
- **/ready** (p.2): answers in 0.0s. It has never been asked a question it could get wrong.
- **The quiet ledger** (p.19): records the abstentions faithfully and does not record that the answer was in the top ten.
- **The decimator that refused** (p.21): declines to reduce 82 abstentions to one cause; returns 48 and 42 separately.
- **Hyperfine** (p.20): reports 168.5 and 1,694.7 with the same confidence. The tool is fine. The slide was not.
- **The van's blank line** (p.26): `T-OPEN-25`. The van has never explained a line.

## NEW GAGS SEEDED HERE

- **The button that answers 405** (p.4, paid p.18): broken on both shops for their entire lives because nobody pressed it.
- **The sign bolted over the sign** (p.2, paid p.15): the older sign shows at the corners. Nobody looks at the corners.
- **The word STOP** (p.11): drawn as a physical object, and it is the wrong object.
- **MIT in the word committing** (p.20): the search was correct and the corpus was English.
- **211 subsystems** (p.20): a number that appears nowhere. The audit declines to add a source, and the page prints the refusal.
- **The 73 placeholder pages** (p.21, silent): kept out of the sitemap on purpose. Drawn dark, unlettered, counted.

---

## HOLES PATCHED

| Hole | Patch |
|------|-------|
| H-69 | Why the second shop served 19 SKUs — four files reverted to a 13:15 snapshot. |
| H-70 | The Buy button's 405 — GET with no SKU; now POSTs `{sku_id, base_url}`. |
| H-71 | Why six tests passed on a dead catalog — they asserted 4-of-19-priced. |
| H-72 | The storefront title shipping as bare "mem20" — unquoted env value with a space. |
| H-73 | The graph-recall mark — engine now stamps `epistemic_status`, handler renders via `_fact_line`. |
| H-74 | The 82 abstentions — 48 had the answer in the top ten; 42 answered with the old value. |
| H-75 | The 168.5 → 1,694.7 correction — slide was wrong by ~10x, corrected upward. |

---

## WHAT MUST NOT CHANGE

1. **Gabe never stands in the present tense** — hand, forearm, voice. Do not draw his face.
2. **The handle is on the LEFT** in every door: cover, shopfront, corridor, van.
3. **Green = still lying. Blue = turned.** Never mixed, never a gradient.
4. **The counter is never explained.** 546 and 138 are printed, not justified.
5. **Jme is never talked out of a view** — she says don't go, he goes, she does not soften it.
6. **Bed recap p.25: no green, blue lamp.** Jme's percentage slip is the inversion and is permitted.
7. **The Second Shop has no face and no limbs.** It is a building.
8. **The Honest Page is a single sheet.** Never a stack, never a screen.
9. **No tin of pencil shavings.** Scale, notebook, jar.
10. **Nothing is invented.** Where the record is silent, the caption says so.

---

## PALETTE & TRADE DRESS

- Obsidian `#0C0C0C` · charcoal · bone `#DED6C4`
- Acid green `#CCFF00` · ochre for the issue number
- Scratchy dry-brush inking, dense cross-hatching, heavy spotted blacks
- Newsprint grain, distressed edges, aged paper
- Trade dress: MEM20 COMICS masthead, issue number in ochre, code-authority footer

---

## SOURCES

The 30 November 2026 diary entries, 16:15 through 23:00 UTC: store.mem20.com; instruction-guided content recall (BEAM 100K v5); the product-copy expansion; the presence plan; docs.mem20.com; the shop-copy rewrite; the Employee Manual graph-recall fix; the decision rules; the house-cleaning entry. Every figure printed in this issue is quoted from those entries.
