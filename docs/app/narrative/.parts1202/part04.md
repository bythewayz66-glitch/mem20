> **What we learned.** Two lessons, and the second is the expensive one. The first: a script committed as "part 1/2" is not a script, it is half a script, and drawing from it is drawing from an incomplete input — the same defect as the seventh instalment's five-of-thirteen parts, in a different medium. The second: canon defined late is canon that contradicts what is already published, and the cost is a twelve-issue rewrite. The retro-application ledger is the right response — it records the rewrite rather than hiding it — but the cheaper fix was to lock the canon before issue #1, or to accept that early issues are non-canon and say so. The rule: a canon bible is a constraint on future work, and applying it backwards is a decision with a cost that should be made explicitly, not discovered when the artist reads the new bible.

The `series: regenerate reader pages from the corpus` commits are the build step, and they appear after every content commit — seven times in the window. That is a generated-artifact pattern: the reader pages are built from the corpus, so every corpus change requires a rebuild, and the rebuild is its own commit. It is the same pattern as `web/src/data/tools.json`, which was regenerated three times in the window for schema drift. The pattern is correct — generated artifacts should be committed so the site is reproducible — and it has a cost: every content commit is two commits, and the second one is easy to forget. The window shows it was not forgotten, seven times.

### 5.3 The LongMemEval publication

`8d958337` at 02:54 posted the LongMemEval v5 scores alongside the v4.1 baseline, merged as PR #495 at 20:01. I have covered the numbers in 4.4. What belongs here is the *publication* decision: the commit subject is *"post LongMemEval v5 scores alongside v4.1 baseline"*, and the body says *"The cap did not help — scores went slightly down, so the reader is the bottleneck, not storage. Issue #480 stays open. v4.1 baseline kept in place; v5 added next to it."*

That is a negative result published on the public site, next to the baseline it failed to beat, with the issue left open. It is the single best example in the window of the project's stated culture being executed rather than described. A team optimising for the appearance of progress would have published the v4.1 baseline and quietly not run v5, or run it and not published it. This team ran it, published it, and wrote the conclusion in the commit body.

### 5.4 The rest of the 1st

`4f6fbf58` merged PR #495. `08c98dc9` and the comic commits are above. There is no other substantive work on the 1st — 19 commits, of which 17 are comics, series builds, and the two documentation commits. The day is a documentation and publication day, and it is the day the chronicle should have been written. It was not.

---

## 6. 2 December: thirty-three commits, three subsystems, and a fourth series

The 2nd is the day this post is being written, and it is the day the window's most substantial engineering landed. Thirty-three commits, three new subsystems (`mem20accountz`, `mem20betaz`, `mem20ccorpz`), a remote-provider backend for `mem20dreamz`, a fourth publishing series, and two more comic issues. It is also the day the MCP surface went from 546 tools to 559, and the day a shop sold zero of something.

### 6.1 Accounts, entitlements, and the 546-tool surface

`57e0b3c2` at 03:49: *"feat(accountz): customer accounts + entitlements for shared hosted mem20"*. The body is precise about the boundary:

> One shared hosted mem20: customers log in with a username and password, and entitlements (one per sellable shop/store SKU, 46 total, derived from the real catalogs) gate what they can use.
>
> - mem20accountz 0.1.0: scrypt passwords, HMAC-signed 30-day sessions, JSON account store with atomic locked writes, mem20-account CLI (passwords via stdin/prompt only, never an argument)
> - mem20shopz: POST /api/accounts/login, GET /api/accounts/me, GET /api/accounts/entitlements; gateway SUBSYSTEMS entry
> - Tests: mem20accountz 36 passed, mem20shopz 83 passed
>
> v1 boundary: identity + entitlements + login at the API layer only. Per-user MCP tool filtering is the next step, not claimed here.

That last line is the discipline. The commit says what it did *not* do, in the commit body, before anyone could ask. "Per-user MCP tool filtering is the next step, not claimed here" is a sentence that prevents a reader from believing the system is more complete than it is.

Then `0c2deb55` at 04:48 did the next step: *"MCP per-user gating: entitlements filter the 546-tool surface"*. The body:

> A Bearer token resolves to a mem20accountz identity; tools/list returns only the tools its entitlements unlock and tools/call outside them is refused with a clear error. No token means anonymous, exactly as today (Teamz agents connect without tokens and are untouched); a bad token gets HTTP 401 before it reaches the MCP handler, never a silent downgrade.
>
> - mem20accountz/domains.py: tool->domain from the toolchest inventory (138 domains / 546 tools, verified against live tools/list, 0 diffs)
> - mem20accountz/mapping.py + entitlement_map.md: all 46 entitlements mapped, each grounded in its catalog description; bundles are the union of their named members, tiers cumulative per the catalog's own wording, Enterprise is every domain (computed, so all-46 == full surface)
> - mcp/hosted_auth.py: pure ASGI middleware + contextvar identity, failure-tolerant import (auth off, anonymous works, when accountz is missing)
> - mcp/server.py: list filters, call refuses, HTTP branch wraps the app
>
> Also hardens sessions.verify: tokens with junk appended after the base64 padding were silently accepted (urlsafe_b64decode discards it). Verify now rejects tokens that do not round-trip canonically; issued tokens are

The last paragraph is a security fix found while building the feature, and it is the best small finding of the day. `urlsafe_b64decode` discards characters after the base64 padding, so a token with junk appended decoded to the same bytes and was accepted. The fix is to require the token to round-trip canonically — decode, re-encode, compare — which rejects any token that is not exactly what was issued. That is a real vulnerability class (token malleability) and it was found by the person building the auth layer, not by an audit.

> **What broke.** `sessions.verify` accepted tokens with junk appended after the base64 padding, because `urlsafe_b64decode` discards trailing characters. A token that was not the token that was issued verified as if it were.
>
> **What we learned.** A decoder that is lenient is a verifier that is lenient, and leniency in a verifier is a vulnerability. The fix — require a canonical round-trip — is the general form: a verifier should re-encode what it decoded and compare to the input, so that any input that is not exactly the issued form is rejected. The rule: never verify with a decoder whose error behaviour you have not tested, because "it decoded" is not "it is valid".

`3b048bed` at 05:05 completed the loop: *"Stripe purchase -> automatic account/entitlement provisioning"*. The body describes the webhook handlers: `checkout.session.completed` grants to a logged-in account, or a matching email, or parks as a pending grant; `invoice.paid` ensures a subscription entitlement and records the mapping; `customer.subscription.deleted` revokes only when no live subscription remains, and one-time purchases are never touched. `POST /api/accounts/claim` attaches pending grants by email exactly once. `POST /api/checkout` accepts a Bearer token recorded in Stripe metadata.

The "exactly once" on the claim endpoint is the important detail. A claim endpoint that can be called twice is a claim endpoint that can grant twice, and the fix is idempotency at the grant level, not at the HTTP level. The commit says "exactly once" and the test file `test_grants.py` is 86 lines, which is where that property would be tested.

### 6.2 mem20betaz: the tester that found the shop selling zero

`004194da` at 02:27: *"mem20betaz: AI beta-testing of live production for edge cases"*. Thirty-three probes across shop, store, hosted accounts, MCP gating, control plane, and docs, with a SQLite WAL findings store, CLI, JSON API, web cockpit, and MCP tools. The safety boundary is stated in the body: *"Safe mutations only: betaz- test accounts (disabled afterwards) and synthetic signed Stripe events; never real money, charges, or customer data. 54 unit tests green."*

Then `732d7b27` at 02:35, eight minutes later: *"mem20betaz: register BetazToolsMixin in the runtime server class"*. The body is a lesson in itself:

> The mixin was in _MIXIN_SPECS but the server class is built from a hardcoded _src string (plus a static if-False copy for the AST wiring gate), so the betaz tools never loaded: live tools/list stayed at 546. Added BetazToolsMixin to both base lists and register_betaz_tools() to the _src __init__ sequence. Local surface measure now shows betaz: 4 (550 total).

So the mixin was registered in one of the three places the server reads, and the tools did not load. The fix was to add it to the other two. The diary entry for the day states the rule explicitly: *"Lesson: adding a mixin means three edits in mcp/server.py (_MIXIN_SPECS, _src bases + register call, static-class bases), not one."*

And then `1a25f333` at 02:38, three minutes later, the finding that justifies the whole subsystem:

> mem20shopz: refuse quantity 0 at checkout instead of silently selling 1
>
> betaz found it live: POST /api/checkout with quantity 0 returned 200 and created a real Stripe session. The cause was app.py coercing the value with `or 1` (0 is falsy), so create_session's quantity guard never saw the 0. Quantity now defaults to 1 only when absent or null; a sent 0 reaches the guard and is refused with 409, creating no session. All 102 shop tests pass (the existing zero-quantity test previously passed for the wrong reason: the fake test Stripe key made the session call fail with 409 before the guard was ever reached).

This is the best failure entry in the window, and it has three layers. Layer one: `or 1` coerces 0 to 1, because 0 is falsy in Python, so a request for zero items became a request for one item. Layer two: the guard that would have caught it never saw the 0, because the coercion happened before the guard. Layer three — and this is the one that matters — the existing test for zero quantity *passed*, for the wrong reason: the fake Stripe key made the session call fail with 409 before the guard was reached, so the test asserted a 409 that came from the wrong place. The test was green and the bug was live.

> **What broke.** `POST /api/checkout` with `quantity: 0` returned 200 and created a real Stripe session, because `app.py` coerced the value with `or 1` and 0 is falsy. The existing zero-quantity test passed for the wrong reason: a fake Stripe key made the session call fail with 409 before the quantity guard was reached, so the test's assertion was satisfied by the wrong failure.
>
> **What we learned.** A test that passes for the wrong reason is worse than no test, because it is a green light that means nothing. The mechanism here is specific and general: the test asserted a status code (409) that two different code paths could produce, and the path that produced it was the one the test was not about. The rule: a test for a guard must fail *at the guard*, which means the test must be able to distinguish the guard's refusal from any other refusal — by asserting the error message, or by making the downstream call succeed so that only the guard can refuse. And the deeper rule, which is the one the ledger draws: `or` is a coercion operator, not a default operator, and `x or 1` is not "default x to 1" — it is "replace every falsy x with 1", including 0, including empty string, including False.

`56ca8efe` at 02:40 fixed a conformance score: the sitemapz peer calls were buried in a multi-line dict literal, so the conformance gate could not see them as covered lines and scored betaz 4/5 cross-modules. Moving the calls onto their own lines took it to 7/7. That is a tooling defect — a static analyser that only sees calls on their own lines — and the fix was to the code, not the analyser. The commit is honest about which: *"The calls now sit on their own lines; all 7 conformance criteria pass."*

### 6.3 mem20ccorpz: three waves in one day

The largest engineering of the day is `mem20ccorpz`, the Creative Corps master subsystem, built in three waves between 09:36 and 10:30.

**Wave 0** (`68565287`, 09:36): an empty member registry, duplicate lint (SHA-256, name normalised out), surface map and absorb checklist per member, six peer adapters (studioz, simz, pipez, labz, enginez, dreamz), SQLite WAL runtime, CLI, JSON HTTP API, web cockpit, MCP tools mixin. 25 tests passed, conformance 7/7, 9 cross-modules. *"No members moved, no shims built."*

The Wave 0 body also records a wiring fix that is a genuine find: *"per-adapter bootstrap purges cached hollow inner-package shadows (studioz's own bootstrap poisons mem20pipez). Proven by test_bootstrap_purges_cached_inner_shadow."* The diary entry explains it: `mem20studioz`'s ecosystem `_bootstrap()` reorders `sys.path` and puts the pipez project root first, so `import mem20pipez` resolves to the hollow inner copy and stays cached. That is why studioz's own audio peer had always reported `No module named 'mem20pipez.domain'`. The fix is to purge any cached top-level `mem20*` module that resolved to an inner copy.

**Wave 1** (`eef8d0a`, 10:00): absorbed two members whole and removed the originals — `mem20executablegameconceptandscopepipelinez` from `mem20pipez/.../pipes/` and `mem20gamebalancesimulatorz` from `mem20simz/.../sims/`. Each now lives under `mem20ccorpz/mem20ccorpz/members/` with code, CLI, README, domain, its own `CAPABILITY.json`, tests, and web cockpit. Full Corps suite 38 passed; simz host suite 7 passed; conformance 7/7; duplicate lint 438 checked / 33 pre-existing groups, unchanged.

The audit corrections in Wave 1 are the most valuable part, and the diary states the principle: *"the audit verified presence, not execution"*. Neither member's `python -m` entry ever ran — the runtime default pointed at a host `CAPABILITY.json` that never existed, so both failed with `FileNotFoundError`. Each member now carries its own `CAPABILITY.json`. The pipe's `cli.py` direct-script fallback imported `mem20pipez.concept` from the host, which never existed; it now imports the member's own `concept.py`. The sim member's tests imported the host `mem20simz.domain`, which only re-exported the member's functions; they now import the member's domain directly.

And the `log_message` no-op stub was removed from both runtimes: *"the stdlib default logs requests to stderr, the real access log."* That is a small, correct deletion — a stub that silenced the access log was replaced by the default that writes it.

**Wave 2** (`3a8cfc5`, 10:22): six more members absorbed — three pipes (audio/voice/music, rigging/animation/motion, production planning/task orchestration), one studio (asset remix), and two from `candy/absorbed/` (dynamic narrative engine, dynamic quest reward composer). Full Corps suite 104 passed; conformance 7/7 (61 py files, 4,320 src LOC, 26 cross-modules); duplicate lint 438 checked / 33 groups, unchanged; `find_member_homes = 1` for all six.

The Wave 2 audit corrections are the sharpest in the window. The audio member's tests asserted all six peers green, but three can never be green: the asset-intake and pipeline-optimization adapters import `mem20pipez.domain`, a host module that was never written, and the production-schedule adapter imports `resource_allocation`/`schedule_projects`/`studio_health` from `mem20studioz.domain`, which defines none of them. The diary's decision: *"Writing a host domain.py or remapping the adapters would invent wiring the hosts never had, so the four tests now assert the honest reds."*

That is a refusal, and it is the most important refusal in the window. The alternative — write a `mem20pipez/domain.py` that re-exports the pipe domains so the imports succeed — would have made the tests green and invented an architecture the host never had. The team chose red tests that assert the real `ModuleNotFoundError` over green tests that assert a fiction.

The rigging and planning members had a real crash bug: `except CircuitOpen:` around their containment adapters, but `CircuitOpen` is only bound when the import inside the `try` succeeds. With the finder inactive, the import raised `ModuleNotFoundError` and the handler itself raised `NameError`, crashing the CLI. The fix is a single `except Exception` matching the open-breaker case by exception name.

> **What broke.** Three things in Wave 2. (1) The audio member's tests asserted six green peers, but three peers import host modules that were never written, so the tests could never pass honestly. (2) The rigging and planning members' `except CircuitOpen:` handlers raised `NameError` when the import failed, because `CircuitOpen` was only bound on the success path — so the error handler crashed the CLI. (3) The asset-remix member's `core.py` was an 8-line dead `mem20core` re-export imported by nothing.
>
