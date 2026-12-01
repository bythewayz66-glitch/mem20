# mem20 — Launch Copy Pack v6 (DRAFT)

**Status:** APPROVED by Jesse — 30 Nov 2026 ~17:02 MST. Not committed, not posted, not launched.
**Written from scratch.** The v5 pack was not reused: its text was not copied, and none of its numbers were carried over. Every number below was re-verified against the sources in §8 on 30 Nov 2026.
**What this pack is for:** paste-ready copy for the Product Hunt + Show HN launch, X, LinkedIn, and the landing page / README. Launch date is Jesse's call. Nothing here has been posted.
**Launch channels, verified 30 Nov 2026:** X @mem20now (https://x.com/mem20now), Product Hunt @mem20 (https://www.producthunt.com/@mem20, account created, NOT launched), Google Search Console sc-domain:mem20.com verified, Bing Webmaster Tools imported from Search Console. Hacker News account, LinkedIn page, and YouTube channel are not yet set up at the time of writing — do not cite them as live until they are.

## 0. What mem20 is, in one paragraph

mem20 is an MCP server that gives AI agents persistent memory. Every fact it stores carries where it came from and how it was learned, and facts an agent invented are kept in a different store from facts that came from a real source — so a later reader, human or agent, can tell which is which, and an auditor can check. It is 546 tools across 138 domains, Apache-2.0, Python 3.10+, self-hosted, and it speaks JSON-RPC 2.0 over stdio. The core edition is on PyPI as `mem20-ce` 0.1.1; the full 546-tool server is installed from source on GitHub. Four public memory benchmarks are posted on mem20.com, with the weak spots listed next to the scores.

---

## 1. One-liner + short alt

**One-liner (use everywhere):**

> mem20 is persistent memory for AI agents that can say where every fact came from — and prove it.

**Short alt (bios, meta descriptions, social profiles):**

> Agent memory with a receipt for every fact.

**Feature line (pairs with either; never a strength claim on its own):**

> 546 tools across 138 domains · Apache-2.0 · Python 3.10+ · self-hosted · MCP over stdio

---

## 2. Show HN post

**Title (70 chars):**

```
Show HN: mem20 – agent memory that can prove where each fact came from
```

**Body:**

```
Hi HN — mem20 is an MCP server that gives AI agents persistent memory with
a receipt attached to every fact.

The problem it is built for is simple: most agent memory is one pile, and
once a guess and a fact are both embedded, nothing can tell them apart
again. mem20 keeps them apart at the write path. A fact from a real source
goes into the grounded store. Something the agent made up goes into the
simulated store. Ask for a fact back and you only get grounded ones unless
you ask for simulated explicitly — and every entry carries its origin and
how it was learned, in an append-only ledger you can read.

The enforcement is in the code, not in a prompt. remember() only writes
grounded facts: it refuses simulated content with a PermissionError, and it
refuses a write with no epistemic label at all — you have to declare how
the claim was learned (observed, inferred, imagined, user_stated,
hypothesis, agent_generated, or unlabeled). A contamination audit reports
the rate and names what broke the partition, across six checks: unlabeled
facts, wrong origin, simulated records in the vector index, in the BM25
corpus, in the graph, and in pinned blocks. Promotion from simulated to
grounded needs external confirmation, or a prediction-error resolution
backed by structured evidence — a free-text "yes, that's right" on its own
only promotes the claim as a hypothesis, never as an observed fact.

What it is: MCP server, JSON-RPC 2.0 over stdio, Python 3.10+, Apache-2.0,
546 tools across 138 domains, self-hosted. Install the full server from
source:

    git clone https://github.com/bythewayz66-glitch/mem20.git
    cd mem20
    pip install -r requirements.txt
    python mcp/mcp_server.py

The core engine alone is on PyPI as mem20-ce 0.1.1 (pip install mem20-ce)
— that is the engine, not the full 546-tool server.

Site: https://mem20.com/ — docs for every product: https://docs.mem20.com/

Now the numbers, all ours, all with the reader and the sample stated.
Every benchmark below used DeepSeek V4 Flash as the reader, answering
from the retrieved facts only. None of these is a ranking against another
system — different readers, different budgets — and the judge in the full
reports is the same model marking its own answers, so it reads generous.
The scores below are the official word-overlap scores, not the judge.

LoCoMo — 1,986 questions, 10 conversations, full set. Best run 64.9
overall (single-hop 64.9, two-step 46.6, time 56.0, open questions 33.3,
trick questions 89.5; retrieval at 20 facts 88.0). The first run scored
7.1 with a word-matching reader, not an AI — a human reading the same
facts scored 94 on a 10-question spot check, so the reader, not the
retrieval, was the failure. Open questions are still the weak spot at
33.3: the gold answers are judgements, almost never quoted in the
conversation. A 200-question probe with a stronger model plus the tuned
prompt scored 66.6 — a slice, not a full run, and only 1.2 above the
stronger model alone, so do not quote it as the headline.

BEAM — 1,800 questions, 90 conversations, full run across 100K / 500K /
1M tiers. Overall 28.4 (30.4 / 29.5 / 26.1). The 10M tier was not
attempted: one 10M conversation alone exceeds the 20,000-fact ledger
limit. A focused retest of the two worst 100K abilities (80 questions)
got following standing instructions from 11.2 to 62.5 after a recall
fix, and the subset overall to 36.9 — that 36.9 is not the full-run
score and must never be quoted as one. Evidence recall falls with scale
(42.8 to 25.2), and that, not the reader, is the main limiter.

LongMemEval — 100 questions, 20 per ability, a subset of the 500 (the
full 500 takes about 25 hours to ingest). Overall 47.1 (finding a fact
37.5, reasoning across sessions 27.8, time 17.0, updated fact over stale
58.2, saying "I don't know" 95.0; session recall at 30 facts 93.3).
A re-ingest with the full 5,000-character fact cap is still running
(94 of 100 histories at 16:58 MST on 30 Nov) — there is no new score
yet, and the 47.1 above stands until it finishes.

MemBench — 1,039 questions, the paper's own test in full. Overall 68.6
(normal conversations 71.2, huge ~100K-token conversations 58.9;
changed facts 91.1; retrieval at 10 facts 83.7). Second of the eight
systems compared, effectively tied with the full-history system at 68.5
and behind only the paper's best retrieval system at 79.4. One catch,
and it matters more than the score: when the memory it needed was not
in the ten facts it looked up, the reader still got the answer right
58.6 times out of 100, far better than guessing should allow — checked
by hand, it picked the most plausible city once and the longest answer
once. So 68.6 is partly memory and partly a clever guesser taking a
multiple-choice test. The memory itself is the 83.7. Weakest spot:
preferences worked out from many small clues in the assistant's own
conversations, 55.8 on normal conversations and 33.3 on the huge ones.

One small, recent change worth naming: when memories disagree, mem20
can now put a short general rule at the top of an answer ("if two
memories disagree, the newer one wins") — opt-in only, it changes no
facts returned. On the same questions before and after: BEAM
knowledge-update 30.7 to 34.7, LongMemEval knowledge-update 15 to 14
out of 20 (one question flipped the wrong way). That is a modest, mixed
result, and it is not the paper's 95-vs-55 — that used a custom rule
per correction, and mem20 ships one general rule.

What mem20 does NOT claim:
- It does not claim to retrieve better than any other system. No
  benchmark above is a head-to-head ranking, and the retrieval numbers
  (evidence recall falling with scale, open questions at 33.3) say
  plainly where it loses.
- It does not claim the promotion gate is airtight. A free-text
  confirmation still promotes — as a hypothesis, not as a fact — and
  that is stated in the code, not hidden.
- It does not claim a LongMemEval v5 score. There isn't one yet.
- It does not claim MemoryAgentBench or AgentMemBench scores. The
  first is work underway with no score; the second has not started.

Happy to answer anything — especially the weak spots, the promotion
gate, and where retrieval still loses.
```

*HN comment strategy: if the adversarial / open-question numbers come up, give the row, not an adjective. If someone asks "vs Mem0 / Zep?", point at the category difference — they optimise retrieval; mem20 leads with auditability — and do not dispute, repeat, or reprint their numbers. If someone challenges "546 tools", answer with the command: the count comes from the live `tools/list` call, cross-checked against the AST catalog, pinned in `docs/surface.json`.*

---

## 3. Product Hunt

**Tagline (51 chars):**

```
Agent memory that proves where every fact came from
```

**Description (425 chars):**

```
mem20 gives AI agents persistent memory you can check. Facts from a real source and things the agent made up live in separate stores, every entry carries its origin and how it was learned, and a contamination audit reports what broke the partition instead of hiding it. Apache-2.0 MCP server, 546 tools across 138 domains, self-hosted. LoCoMo 64.9, MemBench 68.6, BEAM 28.4 — with the weak spots published next to the scores.
```

**First maker comment:**

```
Maker here. Every agent-memory tool competes on retrieval quality. We
built mem20 around a different question: can you prove what your agent
knows?

That is the grounded/simulated split at the write path, plus the
append-only ledger that carries the origin of every entry. It is Apache
2.0 and self-hosted because you cannot audit a black box.

The numbers, all ours, all with the reader stated (DeepSeek V4 Flash,
answering from retrieved facts only): LoCoMo 64.9 on 1,986 questions,
MemBench 68.6 on 1,039, BEAM 28.4 on 1,800, LongMemEval 47.1 on 100.
None of these is a ranking against another system. The weak spots are
real and published: LoCoMo open questions 33.3, BEAM evidence recall
falling with scale, MemBench preferences-from-clues 55.8. The MemBench
68.6 is partly a clever guesser on a multiple-choice test — the memory
itself is the 83.7 retrieval score, and that is the number to trust.

Install the full server from source on GitHub (git clone, pip install
-r requirements.txt, python mcp/mcp_server.py). The core engine alone
is on PyPI as mem20-ce 0.1.1. Happy to answer the hard questions first.
```

---

## 4. LinkedIn variant (regulated-industry angle)

```
Most agent-memory systems answer "what is relevant?"

Regulated teams have to answer a harder question: "what does this
agent actually know — and can you show me where it learned it?"

mem20 is persistent memory for AI agents built around that second
question:

— Facts from a real source and things the agent made up live in
  separate stores, not one store with a flag
— A grounded write with invented content is refused, not quietly
  relabelled; a write with no label for how it was learned is refused
  too
— A contamination audit reports the rate and names what broke the
  partition, across six checks
— Promotion from simulated to grounded needs external confirmation or
  structured prediction-error evidence; a free-text "yes" alone only
  promotes the claim as a hypothesis
— Every memory carries its origin in an append-only ledger

It is measured in public, with the weak spots published: LoCoMo 64.9
on 1,986 questions (open questions, the judgement calls, are the weak
spot at 33.3), MemBench 68.6 on 1,039, BEAM 28.4 on 1,800,
LongMemEval 47.1 on 100. None of these is a ranking against another
system — different readers, different budgets — and the full protocols
are on mem20.com.

Apache-2.0, Python 3.10+, self-hosted, 546 tools across 138 domains
over MCP. The core engine is on PyPI as mem20-ce 0.1.1; the full
server is installed from source.

If your agents' answers have to stand up to an auditor, the memory
layer is where that starts.
```

---

## 5. X variants

**Launch post (231 chars):**

```
mem20 is live on @ProductHunt and Hacker News.

Agent memory that can prove where every fact came from — grounded and simulated kept apart, every entry carrying its origin.

LoCoMo 64.9 · MemBench 68.6 · BEAM 28.4
https://mem20.com
```

**Benchmark post (275 chars):**

```
Our numbers, with the weak spots attached:

LoCoMo 64.9 (open questions 33.3 — still the weak spot)
MemBench 68.6 (the memory itself: 83.7 retrieval)
BEAM 28.4 (evidence recall falls with scale)
LongMemEval 47.1 (v5 re-ingest still running)

Full protocols: https://mem20.com
```

*Note: both posts are written to be true on launch day only if the Product Hunt / Show HN posts are actually live that day. Do not post the launch post before launch. The benchmark post is postable any day.*

---

## 6. README / landing headline + subhead

**Headline:**

```
Memory your agents can answer for.
```

**Subhead:**

```
mem20 is an Apache-2.0 MCP server that gives AI agents persistent
memory — grounded facts and simulated hypotheses in separate stores,
every entry carrying its origin and how it was learned, and a
contamination audit that reports what broke the partition. 546 tools
across 138 domains. Python 3.10+. Self-hosted.
```

**Install line (full server, from source):**

```
git clone https://github.com/bythewayz66-glitch/mem20.git
cd mem20
pip install -r requirements.txt
python mcp/mcp_server.py
```

**Core edition only (PyPI):**

```
pip install mem20-ce
```

*The `mem20-ce` package is the core engine, not the full 546-tool server. Do not present it as the full product.*

---

## 7. Value-prop bullets

**Short form (3 bullets — landing page, Product Hunt gallery):**

- **Prove it, don't just retrieve it.** Grounded and simulated memory are separate stores, and every ledger entry carries its origin and how it was learned — so "where did this come from?" is a query, not a guess.
- **Catch contamination before it ships.** The audit reports a contamination rate and names what broke the partition, across six checks. A simulated write into the grounded path is refused instead of quietly succeeding.
- **Own your memory layer.** Apache-2.0, Python, self-hosted. No vendor holds your audit trail, and the numbers on the site are re-derivable from the live server.

**Long form (6 bullets — README, deep-dive posts):**

1. **Grounded/simulated partition at the write path.** `remember()` is grounded-only; invented content goes through `remember_simulated()`. The wrong path raises a `PermissionError` rather than silently mislabelling.
2. **No unlabeled writes.** `epistemic_status` is mandatory on every grounded write — observed, inferred, imagined, user_stated, hypothesis, agent_generated, or an explicit `unlabeled`. A fact nobody can vouch for is not stored as a fact.
3. **Contamination auditing, six checks.** `audit_contamination()` reports the rate plus unlabeled facts, wrong origin, simulated records in the vector index, in the BM25 corpus, in the graph, and in pinned blocks. A clean store reports 0.0.
4. **Evidence-gated promotion, with the caveat stated.** Promotion needs external confirmation, or a prediction-error resolution backed by structured evidence (a recorded prior prediction that resolved in favour, or a registered external verifier). A free-text confirmation alone promotes only as a hypothesis, never as an observed fact.
5. **Append-only, origin-tagged ledger.** Every entry carries `origin` and `store`; the ledger appends JSON lines and rotates to timestamped archives past 20,000 lines, and the loader reads the archives too — nothing is silently lost at rotation.
6. **MCP-native and broad.** JSON-RPC 2.0 over stdio, 546 tools across 138 domains — memory, cognition, world-model, planning, plus tooling domains (version control, cloud, database, filesystem, comms). It drops into any MCP host.

**Where we are weak — ship this alongside the bullets, not instead of them:**

> LoCoMo open questions score 33.3 — the gold answers are judgements, almost never quoted in the conversation. BEAM evidence recall falls with scale (42.8 to 25.2 from 100K to 1M), and that, not the reader, is the main score limiter. MemBench preferences worked out from many small clues score 55.8 on normal conversations and 33.3 on huge ones, because mem20 stores turns verbatim and does no summarisation at ingest. Nothing here shows mem20 retrieves better than another system. What it claims is the provenance layer, which is enforced in code and testable in one call.

---

## 8. Claim ledger — every number used, with its source

| # | Claim as used in this pack | Exact source | Date |
|---|---|---|---|
| 1 | 546 tools across 138 domains, 0 unwired, cross-check clean | `~/workspace/mem20/docs/surface.json` — `tools: 546`, `domain_names: 138`, `cross_check: {ast_domains: 138, ast_tools: 546, only_ast: [], only_live: []}`, `unwired_tools: []`; live https://mem20.com "The MCP server registers 546 tools across 138 domains" (crawled 30 Nov 2026 23:32 UTC) | 29–30 Nov 2026 |
| 2 | v4.0.0, Apache-2.0, Python >=3.10 | `~/workspace/mem20/VERSION` (4.0.0), `~/workspace/mem20/pyproject.toml` (`version = "4.0.0"`, `license = { text = "Apache-2.0" }`, `requires-python = ">=3.10"`) | 25 Nov 2026 (files) |
| 3 | MCP server, JSON-RPC 2.0 over stdio | https://mem20.com "speaks JSON-RPC 2.0 over stdio"; `~/workspace/mem20/mcp/mcp_server.py` stdio path | 30 Nov 2026 |
| 4 | GitHub bythewayz66-glitch/mem20; site https://mem20.com; product docs https://docs.mem20.com | https://mem20.com install block and docs page (live, crawled 30 Nov 2026 23:59 UTC — docs.mem20.com is product documentation for the 27 store + 19 shop products) | 30 Nov 2026 |
| 5 | `pip install mem20-ce`, version 0.1.1, Core Edition only | https://pypi.org/pypi/mem20-ce/json — `version: "0.1.1"`, `requires_python: ">=3.10"`, `license: "Apache-2.0"`, uploaded 2026-11-07; description: "Core Edition extracted from the larger mem20 monorepo" | 7 Nov 2026 (release); verified 30 Nov 2026 |
| 6 | Full server install: git clone + `pip install -r requirements.txt` + `python mcp/mcp_server.py`; no extra step | https://mem20.com "Run it" block; `~/workspace/mem20/requirements.txt` line 13 `aiohttp>=3.14.5` and `~/workspace/mem20/pyproject.toml` line 21 — the aiohttp wrinkle in v5 is fixed, no extra `pip install aiohttp` needed | 30 Nov 2026 |
| 7 | LoCoMo 64.9 overall (F1), 1,986 questions; single 64.9, multi 46.6, temporal 56.0, open 33.3, adversarial 89.5; retrieval@20 88.0; judge 81.7 (restated) | `~/workspace/mem20/docs/benchmarks/locomo-2026-11-29.md` — v7prompt-C full, F1 0.649, judge 0.817; per-category table in the same file; live https://mem20.com benchmark table (same numbers) | 29–30 Nov 2026 |
| 8 | LoCoMo first run 7.1 (word-matching reader); human spot check 94 on 10 questions | Same LoCoMo doc, "The first run, and why it scored 7.1" | 29 Nov 2026 |
| 9 | LoCoMo probe 66.6 — 200-question slice only, Pro + tuned prompt, +1.2 over Pro alone, inside margin of error; full run not decided, would be ~67.7 | Same LoCoMo doc, v8combo table (200 q, F1 0.666, judge 0.820); live https://mem20.com "a slice, not a full run" | 30 Nov 2026 |
| 10 | BEAM full run 28.4; tiers 30.4 / 29.5 / 26.1; 1,800 questions, 90 conversations; 10M tier not attempted (ledger limit 20,000) | `~/workspace/mem20/docs/benchmarks/beam-2026-11-30.md` — full-run table, "ALL 1,800 28.4"; live https://mem20.com BEAM table (same) | 30 Nov 2026 |
| 11 | BEAM subset 36.9 (80 questions, worst-two 100K abilities); instruction 11.2 → 62.5 (v5); ordering 21.5 v5 control, best observed 22.6 v4; evidence recall 42.8 → 37.4 → 25.2 | Same BEAM doc, "Update — 30 Nov 2026: the 100K worst-two subset, v5" table and "What mem20 did well, and badly" | 30 Nov 2026 |
| 12 | LongMemEval v4.1: F1 47.1, judge 53.0, 100 questions (20/ability, subset of 500); extraction 37.5, multi-session 27.8, temporal 17.0, knowledge-update 58.2, abstention 95.0 (19/20); session recall@30 93.3, turn recall@30 76.2 | `~/workspace/mem20/docs/benchmarks/longmemeval-2026-11-29.md` — v4.1 update (overall judge 0.530, F1 0.471, abstention 19/20, multi-session 7/20, sessR 0.933 / turnR 0.762); live https://mem20.com LongMemEval table (F1 47.1 and per-ability scores) | 29 Nov 2026 |
| 13 | LongMemEval v5 re-ingest still running, no v5 score; 86/100 at ~15:45 MST, 94/100 at 16:58 MST 30 Nov | Live https://mem20.com status line ("86 of 100 histories ingested" at ~15:45 MST); ~/MEMORY.md update 30 Nov ~16:58 MST ("94/100 unique DONE, 93 with a real re-ingest, ~6 left, recall + scoring still to run, no v5 score") | 30 Nov 2026 |
| 14 | MemBench 68.6 overall, 1,039 questions; Sub-1 71.2 (820), Sub-2 58.9 (219); knowledge-update 91.1; factual 70.8, reflective 60.9; retrieval@10 83.7; 2nd of 8, tied FullMemory 68.5, only RetrievalMemory 79.4 ahead; cost $0.088 | `~/workspace/mem20/docs/benchmarks/membench-2026-11-30.md` — scores table, comparison table, cost $0.0880; live https://mem20.com MemBench table (same) | 30 Nov 2026 |
| 15 | MemBench weakest: reflective participation 55.8 Sub-1, 33.3 Sub-2; reader right 58.6 when evidence not retrieved (vs chance 25) | Same MemBench doc — "Worst: reflective participation" and "The reader scores without the evidence: accuracy when the target turn was NOT retrieved is 58.6"; live site, same figures | 30 Nov 2026 |
| 16 | Decision-point rule: BEAM knowledge-update 30.7 → 34.7 (paired n=180, wins 23, losses 16, ties 141); LongMemEval knowledge-update 15 → 14/20 (flipped away: 852ce960); opt-in only, no facts changed; NOT the paper's 95-vs-55 | `~/workspace/benchmarks/beam/retest_ku_rules/compare.json` (baseline 0.3074, treatment 0.3472, n=180); `~/workspace/benchmarks/longmemeval/retest_ku_rules/compare.json` (baseline_yes 15, treatment_yes 14); memory record of the change going live 30 Nov ~16:41 MST (general rule, not per-correction rules) | 30 Nov 2026 |
| 17 | `remember()` grounded-only, raises PermissionError; `epistemic_status` required; origin/store "grounded" | `~/workspace/mem20/memory_engine/memory.py` — `remember()` lines 2073–2145 (docstring + `raise PermissionError("remember() is grounded-only…")`, `validate_epistemic_status(...)`, `"origin": "grounded"`, `"store": "grounded"`); `validate_epistemic_status()` lines 562–584 (raises rather than defaulting) | Current HEAD, verified 30 Nov 2026 |
| 18 | Promotion gate: external confirmation OR prediction-error resolution with structured evidence / verifier; free-text confirmation alone promotes only as "hypothesis" | Same file, `promote_simulated_to_grounded()` lines 2652–2760 (gate docstring; `promoted_status = "hypothesis"` on the confirmation path, `"observed"` only on the attested prediction-error path) | Current HEAD, verified 30 Nov 2026 |
| 19 | Contamination audit, six checks; clean store 0.0 | Same file, `audit_contamination()` line 2900 onward (violations 0–5: unlabeled, bad origin, sim in vector, sim in BM25, sim in graph, sim in pinned block) | Current HEAD, verified 30 Nov 2026 |
| 20 | Ledger append-only JSONL, rotates past 20,000 lines to timestamped archives, loader reads archives | Same file, `_append_ledger()` line 650, `_load_ledger()` line 816 (`_ledger_files()`), `LEDGER_MAX_LINES = 20000` line 143 | Current HEAD, verified 30 Nov 2026 |
| 21 | MemoryAgentBench #5 work underway, no score; AgentMemBench #6 not started | `~/workspace/benchmarks/memoryagentbench/` — PROTOCOL.md, extraction, pilot ingest present, no score file; `~/workspace/benchmarks/` contains no AgentMemBench folder; live https://mem20.com says "two not started yet" — that line is stale on MemoryAgentBench (see §9) | 30 Nov 2026 |
| 22 | Shops: shop 19 products $1,500–$80,000 (Team $6,000 / Business $18,000 / Scale $36,000 / Enterprise $80,000); store 27 products $14.99–$199, hosted $29/mo | Live https://mem20.com "What you can buy" and https://docs.mem20.com (live, crawled 30 Nov 2026 23:59 UTC) | 30 Nov 2026 |
| 23 | Launch channels: X @mem20now, Product Hunt @mem20 (account only, not launched) | Browser-verified live profiles 30 Nov 2026 (https://x.com/mem20now, https://www.producthunt.com/@mem20) | 30 Nov 2026 |

---

## 9. Guardrails — what must never be claimed

- **Never use 270 tools / 27 domains.** That was a retired snapshot (v5's numbers). The live count is 546 / 138, pinned in `docs/surface.json`. Any doc carrying 270 / 27 fails the site's own drift gate.
- **Never claim a PyPI 404 / "no package exists".** `mem20-ce` 0.1.1 exists on PyPI (verified 30 Nov 2026). Do not claim `mem20`, `mem20-ai`, or `mem20oreo` return 404 — that was not re-verified in this pass, and it is not needed: the full server is source-installed, the core edition is `mem20-ce`.
- **Never present `mem20-ce` as the full product.** It is the core engine. The full 546-tool MCP server is installed from source on GitHub.
- **Never repeat the aiohttp install wrinkle.** It is fixed: `aiohttp>=3.14.5` is in both `requirements.txt` and `pyproject.toml`. The install line in §6 is the whole install.
- **Never quote the v5 13-query adversarial 0.000 table.** It was a tiny internal corpus, not a public benchmark, and it was not re-verified against current code. The Oct 31 four-mode run (`docs/benchmarks/results-four-mode-2026-10-31.md`, 250 queries) is a different corpus with different numbers. Omit it. The public benchmarks in §8 are the only scores that ship.
- **Never quote BEAM 36.9 as the BEAM score.** 28.4 is the full run. 36.9 is an 80-question retest of the two worst 100K abilities, substituted into the 100K tier. Never quote BEAM 38.3 — it does not reproduce, per the BEAM doc.
- **Never quote LoCoMo 66.6 as the LoCoMo score.** 64.9 is the full-run best. 66.6 is a 200-question probe, inside the margin of error over the stronger model alone.
- **Never quote a LongMemEval v5 score.** There isn't one. The re-ingest is still running (94/100 at 16:58 MST, 30 Nov). The 47.1 v4.1 score stands until it finishes. Do not quote "86/100" as a fixed count either — it was the count at ~15:45 MST and it has already moved.
- **Never call MemBench "self-reflection 56%" as an overall figure.** The verified weak spot is reflective *participation*: 55.8 on normal conversations, 33.3 on huge ones; reflective overall is 60.9. Label the cell every time.
- **Never claim retrieval superiority, a ranking, or a head-to-head win.** All four benchmarks used DeepSeek V4 Flash as reader, not the papers' judges/models, and the comparison sets are different systems on different budgets. Say "our numbers only" and give the reader.
- **Never claim the promotion gate is airtight.** A free-text confirmation still promotes — as a hypothesis, not as an observed fact. State it that way.
- **Never claim the decision-point rule is the paper's 95-vs-55.** That paper result used a custom rule per correction. mem20 ships one general rule, opt-in only, and measured a modest, mixed result (BEAM +4.0, LongMemEval −1 question).
- **Never claim MemoryAgentBench or AgentMemBench scores.** Neither has a score. Note also that the live site's "two not started yet" line is stale: MemoryAgentBench work is underway (protocol, extraction, pilot ingest), AgentMemBench has not started.
- **Never claim the X launch post is live before launch day.** The X launch post in §5 is only true once the Product Hunt / Show HN posts are actually live.
- **Never invent a launch date, a price, a follower count, or a testimonial.** Launch date is Jesse's call; prices are the shop/store prices in §8 #22; there are no testimonials in this pack.
- **If a number cannot be verified against a source in §8, leave it out.** That is the rule this pack was written under, and it stays the rule for any edit.

---

*End of pack v6 draft — 30 Nov 2026. DRAFT only: not committed to the mem20 repo, not posted, not launched.*
