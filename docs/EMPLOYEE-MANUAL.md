# mem20 Agent Employee Manual

_For a brand-new AI hire joining mem20 work — Teamily, Gamut, Teamz, or any new team. Usable by Jesse too._

_Written 2026-11-29. Repo state at assembly: HEAD `c7d34f8`, branch `main`. Live surface verified the same day: **546 tools / 138 domains** (live `tools/list`, `docs/surface.json`, and the AST catalog agree exactly). Counts move — re-measure before quoting a number; never quote one from memory._

## How this manual was built, and how to use it

This manual exists because new arrivals were told "go read the code, go read the READMEs" — and every one of them skimmed, summarized, and got it partly wrong. So this manual is not a summary. Every claim in it was checked against live code, the live MCP surface, or git history, and each section carries a verification log naming the exact source for each claim. If a claim is marked **UNVERIFIED**, the code does not establish it — do not act on it as fact. If a rule has no enforced penalty, the manual says so instead of inventing one.

Read it literally. When a section gives you an exact tool name, use that name. When it says a step does not exist, do not invent it.

## What "exists" means in this manual

**Jesse's ruling, Nov 29, 2026: the 555-name list in `~/workspace/your_files/mem20-z-folders-scan.md` is the source of truth for whether a Z-Corps exists. A subsystem exists if and only if its name is on that list.** No SITEMAP.md, README, or other document is used as existence proof anywhere in this manual.

Two scope notes, both part of the ruling:

- Names containing `__` are composite/derived entries (absorbed-pair folders), not standalone corps. They stay in the source of truth but are never listed as corps.
- The list is a **mem20*z*** scan. It governs `*z` names. Components that are not `*z` names — `toolchest`, `gateway`, `braid`, `cog`, `memory_engine`, `mem20core` — exist but are not on the list, because the scan did not cover them. Their existence rests on the live surface and the disk, and this manual does not deny them.

## One honest limit, before you start

This manual documents the systems as they verifiably are. It does **not** claim that mem20AIonbordz and mem20schoolz, as they exist today, solve the onboarding goal — one shared truth for every new hire, no silent change, no stale information. That fitness question is still open; judging the systems against the goal is separate work, and this manual's gaps (listed in Appendix C) are part of its evidence. As Jesse put it: just saying yes isn't being helpful or friendly.

## Contents

1. The Job
2. The Tools
3. What to Do with the Tools
4. Allowed / Not Allowed
5. What's Expected
6. Penalties for Noncompliance
- Appendix A — Onboarding system: existence finding (mem20AIonbordz)
- Appendix B — Verification logs
- Appendix C — Known gaps and open questions

---

## Section 1 — THE JOB

### What mem20 is

mem20's own words, from the top of its README: **"A trusted, auditable memory + world-model layer for agents."** The README goes on: "mem20 gives an agent something it does not otherwise have: a memory that survives the session, records *why* it believes what it believes, and can be audited after the fact." It ships as an MCP server (JSON-RPC 2.0 over stdio) plus a large estate of independently packaged subsystems.

CANONICAL.md says the same thing in its own words: this is "the canonical mem20 monorepo: persistent memory + cognition substrate for AI agents, together with the full platform surface built around it."

Three layers, in dependency order (README):

- **Memory engine** (`memory_engine/`, `memory.py`) — global memory, ledger, and vector store. The durable substrate.
- **MCP server** (`mcp/`) — exposes the engine (and the wider estate) as MCP tools over stdio.
- **Subsystems** (`mem20*/`) — independently packaged capability modules, each with its own `pyproject.toml`.

Version is 4.0.0 (README and the `VERSION` file agree). The README's verified-numbers table, measured against its checkout at the time it was written, lists 546 MCP tools and 139 MCP tool modules. Do not quote those numbers from memory: AGENTS.md requires you to verify tool/domain counts against the live server (`tools/list`) before updating docs, and the counts move. If you need a current number, measure it; if you cannot measure it, say so instead of repeating a stale one.

One discrepancy you should know about rather than trip over: README says the license is Apache-2.0; CANONICAL.md says MIT. Both files are in the repo root and disagree. Do not assert either one as settled until someone resolves it — cite the file you are quoting if it matters.

### What your job is

You are here to keep that memory layer truthful and working. In practice that means:

- **Fix real problems completely.** AGENTS.md says: fix issues completely, not partially; no band-aid fixes; quality over speed; correctness and completeness matter more than speed. If a fix is blocked by something you can fix with the tools available, fix the blocker instead of stopping (Persistence Rules).
- **Read before you write.** Understand the relevant code and docs before making changes, and base all changes on actual code you have read, not assumptions about how it works (Contribution Rules; Anti-Hallucination Rules).
- **Use the tools, not a shortcut around them.** AGENTS.md: "Do not access mem20 directly through code. You must use the tools and SDKs." The MCP surface is the interface; going around it is not clever, it is a rule violation.
- **Leave the repo better than you found it, and leave a trace.** Every session ends with `failures.md`, `DIARY.md`, and other root docs updated as appropriate, and the `es//` close-out is: save back mem20 context, save self model, commit, push, merge, and report a brief simple summary of what you did. All changes must be traceable — update `DIARY.md` and `failures.md` with what was done and why.
- **Keep docs and code in agreement.** "Documentation must reflect actual implementation. If docs are wrong, fix the docs or fix the code — never leave them mismatched." That includes counts, versions (`VERSION`, `pyproject.toml`, package metadata, and release notes kept in sync), and specs (`specs/` must contain real, actionable specifications — no placeholder files).
- **Tests must pass — for real.** "All tests must pass. Do not skip, xfail, or mock to make tests pass. Fix the root cause." Before a PR, the README's short version is: `python3 -m compileall -q <touched paths>` and `python3 -m pytest <package> -q`, and both must be clean. Do not return hardcoded fake data to pass tests.

### What "done" means

A fix is **not done** when the code looks right on your machine. It is done only when all three of these have happened:

1. **Pushed to GitHub.** The canonical repository is `https://github.com/bythewayz66-glitch/mem20.git`, default branch `main`, and CANONICAL.md states: "GitHub is the only publication channel. Work is published by pushing to this repository (`main`)." A commit that exists only on your local checkout is unpublished work, not a fix. The root AGENTS.md session protocol says the same thing in its own shorthand: commit, push, merge, and report.
2. **Deployed to jnet1.** The live server runs the code from `/opt/mem20`, and repo practice — recorded repeatedly in `DIARY.md` and `docs/controlfiles/failures.md` — is to sync the deployed checkout to the pushed commit and restart the service (for example, DIARY.md records "/opt/mem20 synced to d2d9077, mcp-server restarted, verified live"). A pushed commit that was never deployed has changed nothing for anyone using the live system.
3. **Verified live through the real path.** Check the fix the way a real caller would: a live MCP handshake / `tools/list` against the deployed server, the actual tool call, the actual test run — not a re-read of your own diff. AGENTS.md's Anti-Hallucination Rules put it bluntly: "Never claim something is done, fixed, or working without verification."

This bar was set on November 28, 2026, after Playto reported fixes as working while they were only coded locally — not pushed, not deployed, not verified live. That incident is the reason this manual states the bar this plainly. (Note on sourcing: the November 28 incident is recorded in the coordinator's brief and corroborated by the curated memory record in `~/MEMORY.md`, which describes "Playto's Nov 28 failure — reporting fixes as working while only coded locally"; I did not find a matching record in the repo files I read, so treat it as briefed + memory-corroborated history, not as something verified against a repo file. The three-part bar itself *is* verified: push is in AGENTS.md and CANONICAL.md, deploy-and-verify-live is the pattern recorded in DIARY.md and `docs/controlfiles/failures.md`.)

What counts as verification evidence: the commit SHA, the deployed state (e.g. the `/opt/mem20` checkout at that SHA, service restarted), and the live check output (e.g. the `tools/list` count, the tool call result, the test tally). Report all three, or say plainly which leg is still missing. "Done except deployment" is not done — it is two-thirds of done, and it must be labelled that way.

UNVERIFIED from this session: I did not check the live jnet1 server's current state (which SHA `/opt/mem20` is at, whether the service is up) — that was outside this read-only writing task, and no live-server claim in this section rests on it.

---

## Section 2 — THE TOOLS

The complete inventory of what mem20 can actually do, verified against the live
MCP surface on 2026-11-29. Every tool name in this section was generated from
the live `tools/list` response and the AST catalog — none was hand-typed, and
no tool is listed here that the running server does not serve.

## What "exists" means in this manual

**Jesse's ruling, Nov 29, 2026: the 555-name list in
`~/workspace/your_files/mem20-z-folders-scan.md` is the SOURCE OF TRUTH for
whether a Z-Corps exists. A subsystem exists if and only if its name is on that
list.** No SITEMAP.md, README, or other document is used as existence proof
anywhere in this section: if a doc claims a subsystem that is not on the list,
this manual says it does not exist (on this machine).

The list itself, as parsed for this section: 1,965 scanned paths, 555 unique
`mem20*` folder names. Of those 555, **267 names contain `__` and are
composite/derived entries (absorbed-pair folders such as
`mem20assistz__mem20selfhealingplansz`), not standalone corps** — they stay in
the source of truth but are never listed as corps. That leaves **288 standalone
corps names**. The only name on the list whose on-disk spelling is not all
lowercase is `mem20AIonbordz` (capital `AI`).

Two different kinds of "exists" are kept apart in this section, and confusing
them is the most common way to get mem20 wrong:

- **A live MCP domain** exists because the running server serves its tools
  (proven by `tools/list`). This section's inventory is exactly that set:
  **546 tools across 138 domains**.
- **A Z-Corps** exists because its name is on the 555-name list. Only 94 of
  the 138 live domains are corps names; the other 44 are functional groupings
  (memory, cognitive, world, …) that group tools without being corps. A corps
  can exist on disk and still have **no** live tools — 194 of them do, and they
  are listed separately below as *not usable as tools*, not in the inventory.

## The surface at a glance

- **546 tools, 138 domains, 139 tool-module files**
  (`mcp/tools/*.py`), verified live 2026-11-29 (see Verification Log). The
  counts agree exactly across all three sources: the live `tools/list`
  response, `docs/surface.json`, and the AST catalog
  (`web/src/data/tools.json`). No discrepancy was found between them.
- **Largest domains:** memory (55); cognitive (19); mem20schoolz (19); world (14); versioncontrol (11); cloudservice (10); database (10); filesystem (10); lie (10); productivity (10).
- **Modules behind the domains:** 139 files — 4 live outside
  `mcp/tools/` (`mcp/memory_tools.py`, `mcp/cognitive_tools.py`,
  `mcp/roadmap_tools.py`, `mcp/server.py`); the rest are in `mcp/tools/`.
- **How to call any tool:** one MCP `tools/call` to the mem20 MCP server,
  using the tool's exact name. There is no other access path. Tool names are
  case-sensitive and must match exactly — do not guess a name from a domain;
  copy it from the list under its domain. Re-check the surface with
  `tools/list` if a call fails: the surface changes, and this section is a
  snapshot dated 2026-11-29, not a promise.
- **Do not infer a tool's domain from its name prefix.** Prefixes overlap:
  `memory_*` tools belong to both the `memory` domain (55) and the
  `memory_engine` domain (6); `fs_*` to both `filesystem` and `integration`;
  `vcs_*` to both `versioncontrol` and `rm239`. Domain assignment in this
  section comes from the AST catalog's per-tool domain field, not from
  prefix matching.

## How to read an entry

Domains are alphabetical. Each entry gives the domain name, its live tool
count, a one-line description, the module file(s) that declare it, and the
exact MCP tool names in that domain. Descriptions come only from the domain's
own code — its tools-module docstring or its subsystem `domain.py`. Where the
code carries no description, the entry says so outright
(`no verified description in code`) instead of inventing one. 76 of the 138
domains have no verified description in code (see "Description gaps" below);
that is a documentation gap in the repo, not a gap in this manual.

## Inventory — all 138 domains

### `a2a` — 5 tools

- **What it does:** A2A Tools Mixin for mem20 MCP Server
- **Module(s):** `mcp/tools/a2a_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (5):** `a2a_call`, `a2a_discover`, `a2a_history`, `a2a_list`, `a2a_orchestrate`

### `agentz` — 4 tools

- **What it does:** The agent platform's grounded turn surface.
- **Module(s):** `mcp/tools/agentz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (4):** `agentz_ground`, `agentz_review`, `agentz_run`, `agentz_status`

### `blender` — 7 tools

- **What it does:** OPTIONAL Blender integration (shipped as a separate, pluggable module).
- **Module(s):** `mcp/tools/blender_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (7):** `blender_add_material`, `blender_clear_scene`, `blender_create_object`, `blender_export_glb`, `blender_render`, `blender_run_bpy`, `blender_set_camera`

### `braid` — 9 tools

- **What it does:** Braid ledger tools — signed, proven, content-addressed commits + intent strand.
- **Module(s):** `mcp/tools/braid_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (9):** `braid_hash`, `braid_head`, `braid_intent_submit`, `braid_intent_view`, `braid_prove`, `braid_read`, `braid_sign`, `braid_status`, `braid_write`

### `cloudservice` — 10 tools

- **What it does:** Cloud Service Tools Mixin for mem20 MCP Server.
- **Module(s):** `mcp/tools/cloudservice_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (10):** `cloud_aws_ec2`, `cloud_aws_lambda`, `cloud_aws_s3`, `cloud_azure_blob`, `cloud_cloudflare_worker`, `cloud_digitalocean_droplet`, `cloud_docker`, `cloud_gcp_storage`, `cloud_heroku`, `cloud_k8s`

### `cloudstorage` — 8 tools

- **What it does:** Cloud Storage Tools Mixin for mem20 MCP Server.
- **Module(s):** `mcp/tools/cloudstorage_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (8):** `cloudstorage_copy`, `cloudstorage_delete`, `cloudstorage_download`, `cloudstorage_list`, `cloudstorage_metadata`, `cloudstorage_presigned_url`, `cloudstorage_sync`, `cloudstorage_upload`

### `cognitive` — 19 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/cognitive_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (19):** `cog_chain`, `cog_plan`, `cog_process`, `cog_reason`, `cog_reflect`, `cog_working_memory`, `corrigibility_capability_tier`, `corrigibility_shutdown`, `imagination_concept`, `imagination_counterfactual`, `imagination_critique`, `imagination_dream`, `imagination_model`, `imagination_prototype`, `imagination_recombine`, `imagination_simulate`, `imagination_visualize`, `theory_of_mind_perspective`, `theory_of_mind_simulate`

### `communication` — 9 tools

- **What it does:** Communication Tools Mixin for mem20 MCP Server.
- **Module(s):** `mcp/tools/communication_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (9):** `comm_calendar_invite`, `comm_contact_manage`, `comm_discord_message`, `comm_push_notify`, `comm_read_email`, `comm_send_email`, `comm_slack_message`, `comm_sms_send`, `comm_telegram_message`

### `corez` — 4 tools

- **What it does:** mem20corez tools for the mem20 MCP server.
- **Module(s):** `mcp/tools/corez_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (4):** `corez_evaluate`, `corez_infer`, `corez_quantize`, `corez_wiring`

### `crewz` — 4 tools

- **What it does:** The crew governance surface.
- **Module(s):** `mcp/tools/crewz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (4):** `crewz_govern`, `crewz_ground`, `crewz_guard`, `crewz_status`

### `database` — 10 tools

- **What it does:** Database Tools Mixin for mem20 MCP Server.
- **Module(s):** `mcp/tools/database_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (10):** `db_backup`, `db_create_table`, `db_delete`, `db_insert`, `db_list_tables`, `db_mongo_find`, `db_query`, `db_redis_command`, `db_schema`, `db_update`

### `design` — 8 tools

- **What it does:** Design Tools Mixin for mem20 MCP Server.
- **Module(s):** `mcp/tools/design_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (8):** `design_asset_optimize`, `design_color_palette`, `design_figma`, `design_image_edit`, `design_image_generate`, `design_svg_generate`, `design_typography`, `design_ui_component`

### `dev` — 9 tools

- **What it does:** Development Tools Mixin for mem20 MCP Server
- **Module(s):** `mcp/tools/dev_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (9):** `dev_api_test`, `dev_dependency_analyze`, `dev_execute_bash`, `dev_execute_js`, `dev_execute_python`, `dev_format_python`, `dev_lint_python`, `dev_run_tests`, `dev_search_code`

### `dreamz` — 4 tools

- **What it does:** The dream promotion gate.
- **Module(s):** `mcp/tools/dreamz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (4):** `dreamz_estate`, `dreamz_gate`, `dreamz_ground`, `dreamz_status`

### `edgefleet` — 8 tools

- **What it does:** Capability-aware fleet control surface.
- **Module(s):** `mcp/tools/edgefleet_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (8):** `edgefleet_dispatch`, `edgefleet_doctor`, `edgefleet_node_register`, `edgefleet_nodes_list`, `edgefleet_predict`, `edgefleet_simulate`, `edgefleet_status`, `edgefleet_workload_submit`

### `eventstream` — 5 tools

- **What it does:** MCP tools for the event stream superhighway.
- **Module(s):** `mcp/tools/eventstream_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (5):** `stream_publish`, `stream_recall`, `stream_report`, `stream_search`, `stream_verify`

### `filesystem` — 10 tools

- **What it does:** Filesystem Tools Mixin for mem20 MCP Server.
- **Module(s):** `mcp/tools/filesystem_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (10):** `fs_archive_create`, `fs_archive_extract`, `fs_diff`, `fs_disk_usage`, `fs_metadata`, `fs_permissions`, `fs_read_advanced`, `fs_search`, `fs_watch`, `fs_write_advanced`

### `finance` — 8 tools

- **What it does:** Finance Tools Mixin for mem20 MCP Server.
- **Module(s):** `mcp/tools/finance_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (8):** `fin_budget`, `fin_crypto_price`, `fin_expense_track`, `fin_financial_news`, `fin_invoice`, `fin_portfolio`, `fin_stock_quote`, `fin_tax_calc`

### `integration` — 3 tools

- **What it does:** General filesystem integration + the BLANK TEMPLATE module for new optional integrations.
- **Module(s):** `mcp/tools/integration_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (3):** `fs_list`, `fs_read`, `fs_write`

### `irc` — 5 tools

- **What it does:** IRC room tools for agents — join the #mem20 channel, read it, speak in it.
- **Module(s):** `mcp/tools/irc_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (5):** `irc_join`, `irc_read`, `irc_say`, `irc_status`, `irc_who`

### `job` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/server.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `job_status`, `job_wait`

### `kilnz` — 4 tools

- **What it does:** The asset build gate.
- **Module(s):** `mcp/tools/kilnz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (4):** `kilnz_budget`, `kilnz_gate`, `kilnz_ground`, `kilnz_status`

### `lattice` — 5 tools

- **What it does:** MCP tools for the cross-runtime event lattice.
- **Module(s):** `mcp/tools/lattice_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (5):** `lattice_emit`, `lattice_recall`, `lattice_report`, `lattice_search`, `lattice_verify`

### `lie` — 10 tools

- **What it does:** Live behavioural-signal sessions.
- **Module(s):** `mcp/tools/lie_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (10):** `lie_acknowledge_cue`, `lie_dual_acknowledge`, `lie_feed_audio`, `lie_feed_transcript`, `lie_get_cues`, `lie_list_sessions`, `lie_seal_session`, `lie_set_baseline`, `lie_start_session`, `lie_status`

### `marketing` — 9 tools

- **What it does:** Marketing Tools Mixin for mem20 MCP Server.
- **Module(s):** `mcp/tools/marketing_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (9):** `mkt_ab_test`, `mkt_analytics`, `mkt_competitor_analysis`, `mkt_content_generate`, `mkt_email_campaign`, `mkt_hashtag_research`, `mkt_seo_analyze`, `mkt_social_analytics`, `mkt_social_post`

### `mem20alternativedatabaseplaygroundz` — 1 tool

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20alternativedatabaseplaygroundz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (1):** `alternativedatabaseplaygroundz_status`

### `mem20ambientdevicecompanionz` — 1 tool

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20ambientdevicecompanionz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (1):** `ambientdevicecompanionz_status`

### `mem20ambientteamradioz` — 1 tool

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20ambientteamradioz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (1):** `ambientteamradioz_status`

### `mem20architecturesimulationsandboxz` — 1 tool

- **What it does:** Architecture simulation sandbox: load testing, topology, scaling.
- **Module(s):** `mcp/tools/mem20architecturesimulationsandboxz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (1):** `architecturesimulationsandboxz_status`

### `mem20assetremixstudioz` — 1 tool

- **What it does:** Asset remix studio: combine, transform, and export assets.
- **Module(s):** `mcp/tools/mem20assetremixstudioz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (1):** `assetremixstudioz_status`

### `mem20assistz` — 2 tools

- **What it does:** Crew-runtime integration context for mem20assistz.
- **Module(s):** `mcp/tools/mem20assistz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `mem20assistz_doctor`, `mem20assistz_status`

### `mem20asynccollaborationcapsulesz` — 1 tool

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20asynccollaborationcapsulesz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (1):** `asynccollaborationcapsulesz_status`

### `mem20audiovoiceandmusicpipelinez` — 4 tools

- **What it does:** Audio/voice/music pipeline surface.
- **Module(s):** `mcp/tools/mem20audiovoiceandmusicpipelinez_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (4):** `audiovoiceandmusicpipelinez_doctor`, `audiovoiceandmusicpipelinez_master`, `audiovoiceandmusicpipelinez_mix`, `audiovoiceandmusicpipelinez_status`

### `mem20autonomousdealdeskz` — 3 tools

- **What it does:** Autonomous deal desk surface.
- **Module(s):** `mcp/tools/mem20autonomousdealdeskz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (3):** `autonomousdealdeskz_doctor`, `autonomousdealdeskz_price`, `autonomousdealdeskz_status`

### `mem20autonomousmicrosaasfoundryz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20autonomousmicrosaasfoundryz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `autonomousmicrosaasfoundryz_doctor`, `autonomousmicrosaasfoundryz_status`

### `mem20autonomousrecoverydirectorz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20autonomousrecoverydirectorz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `autonomousrecoverydirectorz_doctor`, `autonomousrecoverydirectorz_status`

### `mem20autonomoussaleslaboratoryz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20autonomoussaleslaboratoryz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `autonomoussaleslaboratoryz_doctor`, `autonomoussaleslaboratoryz_status`

### `mem20autonomoussoftwarefoundryz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20autonomoussoftwarefoundryz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `autonomoussoftwarefoundryz_doctor`, `autonomoussoftwarefoundryz_status`

### `mem20autonomoustrafficcontrollerz` — 1 tool

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20autonomoustrafficcontrollerz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (1):** `autonomoustrafficcontrollerz_status`

### `mem20autonomousworkcellsz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20autonomousworkcellsz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `autonomousworkcellsz_doctor`, `autonomousworkcellsz_status`

### `mem20batteryawareagentschedulerz` — 1 tool

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20batteryawareagentschedulerz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (1):** `batteryawareagentschedulerz_status`

### `mem20businessmodelsimulatorz` — 2 tools

- **What it does:** Business model simulator: revenue, costs, margins, scenarios, and estate report.
- **Module(s):** `mcp/tools/mem20businessmodelsimulatorz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `businessmodelsimulatorz_doctor`, `businessmodelsimulatorz_status`

### `mem20causalroutingbrainz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20causalroutingbrainz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `causalroutingbrainz_doctor`, `causalroutingbrainz_status`

### `mem20collectivemodelintelligencez` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20collectivemodelintelligencez_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `collectivemodelintelligencez_doctor`, `collectivemodelintelligencez_status`

### `mem20communitychallengeenginez` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20communitychallengeenginez_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `communitychallengeenginez_doctor`, `communitychallengeenginez_status`

### `mem20compoundingproductecosystemz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20compoundingproductecosystemz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `compoundingproductecosystemz_doctor`, `compoundingproductecosystemz_status`

### `mem20contextcompressionforgez` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20contextcompressionforgez_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `contextcompressionforgez_doctor`, `contextcompressionforgez_status`

### `mem20counterfactualmemorysimulatorz` — 7 tools

- **What it does:** mem20simz MCP tools: counterfactual memory simulator (pure what-if ops).
- **Module(s):** `mcp/tools/mem20counterfactualmemorysimulatorz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (7):** `counterfactualmemorysimulatorz_branch`, `counterfactualmemorysimulatorz_compare`, `counterfactualmemorysimulatorz_counterfactual`, `counterfactualmemorysimulatorz_doctor`, `counterfactualmemorysimulatorz_outcome_probability`, `counterfactualmemorysimulatorz_replay`, `counterfactualmemorysimulatorz_status`

### `mem20crdtcollaborationenginez` — 1 tool

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20crdtcollaborationenginez_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (1):** `crdtcollaborationenginez_status`

### `mem20crossplatformmicrokernelz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20crossplatformmicrokernelz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `crossplatformmicrokernelz_doctor`, `crossplatformmicrokernelz_status`

### `mem20crossproductloyaltygraphz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20crossproductloyaltygraphz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `crossproductloyaltygraphz_doctor`, `crossproductloyaltygraphz_status`

### `mem20customerdigitaltwinlabz` — 2 tools

- **What it does:** Customer digital twin lab: profile, behavior sim, prediction, with estate report.
- **Module(s):** `mcp/tools/mem20customerdigitaltwinlabz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `customerdigitaltwinlabz_doctor`, `customerdigitaltwinlabz_status`

### `mem20customerlifecycleenginez` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20customerlifecycleenginez_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `customerlifecycleenginez_doctor`, `customerlifecycleenginez_status`

### `mem20datalocalityoptimizerz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20datalocalityoptimizerz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `datalocalityoptimizerz_doctor`, `datalocalityoptimizerz_status`

### `mem20deterministicconfigurationgraphz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20deterministicconfigurationgraphz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `deterministicconfigurationgraphz_doctor`, `deterministicconfigurationgraphz_status`

### `mem20devicecapabilitycompilerz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20devicecapabilitycompilerz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `devicecapabilitycompilerz_doctor`, `devicecapabilitycompilerz_status`

### `mem20dynamicnarrativeenginez` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20dynamicnarrativeenginez_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `dynamicnarrativeenginez_doctor`, `dynamicnarrativeenginez_status`

### `mem20dynamicphasereplannerz` — 1 tool

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20dynamicphasereplannerz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (1):** `dynamicphasereplannerz_status`

### `mem20dynamicquestrewardcomposerz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20dynamicquestrewardcomposerz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `dynamicquestrewardcomposerz_doctor`, `dynamicquestrewardcomposerz_status`

### `mem20dynamicskillgraphz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20dynamicskillgraphz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `dynamicskillgraphz_doctor`, `dynamicskillgraphz_status`

### `mem20episodicmemorygraphz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20episodicmemorygraphz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `episodicmemorygraphz_doctor`, `episodicmemorygraphz_status`

### `mem20faultcontainmentcellsz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20faultcontainmentcellsz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `faultcontainmentcellsz_doctor`, `faultcontainmentcellsz_status`

### `mem20memorytimemachinez` — 3 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20memorytimemachinez_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (3):** `memorytimemachinez_as_of`, `memorytimemachinez_doctor`, `memorytimemachinez_status`

### `mem20milestoneriskpredictorz` — 1 tool

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20milestoneriskpredictorz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (1):** `milestoneriskpredictorz_status`

### `mem20offerassemblyfabricz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20offerassemblyfabricz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `offerassemblyfabricz_doctor`, `offerassemblyfabricz_status`

### `mem20offergenomeenginez` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20offergenomeenginez_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `offergenomeenginez_doctor`, `offergenomeenginez_status`

### `mem20opportunityradarz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20opportunityradarz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `opportunityradarz_doctor`, `opportunityradarz_status`

### `mem20outcomesimulationlabz` — 2 tools

- **What it does:** Outcome simulation lab: Monte Carlo, scenarios, risk (6 peers).
- **Module(s):** `mcp/tools/mem20outcomesimulationlabz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `outcomesimulationlabz_doctor`, `outcomesimulationlabz_status`

### `mem20personalautomationcanvasz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20personalautomationcanvasz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `personalautomationcanvasz_doctor`, `personalautomationcanvasz_status`

### `mem20personalcognitivesearchz` — 4 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20personalcognitivesearchz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (4):** `personalcognitivesearchz_doctor`, `personalcognitivesearchz_health`, `personalcognitivesearchz_search`, `personalcognitivesearchz_status`

### `mem20personalmodelevolutionz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20personalmodelevolutionz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `personalmodelevolutionz_doctor`, `personalmodelevolutionz_status`

### `mem20personalworkflowtwinz` — 2 tools

- **What it does:** Personal workflow twin: mirror user workflows, suggest improvements (6 peers).
- **Module(s):** `mcp/tools/mem20personalworkflowtwinz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `personalworkflowtwinz_doctor`, `personalworkflowtwinz_status`

### `mem20pipelinez` — 2 tools

- **What it does:** Domain for mem20pipez crew runtime (6 peers).
- **Module(s):** `mcp/tools/mem20pipelinez_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `pipelinez_doctor`, `pipelinez_status`

### `mem20planetarybatchfabricz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20planetarybatchfabricz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `planetarybatchfabricz_doctor`, `planetarybatchfabricz_status`

### `mem20playermotivationtwinz` — 2 tools

- **What it does:** Player motivation twin: model player motivation over time, with estate report.
- **Module(s):** `mcp/tools/mem20playermotivationtwinz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `playermotivationtwinz_doctor`, `playermotivationtwinz_status`

### `mem20predictiverecallenginez` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20predictiverecallenginez_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `predictiverecallenginez_doctor`, `predictiverecallenginez_status`

### `mem20prioritycollisionresolverz` — 1 tool

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20prioritycollisionresolverz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (1):** `prioritycollisionresolverz_status`

### `mem20productionplanningandtaskorchestrationpipelinez` — 2 tools

- **What it does:** Production planning and task orchestration pipeline, with estate report.
- **Module(s):** `mcp/tools/mem20productionplanningandtaskorchestrationpipelinez_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `productionplanningandtaskorchestrationpipelinez_doctor`, `productionplanningandtaskorchestrationpipelinez_status`

### `mem20productledgrowthsimulatorz` — 2 tools

- **What it does:** Product-led growth simulator: funnels, virality, retention, with estate report.
- **Module(s):** `mcp/tools/mem20productledgrowthsimulatorz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `productledgrowthsimulatorz_doctor`, `productledgrowthsimulatorz_status`

### `mem20protocolautodiscoveryenginez` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20protocolautodiscoveryenginez_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `protocolautodiscoveryenginez_doctor`, `protocolautodiscoveryenginez_status`

### `mem20realitytosoftwarecompilerz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20realitytosoftwarecompilerz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `realitytosoftwarecompilerz_doctor`, `realitytosoftwarecompilerz_status`

### `mem20realtimebusinesstwinz` — 2 tools

- **What it does:** Real-time business twin: live KPIs, scenarios, alerts, with estate report.
- **Module(s):** `mcp/tools/mem20realtimebusinesstwinz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `realtimebusinesstwinz_doctor`, `realtimebusinesstwinz_status`

### `mem20realtimeeventautopilotz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20realtimeeventautopilotz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `realtimeeventautopilotz_doctor`, `realtimeeventautopilotz_status`

### `mem20realtimeteampresencez` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20realtimeteampresencez_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `realtimeteampresencez_doctor`, `realtimeteampresencez_status`

### `mem20realworldimpactrewardsz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20realworldimpactrewardsz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `realworldimpactrewardsz_doctor`, `realworldimpactrewardsz_status`

### `mem20remoteexperimentlabz` — 2 tools

- **What it does:** Remote experiment lab: run experiments on remote nodes, with estate report.
- **Module(s):** `mcp/tools/mem20remoteexperimentlabz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `remoteexperimentlabz_doctor`, `remoteexperimentlabz_status`

### `mem20resourceexchangemarketz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20resourceexchangemarketz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `resourceexchangemarketz_doctor`, `resourceexchangemarketz_status`

### `mem20revenueleakhunterz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20revenueleakhunterz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `revenueleakhunterz_doctor`, `revenueleakhunterz_status`

### `mem20rewardforgez` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20rewardforgez_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `rewardforgez_doctor`, `rewardforgez_status`

### `mem20rigginganimationandmotionpipelinez` — 2 tools

- **What it does:** Rigging, animation and motion pipeline, with estate report.
- **Module(s):** `mcp/tools/mem20rigginganimationandmotionpipelinez_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `rigginganimationandmotionpipelinez_doctor`, `rigginganimationandmotionpipelinez_status`

### `mem20roamingworkloadschedulerz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20roamingworkloadschedulerz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `roamingworkloadschedulerz_doctor`, `roamingworkloadschedulerz_status`

### `mem20runtimecompatibilityenginez` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20runtimecompatibilityenginez_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `runtimecompatibilityenginez_doctor`, `runtimecompatibilityenginez_status`

### `mem20runtimepromptoptimizerz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20runtimepromptoptimizerz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `runtimepromptoptimizerz_doctor`, `runtimepromptoptimizerz_status`

### `mem20schoolz` — 19 tools

- **What it does:** Training, certification, apprenticeship.
- **Module(s):** `mcp/tools/mem20schoolz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (19):** `mem20schoolz_create_course`, `mem20schoolz_create_exam`, `mem20schoolz_create_learning_path`, `mem20schoolz_doctor`, `mem20schoolz_evaluate_task`, `mem20schoolz_get_lesson`, `mem20schoolz_issue_credential`, `mem20schoolz_list_courses`, `mem20schoolz_list_exams`, `mem20schoolz_log_session`, `mem20schoolz_mentor_match`, `mem20schoolz_mentorship_hours`, `mem20schoolz_progression_plan`, `mem20schoolz_register_mentor`, `mem20schoolz_skill_level`, `mem20schoolz_status`, `mem20schoolz_take_exam`, `mem20schoolz_track_progress`, `mem20schoolz_verify_credential`

### `mem20secretslessworkloadidentityz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20secretslessworkloadidentityz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `secretslessworkloadidentityz_doctor`, `secretslessworkloadidentityz_status`

### `mem20securecomputecapsulesz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20securecomputecapsulesz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `securecomputecapsulesz_doctor`, `securecomputecapsulesz_status`

### `mem20selfhealingplansz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20selfhealingplansz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `selfhealingplansz_doctor`, `selfhealingplansz_status`

### `mem20selfoptimizingkernelz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20selfoptimizingkernelz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `selfoptimizingkernelz_doctor`, `selfoptimizingkernelz_status`

### `mem20selftuningresourcegovernorz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20selftuningresourcegovernorz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `selftuningresourcegovernorz_doctor`, `selftuningresourcegovernorz_status`

### `mem20selfz` — 2 tools

- **What it does:** mem20selfz domain: self-model integration with 6 peers.
- **Module(s):** `mcp/tools/mem20selfz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `selfz_doctor`, `selfz_status`

### `mem20sensorymemoryingestz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20sensorymemoryingestz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `sensorymemoryingestz_doctor`, `sensorymemoryingestz_status`

### `mem20servicebundlingenginez` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20servicebundlingenginez_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `servicebundlingenginez_doctor`, `servicebundlingenginez_status`

### `mem20simz` — 2 tools

- **What it does:** mem20simz domain: simulator runtime integration with 6 peers.
- **Module(s):** `mcp/tools/mem20simz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `simz_doctor`, `simz_status`

### `mem20skillbasedprogressionbrainz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20skillbasedprogressionbrainz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `skillbasedprogressionbrainz_doctor`, `skillbasedprogressionbrainz_status`

### `mem20skillmemorytransferz` — 7 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20skillmemorytransferz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (7):** `skillmemorytransferz_doctor`, `skillmemorytransferz_export`, `skillmemorytransferz_health`, `skillmemorytransferz_import`, `skillmemorytransferz_list`, `skillmemorytransferz_status`, `skillmemorytransferz_transfer`

### `mem20spatialcommanduniversez` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20spatialcommanduniversez_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `spatialcommanduniversez_doctor`, `spatialcommanduniversez_status`

### `mem20specialistmodelforgez` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20specialistmodelforgez_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `specialistmodelforgez_doctor`, `specialistmodelforgez_status`

### `mem20speculativeworkflowenginez` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20speculativeworkflowenginez_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `speculativeworkflowenginez_doctor`, `speculativeworkflowenginez_status`

### `mem20studioz` — 2 tools

- **What it does:** mem20studioz domain: studio runtime with 6 peers.
- **Module(s):** `mcp/tools/mem20studioz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `studioz_doctor`, `studioz_status`

### `mem20styleguideagentz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20styleguideagentz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `styleguideagentz_doctor`, `styleguideagentz_status`

### `mem20syntheticevaluatorarenaz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20syntheticevaluatorarenaz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `syntheticevaluatorarenaz_doctor`, `syntheticevaluatorarenaz_status`

### `mem20twinz` — 2 tools

- **What it does:** mem20twinz domain: twin runtime with 6 peers.
- **Module(s):** `mcp/tools/mem20twinz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `twinz_doctor`, `twinz_status`

### `mem20uniteconomicsautopilotz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20uniteconomicsautopilotz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `uniteconomicsautopilotz_doctor`, `uniteconomicsautopilotz_status`

### `mem20universalhealthnervoussystemz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20universalhealthnervoussystemz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `universalhealthnervoussystemz_doctor`, `universalhealthnervoussystemz_status`

### `mem20universalintegrationcompilerz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20universalintegrationcompilerz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `universalintegrationcompilerz_doctor`, `universalintegrationcompilerz_status`

### `mem20visualagentblackboardz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20visualagentblackboardz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `visualagentblackboardz_doctor`, `visualagentblackboardz_status`

### `mem20visualdataflowcomposerz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20visualdataflowcomposerz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `visualdataflowcomposerz_doctor`, `visualdataflowcomposerz_status`

### `mem20zerodowntimemigrationbrainz` — 1 tool

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20zerodowntimemigrationbrainz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (1):** `zerodowntimemigrationbrainz_status`

### `mem20zerotouchnodeswarmz` — 2 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/mem20zerotouchnodeswarmz_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `zerotouchnodeswarmz_doctor`, `zerotouchnodeswarmz_status`

### `memory` — 55 tools

- **What it does:** Enhanced Memory Tools Mixin for mem20 MCP Server.
- **Module(s):** `mcp/memory_tools.py`, `mcp/tools/enhanced_memory_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (55):** `memory_assess_confidence`, `memory_audit_contamination`, `memory_auto_consolidate`, `memory_backfill_labels`, `memory_cluster`, `memory_consolidate`, `memory_context_window`, `memory_contradict`, `memory_decay`, `memory_deduplicate`, `memory_detect_gaps`, `memory_entity_extract`, `memory_epistemic_veto`, `memory_export`, `memory_feedback`, `memory_get_pinned_block`, `memory_graph_traverse`, `memory_import`, `memory_index_health`, `memory_ingest_audio`, `memory_ingest_code`, `memory_ingest_image`, `memory_ingest_pdf`, `memory_label_coverage`, `memory_list_pinned_blocks`, `memory_list_simulated`, `memory_mood_tag`, `memory_namespace_create`, `memory_namespace_list`, `memory_pin_block`, `memory_probe`, `memory_promote`, `memory_quarantine_simulated`, `memory_reason`, `memory_recall`, `memory_recall_graph`, `memory_recall_hybrid`, `memory_recall_semantic`, `memory_reinforce`, `memory_related`, `memory_scan_pii`, `memory_self_audit`, `memory_set_epistemic_status`, `memory_shared_recall`, `memory_shared_store`, `memory_simulate_store`, `memory_stats`, `memory_status`, `memory_store`, `memory_timeline`, `memory_triggers`, `memory_unpin_block`, `self_model_create`, `self_model_get`, `self_model_reflect`

### `memory_engine` — 6 tools

- **What it does:** Memory Engine 4.0 substrate tools for the mem20 MCP server.
- **Module(s):** `mcp/tools/memory_engine_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (6):** `memory_engine_guard`, `memory_engine_health`, `memory_engine_namespace`, `memory_engine_recall`, `memory_engine_subsystem`, `memory_engine_veto`

### `ops` — 3 tools

- **What it does:** mem20ops tools for the mem20 MCP server.
- **Module(s):** `mcp/tools/ops_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (3):** `ops_cli_audit`, `ops_registry`, `ops_wiring`

### `procedural` — 6 tools

- **What it does:** Procedural Tools Mixin for mem20 MCP Server
- **Module(s):** `mcp/tools/procedural_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (6):** `procedural_add_skill`, `procedural_execute_skill`, `procedural_find_skills`, `procedural_get_skill`, `procedural_learn`, `procedural_list_skills`

### `productivity` — 10 tools

- **What it does:** Productivity Tools Mixin for mem20 MCP Server
- **Module(s):** `mcp/tools/productivity_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (10):** `prod_goal_set`, `prod_habit_track`, `prod_meeting_notes`, `prod_note_create`, `prod_note_search`, `prod_project_create`, `prod_task_create`, `prod_task_list`, `prod_task_update`, `prod_time_track`

### `rm052` — 1 tool

- **What it does:** RM-052 reversible execution graph tools for the mem20 MCP server.
- **Module(s):** `mcp/tools/rm052_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (1):** `graph_execute_reversible_plan`

### `rm239` — 1 tool

- **What it does:** RM-239 large-asset release audit tools for the mem20 MCP server.
- **Module(s):** `mcp/tools/rm239_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (1):** `vcs_asset_release_audit`

### `roadmap` — 4 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/roadmap_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (4):** `roadmap_create`, `roadmap_get`, `roadmap_list`, `roadmap_update_phase`

### `search` — 7 tools

- **What it does:** Search Tools Mixin for mem20 MCP Server.
- **Module(s):** `mcp/tools/search_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (7):** `search_academic`, `search_code`, `search_images`, `search_knowledge_base`, `search_local`, `search_news`, `search_web`

### `shapeshift` — 3 tools

- **What it does:** API shape-shifting gateway tools - translate a payload between API shapes.
- **Module(s):** `mcp/tools/shapeshift_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (3):** `gateway_admission`, `gateway_provenance`, `gateway_translate`

### `temporal` — 5 tools

- **What it does:** MCP tools for the bi-temporal store (mem20temporaldatabasefabricz).
- **Module(s):** `mcp/tools/temporal_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (5):** `temporal_doctor`, `temporal_get`, `temporal_ingest`, `temporal_put`, `temporal_slices`

### `thought_process` — 9 tools

- **What it does:** Thought Process Tools for mem20 MCP Server
- **Module(s):** `mcp/tools/thought_process.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (9):** `beam_search`, `cognitive_substrate`, `get_cognitive_tree_state`, `least_to_most`, `react_reason`, `reflexion`, `tot_diagnose`, `tot_modeling`, `tot_reason`

### `toolchest` — 2 tools

- **What it does:** Toolchest tools for the mem20 MCP server.
- **Module(s):** `mcp/tools/toolchest_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (2):** `toolchest_inventory`, `toolchest_wiring`

### `unity` — 5 tools

- **What it does:** OPTIONAL Unity integration (shipped as a separate, pluggable module).
- **Module(s):** `mcp/tools/unity_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (5):** `unity_build_project`, `unity_create_script`, `unity_generate_asmdef`, `unity_run_test`, `unity_validate_project`

### `verify` — 4 tools

- **What it does:** mem20verify tools for the mem20 MCP server.
- **Module(s):** `mcp/tools/verify_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (4):** `verify_drift`, `verify_lint`, `verify_tests`, `verify_wiring`

### `versioncontrol` — 11 tools

- **What it does:** Version Control Tools Mixin for mem20 MCP Server.
- **Module(s):** `mcp/tools/versioncontrol_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (11):** `vcs_git_blame`, `vcs_git_branch`, `vcs_git_commit`, `vcs_git_diff`, `vcs_git_log`, `vcs_git_remote`, `vcs_git_stash`, `vcs_git_status`, `vcs_git_tag`, `vcs_github_issue`, `vcs_github_pr`

### `webhook` — 5 tools

- **What it does:** MCP tools for the webhook supernetwork (mem20webhooksupernetworkz).
- **Module(s):** `mcp/tools/webhook_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (5):** `webhook_deliver`, `webhook_doctor`, `webhook_replay`, `webhook_route_capabilities`, `webhook_verify`

### `webscraping` — 8 tools

- **What it does:** Web Scraping Tools Mixin for mem20 MCP Server.
- **Module(s):** `mcp/tools/webscraping_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (8):** `scrape_api`, `scrape_dynamic`, `scrape_forms`, `scrape_page`, `scrape_rss`, `scrape_sitemap`, `scrape_structured`, `scrape_submit_form`

### `world` — 14 tools

- **What it does:** no verified description in code
- **Module(s):** `mcp/tools/world_tools.py`
- **Access:** MCP `tools/call` on the mem20 MCP server — call by exact tool name.
- **Tools (14):** `affective_add_goal`, `affective_evaluate`, `affective_get_state`, `affective_set_emotion`, `affective_set_value`, `affective_update_preference`, `world_model_add_rule`, `world_model_add_variable`, `world_model_get_state`, `world_model_predict`, `world_model_record_prediction`, `world_model_reset`, `world_model_resolve_prediction`, `world_model_simulate`

## Subsystems that exist but are NOT on the live MCP surface

The following names are on the 555-name source-of-truth list, so the subsystems
exist on disk — but they have **no live MCP tools** and are **not usable as
tools**. Do not call them, do not present them to a user as things mem20 can
do, and do not write a tool name for one by guessing from its subsystem name.
There are 194 such standalone corps (of 288 standalone names on the list; the
other 94 are the live `mem20*` domains inventoried above). The 267 `__`
composite entries are not listed here: per the ruling they are derived entries,
not standalone corps.

### Top-level subsystem dirs in `~/workspace/mem20` with no live tools (51)

These are first-class repo directories. Their absence from the surface is the
most likely to surprise a new hire — the code is right there, but no MCP tool
reaches it.

`mem20adaptz`, `mem20agentz`, `mem20aionbordz`, `mem20autouez`, `mem20autoz`, `mem20benchmarkz`, `mem20biz`, `mem20botz`, `mem20boxz`, `mem20cliz`, `mem20controlz`, `mem20corez`, `mem20crewz`, `mem20cviz`, `mem20dreamz`, `mem20enginez`, `mem20fabricz`, `mem20facez`, `mem20factoryz`, `mem20famz`, `mem20gamez`, `mem20googlez`, `mem20graphz`, `mem20greenz`, `mem20ircz`, `mem20kanbanz`, `mem20kilnz`, `mem20kimiz`, `mem20labz`, `mem20langz`, `mem20liez`, `mem20meshz`, `mem20mktz`, `mem20ocaskz`, `mem20officez`, `mem20orcaz`, `mem20owebz`, `mem20pipez`, `mem20portalz`, `mem20rpgz`, `mem20secretz`, `mem20sensorz`, `mem20shopz`, `mem20sitemapz`, `mem20teamz`, `mem20ucgz`, `mem20unikitz`, `mem20unitiz`, `mem20wasmz`, `mem20webgpuz`, `mem20yetiz`

### Nested subsystems with no live tools (31)

Children of a parent subsystem — sims, pipes, twins, studios, labs and meshes
(e.g. inside `mem20simz`, `mem20pipez`, `mem20twinz`, `mem20studioz`,
`mem20labz`). They exist as code under their parent; they have no tools of
their own on the surface.

`mem202dand3dartproductionoptimizationpipelinez`, `mem20aigamestudiobuilderz`, `mem20aipipelinecostoptimizerz`, `mem20aiproductionstudiooperatingsystemz`, `mem20assetintakecatalogingandvalidationpipelinez`, `mem20audiencereactionsimulatorz`, `mem20continuouscompatibilitylabz`, `mem20dependencymutationlabz`, `mem20ethicalincentivesimulatorz`, `mem20executabledesignstresslabz`, `mem20executablegameconceptandscopepipelinez`, `mem20executiondigitaltwinz`, `mem20gamebalancesimulatorz`, `mem20gameplaysystemsdataandbalancepipelinez`, `mem20humansatisfactiontwinz`, `mem20integrationdigitaltwinz`, `mem20leveldesignworldbuildingandnavigationpipelinez`, `mem20lifescenariosimulatorz`, `mem20modelgenomelabz`, `mem20narrativedialogueandlocalizationpipelinez`, `mem20neuromorphiceventlabz`, `mem20operationsreplaysimulatorz`, `mem20protocolinventionstudioz`, `mem20realtimestyletransferpipelinez`, `mem20roadmapsimulationtwinz`, `mem20securebuildtodevicepipelinez`, `mem20sensez`, `mem20useracceptancesimulatorz`, `mem20versioncontrollargeassetandrecoverypipelinez`, `mem20webassemblycomponentlabz`, `mem20webgpucomputestudioz`

### Absorbed copies only (`mem20/candy/`) with no live tools (112)

These names occur only as absorbed copies under `mem20/candy/`. A folder's
presence there is inventory, not proof the subsystem works — verify against
its code before writing about it, as with everything else in this manual.

`mem20acquisitionandpartnershipscoutz`, `mem20adversarialqacrewz`, `mem20agentoutputcompilerz`, `mem20ailevelarchitectz`, `mem20antiexploitationrewardshieldz`, `mem20apishapeshiftinggatewayz`, `mem20autogeneratedprototypepathz`, `mem20autonomouscodesurgeonz`, `mem20autonomousreviewswarmz`, `mem20buildsequenceoptimizerz`, `mem20capabilitygapmapperz`, `mem20capabilitymarketplacez`, `mem20chaosnativeapplicationruntimez`, `mem20characterandmascotforgez`, `mem20communitypulseenginez`, `mem20completionconfidenceenginez`, `mem20conflictdeescalationassistantz`, `mem20connectormarketplacez`, `mem20contextawarelearningcoachz`, `mem20continuousimprovementloopz`, `mem20conversationalactiondesktopz`, `mem20creativetrendradarz`, `mem20crossdevicesessioncontinuityz`, `mem20crosslanguagerefactorenginez`, `mem20crossruntimeeventlatticez`, `mem20dailydecisioncopilotz`, `mem20databaseautopilotz`, `mem20demandforecastandcapacitybrainz`, `mem20deviceenrollmentautopilotz`, `mem20edgefleetbrainz`, `mem20edgetocloudintelligencecontinuumz`, `mem20edgetransportfabricz`, `mem20emotionsensitivemessagerouterz`, `mem20energyawarecomputemigrationz`, `mem20energyawarefoundationz`, `mem20eventshaperouterz`, `mem20eventstreamsuperhighwayz`, `mem20executableroadmapcompilerz`, `mem20experiencefrictiondetectorz`, `mem20featuredependencygraphenginez`, `mem20federatedresearchgridz`, `mem20freestackambientcomputingfabricz`, `mem20gameproductioncontrolcenterz`, `mem20generativebrandworldenginez`, `mem20globalcapabilitymarketplacez`, `mem20goaleconomyschedulerz`, `mem20goapagentdesignerz`, `mem20hardwareawareinferencecompilerz`, `mem20hardwaremarketplacez`, `mem20hotswappableservicefoundationz`, `mem20humanagentcoworkcanvasz`, `mem20humancapabilityacceleratorz`, `mem20humancapabilitysuperplatformz`, `mem20instantappsynthesisz`, `mem20intentcompilerz`, `mem20intenttoagentmatchmakerz`, `mem20intenttomissioncompilerz`, `mem20interactivecampaignbuilderz`, `mem20livecodeknowledgegraphz`, `mem20livemodelfusionz`, `mem20liveprojectdemonstrationenginez`, `mem20liveschemamorphingenginez`, `mem20livingagenteconomyz`, `mem20locationawareworkrouterz`, `mem20loreragcontentgeneratorz`, `mem20missionroutingcockpitz`, `mem20mixedinitiativefocusenginez`, `mem20mobileedgeagentruntimez`, `mem20modalitybridgez`, `mem20modelsleepandwakesystemz`, `mem20multibrandswarmz`, `mem20multichannelcommandstreamz`, `mem20multidevicecompletioncheckerz`, `mem20multilingualliveconversationenginez`, `mem20multimodalcreativedirectorz`, `mem20multimodaldatanormalizerz`, `mem20multimodaltaskcapturez`, `mem20multimodalunderstandingcorez`, `mem20multiworldsandboxz`, `mem20musicvisualsynchronizerz`, `mem20offlineappdeliveryz`, `mem20outcomeverificationruntimez`, `mem20parallelworkstreamcomposerz`, `mem20peertopeerappruntimez`, `mem20performanceregressionhunterz`, `mem20personalintelligencecompanionz`, `mem20presenceawarecommunicationshubz`, `mem20privacypreservingdatacapsulesz`, `mem20privatelocalreasoningenginez`, `mem20qualityriskforecasterz`, `mem20quantuminspiredoptimizerz`, `mem20realtimeexecutionmapz`, `mem20relationshipcontextgraphz`, `mem20releasereadinesspredictorz`, `mem20remotedevicerepairz`, `mem20reversibleexecutiongraphz`, `mem20runtimebugpredictionenginez`, `mem20safepatchsynthesisz`, `mem20scopemutationsandboxz`, `mem20selfhealingruntimecivilizationz`, `mem20selfrepairingtestfactoryz`, `mem20semanticobjectgraphz`, `mem20sensorfusiongatewayz`, `mem20smartmeetingcopilotz`, `mem20spatialcomputingsandboxz`, `mem20spatialexperiencedesignerz`, `mem20syntheticdataforgez`, `mem20temporaldatabasefabricz`, `mem20universalcompaniondevicesdkz`, `mem20universaldatatranslatorz`, `mem20voicetoactionswitchboardz`, `mem20webhooksupernetworkz`

### `mem20AIonbordz` — on disk, not on the surface

`mem20AIonbordz` (spelled "onbord", no `a`) is on the source-of-truth list and
exists at `~/workspace/mem20/mem20AIonbordz` (a duplicate copy also exists at
`~/workspace/mem20-cap5000/mem20AIonbordz`). It is real code, not a stub: 
`src/mem20AIonbordz/` holds `__init__.py`, `__main__.py`, `cli.py`,
`discover.py`, `facts.py`, `governance.py`, `pack.py`, `pin.py`, `verify.py`,
with `tests/test_mem20aionbordz.py`. But it has **no MCP tools**: the string
`onbord` occurs zero times in the live `tools/list` response, zero times in
`docs/surface.json`, and zero times in the AST catalog, and there is no
`mcp/tools/*onbord*` module. It is a CLI system, not a callable MCP domain —
do not list it among the tools, and do not invent tool names for it. (This
paragraph records only what was verified: the folder listing and the three
surface checks. What the CLI itself does belongs to the section that documents
onboarding, not to this inventory.)

## Things the code declares that are NOT on the surface

One module in `mcp/tools/` declares tools the running server does not serve:

- **`mcp/tools/civilization_tools.py`** (175 lines) declares three tools —
  `civilization_health`, `civilization_cycle`, `civilization_report` — via a
  `_TOOL_SPEC` table and a `CivilizationToolsMixin`, for the
  `mem20selfhealingruntimecivilizationz` subsystem (RM-217). Its own module
  docstring states the mixin is not yet inherited by `Mem20MCPServer` and
  that a one-line wiring change is queued as a follow-up. The tools are
  callable directly through the module's `CIVILIZATION_TOOLS` table, but they
  are **not** MCP tools until that wiring lands — they are correctly absent
  from the 546, and they must not be called as MCP tools.

Three other files in `mcp/tools/` declare no tools and are support files, not
empty shells: `__init__.py` (26 lines — installs the rm239/rm052 tools onto
the version-control mixin), `error_handler.py` (24 lines — shared HTTP error
handling), and `lie_bootstrap.py` (31 lines — side-loads the `lie_*` tools).
Two further modules declare their tools without `mt.Tool(...)` calls and are
therefore invisible to a naive `mt.Tool` count, but their tools **are** live:
`temporal_tools.py` (5 tools, via a `TOOLS` list + `install(server)`) and
`webhook_tools.py` (5 tools, same pattern). All 10 were confirmed present in
the live `tools/list` response.

## Description gaps and copy-paste errors in the code

- **76 of 138 domains have no verified description in code.** Four have no
  module docstring at all — `cognitive` (`mcp/cognitive_tools.py`), `job`
  (`mcp/server.py`), `roadmap` (`mcp/roadmap_tools.py`), `world`
  (`mcp/tools/world_tools.py`) — and no subsystem `domain.py` was found for
  them either. The other 72 have a name-only module docstring (e.g.
  "`mem20selfz MCP tools.`") and no `domain.py` with a description. Each such
  entry above says `no verified description in code`. The per-tool
  one-line descriptions in the live `tools/list` payload do exist for every
  tool, but they were not used as domain descriptions: this section's rule is
  module docstring or `domain.py` only.
- **Four tools modules name the wrong subsystem in their docstring**
  (copy-paste errors, verified by reading the first line of each file):
  `mcp/tools/mem20contextcompressionforgez_tools.py` says "mem20rewardforgez
  MCP tools."; `mcp/tools/mem20skillbasedprogressionbrainz_tools.py` and
  `mcp/tools/mem20zerodowntimemigrationbrainz_tools.py` say
  "mem20causalroutingbrainz MCP tools.";
  `mcp/tools/mem20specialistmodelforgez_tools.py` says "mem20rewardforgez MCP
  tools." Their tool names and counts are unaffected — only the docstring
  lies about which subsystem the file belongs to.

## VERIFICATION LOG

How every number in this section was obtained. Repo: `~/workspace/mem20`,
HEAD `bfd2a95` ("mem20: standing instructions at ingest + recall by type (BEAM
instruction_following)"). All work read-only; nothing was edited, committed,
or pushed.

### 1. Live surface — `tools/list` through the mem20 connector client

Command (run from `/tmp`, i.e. outside the repo root, so `import mcp` resolves
to the SDK and not the repo's namespace package):

```
~/workspace/mem20-venv/bin/python \
  ~/workspace/custom-connectors/custom.mem20/bin/client.py list-tools \
  > /tmp/manual-sections/live-tools.json
```

Result: exit 0, `toolCount` 546, `len(tools)` 546, `protocolVersion`
`2025-11-25`, no `nextCursor` (all tools in one page), 546 unique names, no
duplicates. Note: the brief's literal `python3 …/client.py` fails on this
machine with `error: No module named 'mcp'` — system python3 has no MCP SDK.
The client script's own shebang is the venv python, so it was run with the
venv python directly; the client, the server spawn (`launcher.py`,
`MEM20_HEALTH_DISABLE=1`), and the result are the same as the brief intended.

Caveat: the live list was measured against the working tree, which carries
uncommitted changes made by another chat's work — `M mcp/memory_tools.py`,
`M memory_engine/memory.py`, `M docs/02-tools-reference.md`, plus untracked
`mcp/tests/test_chronological_recall_tools.py` and
`memory_engine/tests/test_chronological_recall.py`. Those files were left
untouched. The committed `surface.json` and AST catalog agree exactly with
the live measurement (see §2–3), so the uncommitted changes did not change
the served tool set at measurement time — but strictly, 546 is the count of
the working tree, not of HEAD `bfd2a95`.

### 2. `docs/surface.json`

Parsed with a script (not read by eye). Contents: `tools` 546 — note this is
an **integer count, not a name list**, so a name-level live-vs-surface
comparison is impossible from this file alone; `domains` 138; `domain_names`
138 entries; `domains_detail` 138 entries; `domain_counts` 138 entries summing
to 546; `unwired_tools` []. Its own `cross_check`: `ast_domains` 138,
`ast_tools` 546, `only_ast` [], `only_live` []. Per-domain counts in
`domain_counts` and `domains_detail` were each checked against the catalog:
zero mismatches.

### 3. AST catalog — `web/src/data/tools.json` (from `web/scripts/extract-tools.py`)

Parsed with a script. Contents: `count` 546, `domain_count` 138, `unwired` [],
`files_scanned` 152, `domains` list identical to `surface.json`'s
`domain_names`. Every tool entry carries its domain (`x`), module (`m`),
title, description and parameters — this is the source of the per-domain tool
lists and the domain assignment in the inventory. Name-level comparison:
**live-only vs catalog: none; catalog-only vs live: none.** No tool name
appears in more than one domain. The 138 domains derived from the catalog
cover all 546 live tools.

### 4. Tool-module count — `ls mcp/tools/*.py`

`ls mcp/tools/*.py | wc -l` → **139** `.py` files. `ls mcp/tools/ | wc -l` →
140 entries, the extra one being the `__pycache__` directory. Four domains
also use modules outside `mcp/tools/` (`mcp/memory_tools.py`,
`mcp/cognitive_tools.py`, `mcp/roadmap_tools.py`, `mcp/server.py`).
AST scan of all 143 files for `mt.Tool(name=…)` declarations: 537
declarations, 536 unique. The 10 live tools missing from that scan are
exactly the 5 `temporal_*` + 5 `webhook_*` tools, which are declared via
`TOOLS` lists instead (verified by reading both files). Declared-but-not-live:
none. Files with zero `mt.Tool` declarations (each verified by reading the
file): `__init__.py`, `civilization_tools.py`, `error_handler.py`,
`lie_bootstrap.py`, `temporal_tools.py`, `webhook_tools.py` — see "Things the
code declares that are NOT on the surface" above for what each one actually is.

### 5. Disk scan cross-check — `~/workspace/your_files/mem20-z-folders-scan.md`

The scan (dated 2026-11-29 23:40 UTC) was re-parsed by script: 1,965 path
lines, **555 unique `mem20*` folder names** — reproducing the scan's own
header counts exactly. Sections: §1 mem20 repo depth ≤2 (193 paths); §2 rest
of `~/workspace` (0 paths); §3 `/opt/mem20` (not present on this machine); §4
deep scan, full depth (1,772 paths). The scan is an inventory pointer only,
not proof a subsystem works — nothing in this section treats a folder's
existence as evidence its code runs.

Diff against the live surface (case-insensitive name match):

- **461 names on disk but not a live domain**: 51 top-level dirs in
  `~/workspace/mem20`, 31 nested children (sims/pipes/twins/studios/labs/ 
  meshes), 379 only under `mem20/candy/` (absorbed copies, including
  `parent__child` container dirs). Excluding the 267 `__` composites leaves
  **194 standalone corps with no live tools**, listed in full above.
- **44 live domains have no same-named folder in the scan.** All 44 are
  non-`mem20*` names. Twelve map to a subsystem dir under a different name
  (`agentz`→`mem20agentz`, `braid`→`braid`, `corez`→`mem20corez`/`corez`,
  `crewz`→`mem20crewz`, `dreamz`→`mem20dreamz`, `irc`→`mem20ircz`,
  `kilnz`→`mem20kilnz`, `lie`→`mem20liez`, `memory_engine`→`memory_engine`,
  `ops`→`mem20ops`/`ops`, `toolchest`→`toolchest`, `verify`→`mem20verify`);
  the other 32 are functional groupings with no single subsystem directory.
- **Every live `mem20*` domain has a folder on disk** (94/94).

### 6. Source-of-truth checks (Jesse's ruling, Nov 29, 2026)

(a) Every live-surface domain against the 555-name list. Result: all **94
live `mem20*` domains are on the list — zero discrepancies.** The 44 live
domains not on the list by name are the non-`mem20*` functional groupings
(`a2a`, `agentz`, `blender`, `braid`, `cloudservice`, `cloudstorage`,
`cognitive`, `communication`, `corez`, `crewz`, `database`, `design`, `dev`,
`dreamz`, `edgefleet`, `eventstream`, `filesystem`, `finance`, `integration`,
`irc`, `job`, `kilnz`, `lattice`, `lie`, `marketing`, `memory`,
`memory_engine`, `ops`, `procedural`, `productivity`, `rm052`, `rm239`,
`roadmap`, `search`, `shapeshift`, `temporal`, `thought_process`, `toolchest`,
`unity`, `verify`, `versioncontrol`, `webhook`, `webscraping`, `world`).
They are flagged here as the brief requires, but they are **not**
discrepancies: none of the 44 is a corps name, so the ruling — which governs
whether a *Z-Corps* exists — does not apply to them. Their existence is
established independently by the live `tools/list` response.

(b) Names on the list with no live MCP tools: **194 standalone corps**
(51 top-level, 31 nested, 112 candy-only), listed in full above, plus 267
`__` composite entries that are not standalone corps and are therefore
counted but not listed as corps. No `__` composite name is a live domain.

`mem20AIonbordz`: present on the list (5 scan paths: the repo folder, its
`src/mem20AIonbordz` package, and the `mem20-cap5000` duplicate). Absent
from the live surface: `onbord` occurs 0 times in `live-tools.json`, 0 times
in `docs/surface.json`, 0 times in `web/src/data/tools.json`, and no live
tool name contains `onbord` or `aionbord`. See the dedicated paragraph above.

### 7. Description sources

For each domain, the description was taken from its tools-module docstring
(44 domains), its subsystem `domain.py` (18 domains), or marked as having no
verified description (76 domains). `domain.py` files were found by searching
for `<subsystem>/domain.py` paths excluding `candy/` (43 found); for the 72
name-only-docstring domains with no `domain.py`, the subsystem's code lives
only as an absorbed copy under `candy/` (or has no `domain.py` at all), and
absorbed copies were not used as description sources. Wrong-name docstrings
(4 files) were verified by reading each file's first line.

### 8. Reproduce this section

Scripts (kept in `/tmp/manual-sections/`, read-only against the repo):
`build_inventory.py` (live-vs-surface-vs-catalog comparison, per-domain tool
lists, docstring/`domain.py` extraction, `mt.Tool` declaration scan),
`scan_crosscheck.py` (disk-scan diff), `sot_check.py` (source-of-truth
checks). Intermediates: `live-tools.json` (raw live response),
`inventory.json`, `scan-crosscheck.json`, `sot-check.json`. Re-running the
live list requires the venv python (see §1); the other checks are plain
`python3` over files on disk.

---

## Section 3 — WHAT TO DO WITH THE TOOLS

> Read this section literally. Every tool name, argument, and step below was
> checked against the code in the mem20 repo. If a step says a tool does
> something, the code does it. If a step is marked UNVERIFIED, the code does
> not establish it — do not act on it as fact.
>
> Line numbers in the Verification Log refer to the working tree as read on
> 2026-11-29. `mcp/memory_tools.py` and `memory_engine/memory.py` had
> uncommitted changes in the tree at that time (another chat's work); the
> line numbers are for that tree, not necessarily for the last commit.

---

## 0. ONE CORRECTION BEFORE YOU START: THE STORE TOOL IS NOT CALLED `memory_remember`

There is **no tool called `memory_remember`** anywhere in the code. A grep
for `memory_remember` across `mcp/` and `memory_engine/` returns zero hits.
The tool that stores a grounded fact is **`memory_store`**. The underlying
engine function is called `remember()` (`memory_engine/memory.py`), but you
never call the engine function directly — you call the MCP tool
`memory_store`. If any other document, message, or habit tells you to call
`memory_remember`, that document is wrong. Use `memory_store`.

---

## Procedure 1 — HOW TO STORE A MEMORY

### 1.1 Which tool to call

Call **`memory_store`**. One fact per call. Do not batch several facts into
one call; each stored fact gets its own record ID and its own epistemic
label.

Tool definition: `mcp/memory_tools.py:382-415`. Handler:
`mcp/memory_tools.py:974-1004`.

### 1.2 Arguments (exact shapes)

| Argument | Type | Required? | Notes |
|---|---|---|---|
| `content` | string | **Yes** | The fact itself, as one plain sentence or short paragraph. |
| `epistemic_status` | string | **Yes** | One of the seven statuses in §1.3. The schema enum is `["observed", "inferred", "imagined", "user_stated", "hypothesis", "agent_generated", "unlabeled"]`. |
| `category` | string | No (default `"general"`) | Enum only: `"user_pref"`, `"project"`, `"tool"`, `"general"`. Anything else is not in the schema. The handler passes this value as the engine's `topic`. |
| `tags` | string | No (default `""`) | A **comma-separated string**, e.g. `"la-jara,water"`. The handler splits it on commas and strips whitespace. This is different from `memory_simulate_store`, whose `tags` is an array — do not mix them up. |

There is no `priority` argument on the tool. The handler always stores with
`priority="normal"` (`mcp/memory_tools.py:999`). There is no `source`,
`confidence`, or `valid_from` argument on the tool either, even though the
engine's `remember()` accepts them — the tool does not expose them, so do
not pass them.

### 1.3 The seven epistemic statuses — what each means and when to use it

The vocabulary is defined in `memory_engine/memory.py:553-559`:

```python
EPISTEMIC_STATUSES = ["observed", "inferred", "imagined", "user_stated",
                      "hypothesis", "agent_generated"]
UNLABELED = "unlabeled"
UNVALIDATED_STATUSES = {"imagined", "hypothesis", "agent_generated", UNLABELED}
```

| Status | Meaning (from the tool description, `mcp/memory_tools.py:384-393`, and the handler's error text, `:974-1000`) | Use it when… |
|---|---|---|
| `observed` | Directly verified. | You witnessed it yourself: a command's real output, a file that exists, a page that returned the value. |
| `inferred` | Concluded from evidence. | You did not see it directly, but you derived it from things you did observe, and you can say what the evidence was. |
| `user_stated` | The user told you. | The claim came from Jesse (or another user) in conversation. You are recording what they said, not verifying it. |
| `hypothesis` | A guess. | You think it might be true and have no evidence yet. |
| `agent_generated` | Your own prior claim. | The claim is something you (or another agent) previously asserted — a belief, a plan premise, a self-model statement — not something observed or told to you. |
| `imagined` | Invented / simulated content. | **Do not use this with `memory_store`.** Invented content goes to `memory_simulate_store` (§1.6), which writes to a separate simulated partition. See the warning in §1.5. |
| `unlabeled` | The basis is genuinely unknown. | You honestly do not know how the claim came to be known. This is the honest fallback, not a loophole — see §1.4. |

Why this matters, in the code's own words (`memory_engine/memory.py:541-552`):
before this vocabulary existed, 393 of 447 grounded facts on the live store
carried no label at all (87.9%), and a missing label was the *most trusted*
state, because the veto only fired on explicit statuses. The label is the
whole point: a stored fact is only trustworthy if a reader can tell *what
kind of claim it is*.

### 1.4 What happens on an unlabeled, missing, or invalid write

There are three different cases. Do not confuse them.

**Case A — you omit `epistemic_status` entirely, or pass an empty string.**
The tool handler intercepts this *before* the engine is reached
(`mcp/memory_tools.py:980-999`) and returns a plain error string, not a
stored record:

> `Error: epistemic_status is required. Declare how this claim was learned:`
> followed by the list of statuses and the instruction to use
> `memory_simulate_store` for invented content.

Nothing is stored. The engine's `ValueError` is never reached in this case,
because the handler returns first. The handler's own comment says why: a
model that omits the label "would otherwise reach remember() and have the
engine raise a raw ValueError" — so the handler answers in plain language
instead.

**Case B — you pass a status string that is not one of the seven.**
Example: `"verified"`, `"fact"`, `"true"`. The handler only checks for an
empty value, so a non-empty invalid string passes through to the engine,
where `validate_epistemic_status()` raises (`memory_engine/memory.py:579-583`):

```python
raise ValueError(
    f"Invalid epistemic_status {status!r}. Must be one of: "
    f"{EPISTEMIC_STATUSES + [UNLABELED]}"
)
```

The handler catches that exception and returns
`Error storing memory: Invalid epistemic_status 'verified'. Must be one of:
['observed', 'inferred', 'imagined', 'user_stated', 'hypothesis',
'agent_generated', 'unlabeled']` (`mcp/memory_tools.py:1002-1003`).
Nothing is stored. The code **raises**; the tool **returns the error as
text**. Either way, the write did not happen.

**Case C — you pass `epistemic_status="unlabeled"`.**
This is **accepted and stored**. `unlabeled` is a legal value: the
validator returns it without raising (`memory_engine/memory.py:562-586`
only raises for `None` when required, or for a string outside the list).
What `unlabeled` costs you happens later, at *read* time, not at write
time: `unlabeled` is in `UNVALIDATED_STATUSES`, so the epistemic veto
refuses any plan that relies on that fact (see Procedure 2, §2.6). The
write succeeds; the reliance fails. Do not treat a successful store as
proof the fact is trusted — check the label on read.

The validator's missing-status error, quoted exactly
(`memory_engine/memory.py:571-578`):

> `remember() requires an explicit epistemic_status. Declare how this claim was learned; one of ['observed', 'inferred', 'imagined', 'user_stated', 'hypothesis', 'agent_generated', 'unlabeled']. Refusing an unlabeled write rather than storing a fact nobody can vouch for. Use epistemic_status='unlabeled' if the basis is genuinely unknown.`

Note the wording: the engine refuses an *unlabelled* write (no status
given). It does not refuse a write honestly labelled `unlabeled`.

### 1.5 Warning: `imagined` and the grounded store

The `memory_store` schema lists `"imagined"` as a valid enum value, and
nothing in the handler (`_memory_store`, `mcp/memory_tools.py:974-1004`)
or in the engine's `remember()` (`memory_engine/memory.py:1981-2004`)
refuses `epistemic_status="imagined"` on the grounded path. The handler's
error text says "'imagined' is not offered here on purpose", but that text
is only shown when the status is *missing* — it is not enforced when
`"imagined"` is actually passed. So the rule "never store imagined content
as a grounded fact" is, for this tool, **guidance plus the tool
description, not a code-enforced block**. Follow it anyway: invented
content goes to `memory_simulate_store` (§1.6). Do not rely on the tool to
stop you from making this mistake — it will not. (What the engine *does*
enforce is the partition separation at the write path: `remember()` rejects
`_allow_simulated=True` with a `PermissionError`, `memory.py:2000-2003`,
so simulated content cannot be routed through `remember()` by a refactor
or a flag — but that guard is about the call path, not about the status
string you type.)

### 1.6 Invented or simulated content: use the other tool

If the content is invented, hypothetical fiction, a counterfactual, a
dream, or a simulation, call **`memory_simulate_store`**, not
`memory_store`. Definition: `mcp/memory_tools.py:655-690`. Handler:
`mcp/memory_tools.py:1516-1540`.

| Argument | Type | Required? | Notes |
|---|---|---|---|
| `topic` | string | **Yes** | Topic/domain of the simulation. |
| `content` | string | **Yes** | The simulated content. |
| `tags` | array of strings | No (default `[]`) | An **array**, not a comma-separated string. |
| `scenario` | string | No (default `""`) | Scenario description. |
| `sim_type` | string | No (default `"imagination"`) | One of `imagination`, `simulate`, `counterfactual`, `recombine`, `model`, `dream`, `critique`. |
| `ttl_days` | integer | No (default `30`) | Decay window in days. |

The engine (`remember_simulated`, `memory_engine/memory.py:2497-2508`)
writes to a **separate simulated partition** with immutable origin tag
`simulated` and epistemic status `imagined`, never touches the grounded
ledger or the vector/BM25 indexes, and the record expires after its TTL.
Simulated facts are excluded from ordinary recall by default (Procedure 2,
§2.1). To ground a simulated fact later you must promote it explicitly
with `memory_promote` (`sim_id` required; needs a non-empty `confirmation`
or `resolved_via_prediction_error=true` with a `resolution_note` —
`mcp/memory_tools.py:692-712`).

### 1.7 Steps

1. Decide what the fact is. Write it as one plain sentence.
2. Decide how you know it. Pick exactly one status from §1.3. If you
   cannot say how you know it, use `unlabeled` — do not guess a stronger
   label, and do not leave the field out.
3. If the content is invented or simulated, stop: use
   `memory_simulate_store` (§1.6) instead.
4. Call `memory_store` with `content`, `epistemic_status`, and (if it
   fits one of the four) `category`; add `tags` as a comma-separated
   string if useful.
5. Read the reply. A success looks like this:
   `Stored in mem20 memory: [general] <your content> (tags: …)` followed
   by `Record ID: <id>` and `Epistemic status: <status>`.
6. **Save the Record ID.** You need it for veto checks (§2.6) and for
   re-labelling (§1.8). If the reply is an `Error:` line, nothing was
   stored — fix the argument it names and call again. Do not assume a
   failed call stored anything.

### 1.8 Fixing a label later

If a stored fact's label is wrong, call **`memory_set_epistemic_status`**
with `fact_id` (string, required) and `status` (string, required, same
seven-value enum). Definition: `mcp/memory_tools.py:614-633`. Handler:
`mcp/memory_tools.py:1452-1464`. Engine: `set_epistemic_status`,
`memory_engine/memory.py:2274-2305`. It stamps the new status directly
onto the original grounded ledger entry.

Two refusals are enforced by the engine:

- **Simulated records cannot be re-labelled.** Re-labelling a simulated
  fact raises `PermissionError`: the simulated partition's `imagined`
  status is immutable, and the error tells you to use
  `promote_simulated_to_grounded()` instead.
- **Unknown or superseded fact IDs are refused** (`ValueError`: `Fact
  with id … not found`, or `… is superseded; status cannot be changed`).

Never "fix" a label by backfilling `observed` onto a fact whose basis you
do not know. The backfill tool (`memory_backfill_labels`,
`mcp/memory_tools.py`) deliberately writes `unlabeled` for legacy facts
and states it "Never writes 'observed'" — manufacturing provenance is
exactly the failure the epistemic layer exists to prevent
(`memory_engine/memory.py:545-552`).

### 1.9 Correct example

Jesse told you in conversation that the La Jara town board meets on the
second Thursday of each month. You did not verify this yourself. Store
what he said, labelled as what he said:

```json
{
  "content": "The La Jara town board meets on the second Thursday of each month.",
  "category": "general",
  "tags": "la-jara,town-board",
  "epistemic_status": "user_stated"
}
```

Expected reply: `Stored in mem20 memory: [general] The La Jara town board
meets on the second Thursday of each month. (tags: la-jara,town-board)`,
plus a `Record ID` and `Epistemic status: user_stated`. Save the Record ID.

### 1.10 Wrong example

```json
{
  "content": "The La Jara town board meets on the second Thursday of each month.",
  "category": "general",
  "epistemic_status": "observed"
}
```

This is wrong even though the call succeeds: `observed` means *you*
directly verified it, and you did not — Jesse told you. The store will
accept the lie, because the code cannot check your honesty; it can only
check that the label is one of the seven. A later reader (or the veto)
will treat this as a verified observation. If you catch this after
storing, fix it with `memory_set_epistemic_status` (§1.8), do not store a
second copy.

A second wrong example — omitting the label entirely:

```json
{
  "content": "The La Jara town board meets on the second Thursday of each month.",
  "category": "general"
}
```

Reply: `Error: epistemic_status is required. …` Nothing is stored.

---

## Procedure 2 — HOW TO RETRIEVE A MEMORY

### 2.1 Which tools exist (exact names)

There is no single "recall" tool. There are six recall tools. Use the
right one for the question you are asking. All are defined in
`mcp/memory_tools.py`.

| Tool | When to use it | Required arguments |
|---|---|---|
| `memory_recall` | List the most recent facts, optionally filtered by category. **Not a keyword search** — see §2.2. | `query` (string) |
| `memory_recall_semantic` | Find facts by *meaning* (vector similarity), even when they share no words with your query. | `query` (string) |
| `memory_recall_hybrid` | Default search: meaning **plus** exact words, fused. Also the tool for standing instructions and for "in what order did things happen" questions. | none (but pass `query` unless `instructions_only=true`) |
| `memory_recall_graph` | Find facts related to an entity through other entities (multi-hop). | `entity` (string) |
| `memory_shared_recall` | Recall from a **shared namespace** (another agent's or a team's memory), with ACL checking. | `namespace` (string), `query` (string) |
| `memory_probe` | Get all facts about one named entity (substring match on content). | `entity` (string) |

Five of the six render results with `_fact_line` (§2.5), so every returned fact carries its epistemic mark. The exception is `memory_recall_graph`: it returns `[topic] content` truncated to 200 chars with no epistemic mark, and its engine result carries no `epistemic_status` — do not treat a graph-recall fact as labelled, and re-check any fact you intend to rely on with `memory_recall` or the veto before using it. Simulated content is excluded from
`memory_recall` by default: the engine's `recall()` excludes simulated
records unless `include_simulated=True` is passed
(`memory_engine/memory.py:831-839`), and no recall tool in this list passes
it.

### 2.2 `memory_recall` — read this before you use it

Definition: `mcp/memory_tools.py:417-430`. Handler:
`mcp/memory_tools.py:1005-1021`.

Arguments:

| Argument | Type | Required? | Notes |
|---|---|---|---|
| `query` | string | **Yes** | See the warning below. |
| `category` | string | No (default `""`) | Enum: `"user_pref"`, `"project"`, `"tool"`, `"general"`. Empty means all categories. |
| `limit` | integer | No (default `10`, min `1`, max `50`) | Maximum facts returned. |

**Warning — the `query` is not used as a search.** The handler calls the
engine like this (`mcp/memory_tools.py:1012`):

```python
results = recall(topic=category if category else None, k=limit)
```

The `query` string is never passed to the engine. It appears only in the
output header (`Memory recall results for '<query>' …`). What you actually
get is the **most recent facts** in that category (or all categories),
most recent first — the engine's `recall()` is a topic/tag filter, not a
text search (`memory_engine/memory.py:831-839`). If you need facts *about*
a topic, use `memory_recall_hybrid` or `memory_recall_semantic`. If you
call `memory_recall` with `query="gate code"` and `category=""`, you will
get the ten most recent facts in the whole store, whatever they are about,
under a header that says `gate code`. Do not mistake the header for a
match.

Steps:

1. Call `memory_recall` with `query` (a label for the header — write what
   you are looking for, so the output is readable), `category` if you
   want one category, and `limit` (default 10).
2. If the reply is `No memories found for query: '…'`, the store (or that
   category) is empty at that limit — not "no match for the words".
3. Read each fact's epistemic mark (§2.5) before using it.

### 2.3 `memory_recall_semantic` and `memory_recall_hybrid` — how hybrid recall works

**Semantic (vector) half.** Definition: `mcp/memory_tools.py:502-517`.
Handler: `mcp/memory_tools.py:1072-1101`. Arguments: `query` (required),
`k` (default 5, 1–50), `topic` (default `""`), `tags` (comma-separated
string, default `""`), `rerank` (boolean, default `true`).
The engine (`recall_semantic`, `memory_engine/memory.py:3977-…`) encodes
your query with an embedding model, searches a vector index for the
nearest stored embeddings (oversampling hard — it asks for
`max(k*10, 50)` candidates because filtering and stale pointers discard
some), resolves each hit against the ledger, and returns the matches with
a similarity `score`. It finds facts by *meaning*: a fact about "the
entry code for the gate" matches a query about "how do I get in" even
though they share no words. The engine also reports index drift as a
`_index_drift` diagnostic on results instead of silently returning a
short list when the vector index points at records that no longer exist.

**BM25 (word-matching) half.** The engine tokenizes with `_bm25_tokens`
(`memory_engine/memory.py:1332-1341`):

```python
return re.findall(r"[a-z0-9]+", text.lower())
```

Lowercase, punctuation stripped, so the query token `hydrogen?` matches
the indexed token `hydrogen`. The BM25 corpus is built from each record as
`"<topic>: <content>"` plus its tags (`rebuild_bm25`,
`memory_engine/memory.py:1343-1380`), indexed with `BM25Okapi` from the
`rank_bm25` package (`memory_engine/memory.py:94, 1325`). This half finds
facts by *exact words*: it catches names, codes, and numbers that meaning
search can miss, and it misses paraphrases that meaning search catches.
That is why there are two halves.

**Hybrid fusion.** Definition: `mcp/memory_tools.py:518-536`. Handler:
`mcp/memory_tools.py:1102-1187`. Engine: `recall_hybrid`,
`memory_engine/memory.py:4145-…`.

Arguments:

| Argument | Type | Required? | Notes |
|---|---|---|---|
| `query` | string | No | Required in practice unless `instructions_only=true`. |
| `k` | integer | No (default `5`, 1–50) | Results returned (but see `chronological`). |
| `topic` | string | No (default `""`) | Filter by topic. |
| `tags` | string | No (default `""`) | Comma-separated string. |
| `alpha` | number | No (default `0.5`) | **Weight for vector search; `1 - alpha` is the weight for BM25.** `0.5` = equal. `alpha=1` is vector-only in effect; `alpha=0` is BM25-only in effect. |
| `rerank` | boolean | No (default `true`) | Apply cross-encoder reranking (accepted by the tool; the engine applies it when a cross-encoder is available). |
| `instructions_only` | boolean | No (default `false`) | Return standing instructions by type instead of similarity search; `query` is ignored. |
| `chronological` | boolean | No (default `false`) | Event-ordering mode — see below. |

How the fusion runs, from the engine code:

1. The vector half runs `recall_semantic` for `max(retrieval_k * 3, 30)`
   candidates.
2. The BM25 half scores the corpus with `BM25Okapi.get_scores()` and
   takes the top `retrieval_k * 3` candidates.
3. Both halves are combined with **Reciprocal Rank Fusion (RRF)** with
   constant `k_rrf = 60`: each result gets
   `_rrf_score = alpha * (1 / (60 + vector_rank + 1)) + (1 - alpha) * (1 / (60 + bm25_rank + 1))`,
   where a missing rank contributes 0.
4. If a cross-encoder is available, **every** candidate is reranked
   before the top-k cut; the raw logit is squashed with a sigmoid into
   (0, 1) and blended as `_final_score = 0.5 * _rrf_score + 0.5 * squashed`.
   If reranking fails, it reverts atomically and reports the error on
   `_retrieval.cross_encoder_error` — no candidate is left half-scored.
5. The top `k` are returned, in similarity order, each rendered with
   `_fact_line` plus a diagnostics line: `V-rank: … , BM25-rank: … , CE: …`.

**Two special modes of `memory_recall_hybrid`:**

- `instructions_only=true`: ignores similarity entirely and returns the
  standing instructions (facts tagged at ingest) for the topic, oldest
  first. Use this when you need "the rule Jesse stated early on" — a rule
  is retrievable by *type* even when your question shares none of its
  words. `query` is ignored in this mode.
- `chronological=true`: for "in what order did things happen" questions.
  The retrieval breadth is raised to at least 40 facts and at most 50
  (a `k` below 40 is raised to 40; above 40 it is capped at 50), because
  the evidence for an ordering question is scattered and `k=10` cannot
  name it. Results are returned **oldest first by stored ledger
  sequence**, each labelled with its turn id / date where the stored turn
  has one (`T<id> <date>` or `seq <n>`). Scores are preserved; only
  selection breadth and return order change.

Steps for a normal search:

1. Call `memory_recall_hybrid` with `query`, `k` (default 5 is usually
   right; raise it if you need breadth), and `topic`/`tags` if you want
   to narrow. Leave `alpha` at `0.5` unless you have a reason to favour
   one half.
2. Read the `V-rank` / `BM25-rank` / `CE` diagnostics if you need to know
   *why* a fact matched — a fact found only by BM25 matched on words,
   a fact found only by vector matched on meaning.
3. Read each fact's epistemic mark (§2.5) before using it.

### 2.4 `memory_recall_graph`, `memory_shared_recall`, `memory_probe`

**`memory_recall_graph`** — definition `mcp/memory_tools.py:537-556`,
handler `mcp/memory_tools.py:1188-…`. Arguments: `entity` (required),
`hops` (default 2), `max_results` (default 20), `min_facts` (default 1),
`topic` (default `""`). It walks the persisted knowledge graph outward
from the entity (entities are extracted at write time from topics, tags,
and proper nouns), returns related entities with hop distance plus the
facts that support them, and falls back to partial and substring entity
matching. It reports honestly when the graph index has not been built.

**`memory_shared_recall`** — definition `mcp/memory_tools.py:905-921`,
handler `mcp/memory_tools.py:1980-2021`. Arguments: `namespace`
(required), `query` (required), `actor` (default `"agent"`), `k`
(default 10). Steps: (1) the handler checks access with
`_namespace_access(namespace, actor, "read", …)` — if you are not
allowed, the reply is `Access denied: <reason>` and nothing is returned;
(2) it fetches the namespace's rows; (3) it matches your query
**word by word**, not as a whole phrase: the query is tokenized with the
same `_bm25_tokens` as the BM25 half, stopwords are dropped, and rows are
ranked by how many query words each fact contains (`_shared_recall_rank`,
`mcp/memory_tools.py:336-353`; any-word matching with match-count ranking,
ties keep most-recent-first), capped at `k`. A sentence query such as
"What is the gate code?" therefore finds the fact that shares the most
words with it, even though the sentence never appears verbatim in a fact.
(An all-stopwords query falls back to whole-query substring matching.)
If nothing matches, the reply is `No memories found in namespace:
<namespace> matching '<query>'` — stated plainly, not as an empty list.
Note the difference from `memory_recall` (§2.2): shared recall really
does search on your query words; plain `memory_recall` does not.

**`memory_probe`** — definition `mcp/memory_tools.py:431-443`, handler
`mcp/memory_tools.py:1023-1040`. Arguments: `entity` (required),
`min_trust` (number, default `0.3`). It fetches the 20 most recent facts
and keeps those whose content contains the entity string
(case-insensitive substring), returning at most 10. Note:
**`min_trust` is accepted by the schema but never used by the handler**
— no trust filtering happens in this code path. Do not assume a probe
result passed a trust threshold; read the epistemic marks yourself.

### 2.5 How to read a returned fact — the epistemic mark

Every recall renderer except `memory_recall_graph` prints the label. The mark table is
`_EPISTEMIC_MARK` (`mcp/memory_tools.py:360-368`):

| Stored status | Mark printed |
|---|---|
| `observed` | `[observed]` |
| `inferred` | `[inferred]` |
| `user_stated` | `[user-stated]` |
| `hypothesis` | `[HYPOTHESIS]` |
| `imagined` | `[IMAGINED]` |
| `agent_generated` | `[AGENT-GENERATED]` |
| `unlabeled` | `[UNLABELED]` |

A status the table does not know is printed as `[<status>]` literally.
A record with no status at all is rendered as `unlabeled`
(`mcp/memory_tools.py:373`).

Each fact is rendered by `_fact_line` (`mcp/memory_tools.py:369-377`) as:

```
[<timestamp, first 19 chars>] <topic> (pri=<priority>) <mark>
   <content, truncated to 5000 chars>
```

Hybrid and semantic results add a score prefix (`[0.123] `) and a
diagnostics line (`V-rank: … , BM25-rank: … , CE: …`). Chronological
results add a `[T<turn_id> <date>]` or `[seq <n>]` label. The mark is
always on the same line as the timestamp and topic — read it first,
before the content. A `[HYPOTHESIS]` fact and an `[observed]` fact look
identical except for that mark.

### 2.6 What to do with unvalidated results — what the code enforces vs what is guidance

First, the set. `UNVALIDATED_STATUSES = {"imagined", "hypothesis",
"agent_generated", "unlabeled"}` (`memory_engine/memory.py:557-559`).
The code's own comment on those lines: "Statuses that may NOT be relied
on without further validation. UNLABELED is in this set because 'we never
established the basis' is not the same as 'verified'." Note that
`observed`, `inferred`, and `user_stated` are **not** in this set — they
may be relied on, with the ordinary caution that `user_stated` means
"Jesse said so", not "this is true".

**What the code enforces:**

1. **Simulated content is kept out of recall.** `recall()` excludes
   simulated records by default (`memory_engine/memory.py:831-839`).
   You do not have to filter them out yourself.
2. **The veto tool reports; it does not block.** Call
   **`memory_epistemic_veto`** with `fact_ids` (array of strings,
   required) — definition `mcp/memory_tools.py:749-761`, handler
   `mcp/memory_tools.py:1631-1645`, engine `epistemic_veto`,
   `memory_engine/memory.py:2952-3025`. It returns `VETO: true/false`,
   a message, and an `offenders` list. It **returns a report; it raises
   nothing and blocks nothing**. The offenders are: any cited fact in
   the simulated partition; any cited fact whose status is in
   `UNVALIDATED_STATUSES`; and — this is deliberate — **any cited fact
   ID that does not resolve to anything at all** (kind `unverifiable`),
   because a typo or a hallucinated ID used to produce the most
   dangerous possible answer, "OK: plan rests on validated grounded
   memory." One exception: a fact whose source starts with `promoted:`
   **and** whose status is `observed` passes, because that promotion
   earned `observed` through a recorded prediction-error resolution; a
   free-text confirmation alone does not earn the bypass.
3. **The enforced counterpart raises.** `require_epistemic_clearance`
   (`memory_engine/memory.py:3027-3043`) calls the veto and **raises
   `PermissionError`** ("Epistemic clearance denied: …") when the veto
   fires. The module-level `PLAN_EXECUTION_GUARD` defaults to it
   (`memory_engine/memory.py:3046-3057`), and planning paths are
   supposed to call `run_plan_execution_guard(fact_ids)` before
   executing. So: enforcement exists, but it lives on the planning
   path, not in the recall tools. Calling the veto tool yourself does
   not enforce anything — acting on its answer does.

**What is guidance (not enforced by the recall code):**

- Recall returns unvalidated facts with their marks attached. Nothing
  strips `[HYPOTHESIS]`, `[IMAGINED]`, `[AGENT-GENERATED]`, or
  `[UNLABELED]` facts out of your results. The mark is the warning; you
  are the enforcement. **Do not rest a plan, an answer to Jesse, or a
  further stored fact on an unvalidated fact without further validation.**
- "Further validation" means: check the claim against a primary source
  (run the command, read the file, ask Jesse), and then either store a
  new `observed` fact recording what you verified, or correct the label
  with `memory_set_epistemic_status` (Procedure 1, §1.8) once a human has
  established the basis. The backfill tool's description states the
  standard plainly: unlabeled facts "are refused by the epistemic veto
  until a human labels them" (`mcp/memory_tools.py`, `memory_backfill_labels`
  description).

**Procedure when you hit an unvalidated fact:**

1. Do not quote it to Jesse as established fact. Quote it with its
   mark, or not at all.
2. If your plan depends on it, call `memory_epistemic_veto` with the
   fact IDs the plan relies on, and read the offenders list.
3. If it vetoes, validate the underlying claim from a primary source
   (or drop the dependency), then re-check. Do not re-word the fact to
   dodge the veto, and do not re-label it `observed` without the
   evidence — that is manufacturing provenance (§1.8).

---

## Procedure 3 — HOW TO SEND A NEW HIRE THROUGH ONBOARDING (mem20AIonbordz FIRST, THEN SCHOOLZ)

**Spelling correction — read this first.** The onboarding subsystem is
**mem20AIonbordz**, spelled "onbord" with NO 'a'. The folder is
`~/workspace/mem20/mem20AIonbordz`; the distribution name is
`mem20aionbordz` (lowercase); the import package is `mem20AIonbordz`;
the console command is `mem20aionbordz`
(`mem20AIonbordz/README.md`, "Naming note"). Jesse's own spelling
("aionboardz") has the extra 'a' the folder lacks — that is why every
search for "aionboard" or "onboard" missed it. An earlier draft of this
section wrongly stated the subsystem did not exist, because it searched
for the wrong spelling. That was wrong, and this paragraph corrects it.

**Source-of-truth check (Jesse's ruling, Nov 29, 2026).** The 555-name
list in `~/workspace/your_files/mem20-z-folders-scan.md` is the source
of truth for whether a Z-Corps exists ("On the list = exists. Not on
the list = doesn't exist"). Both subsystems in this procedure are on
it: `mem20AIonbordz` appears at lines 95, 936, 1822–1823, and
`mem20schoolz` at lines 173–174, 1038–1039, 1924–1925. Neither name
contains `__`, so neither is a composite/derived entry — both are
standalone corps. Both procedures below therefore document existing
systems. (Verification-log entry at the end of this file.)

**Order of the procedure.** There are two parts, in this order:

- **3A — mem20AIonbordz first.** Generate a verified onboarding pack
  for the new hire from live probes of the host. The pack tells the
  hire who they are, what is installed on the box, which ports belong
  to services they do not own, the standing rules, and how to persist
  as a self-model.
- **3B — mem20schoolz second.** Courses, lessons, exams, and a
  hash-verified credential (§3B.1–§3B.10).

**No coded handoff exists between the two systems.** A grep for
`onbord` across `mem20schoolz/` and `mcp/tools/mem20schoolz_tools.py`
returns zero hits, and a grep for `schoolz` across `mem20AIonbordz/`
returns exactly one hit: the README's crosscheck note
(`mem20AIonbordz/README.md:99`), which says schoolz "teaches *humans*
through guided execution while agents learn from corrections — a
runtime, not a pack generator". No tool passes a hire from one system
to the other. The sequence "pack first, then schoolz" is the briefed
order, not a coded integration — do not claim otherwise.


### 3A — THE ONBOARDING PACK (first): mem20AIonbordz

#### 3A.1 What it is

mem20AIonbordz generates verified onboarding packs for newly-hired
mem20 agents (`mem20AIonbordz/README.md:1-13`). The distinction the
README states as the whole point: every path, command, port, and
subsystem in a generated pack is **read off the host at generation
time and stamped with the time it was verified** — the pack is
generated from probes, not from a hardcoded document. The recurring
failure it exists to prevent is a confident claim about the environment
that turns out to be wrong.

Location: `~/workspace/mem20/mem20AIonbordz` (README.md,
pyproject.toml, `src/mem20AIonbordz/`, `tests/`). The modules are
`cli.py`, `discover.py`, `facts.py`, `governance.py`, `pack.py`,
`pin.py`, `verify.py`. (The `__init__.py`, `__main__.py`,
`pyproject.toml`, and test file were not read for this section; the
entry points below are verified from `cli.py` and the README.)

#### 3A.2 The four commands (exact names)

The console command is **`mem20aionbordz`**. All four subcommands are
defined in `src/mem20AIonbordz/cli.py:95-140` (argument parser) and
documented in the README's "Use" section. The Python invocation
`python -m mem20AIonbordz <subcommand>` works identically (README).

| Command | Arguments | What it does |
|---|---|---|
| `mem20aionbordz new "Name"` | Name (positional, required). Options: `--role`, `--mission`, `--capability` (repeatable), `--value` (repeatable), `--voice`, `--out` | Generate a verified onboarding pack for the new agent (§3A.3). |
| `mem20aionbordz verify <pack-dir>` | Pack directory (positional, required) | Re-check every claim in the pack against the live host and report drift (§3A.5). |
| `mem20aionbordz pin <pack-dir>` | Pack directory (positional, required) | Prepare pinned-memory-block delivery for the pack (§3A.6). |
| `mem20aionbordz list` | None (option: `--root`, default `~/mem20-onboarding`) | Show generated packs (§3A.7). |

Exit codes are meaningful (`cli.py` module docstring, lines 1-11):
**0** clean, **1** findings (including drift), **2** usage error.

Install (from the README's "Install" section — stated there, not
verified by running it; this section was written read-only and nothing
was installed or executed):
`python3 -m pip install -e . --no-deps`, run from the
`mem20AIonbordz` directory. UNVERIFIED whether the command is
currently installed on this box — check with `which mem20aionbordz`
before assuming the commands below will run. (That check is a
read-only probe, not part of this procedure's verified steps.)

#### 3A.3 Step 1 — Generate the pack with `new`

1. Run `mem20aionbordz new "Name"`, giving the new hire's name
   exactly, e.g. `mem20aionbordz new "Fledge Alpha"`. The name is the
   only required argument.
2. Optional flags (defaults from `cli.py:105-113` and
   `pack.py:AgentProfile`):
   - `--role` (default `"mem20 agent"`)
   - `--mission` (default `"Work the mem20 fleet with Jayson."`)
   - `--capability` (repeatable; each adds one capability string)
   - `--value` (repeatable; each adds one value string)
   - `--voice` (overrides the default voice text, which is: "Terse but
     warm. Direct and plain. Report what actually happened, including
     what did not work. Never pad a report to look competent.")
   - `--out` (output directory; default is
     `~/mem20-onboarding/<slug>/`, where `<slug>` is the name
     lowercased with every run of non-alphanumeric characters replaced
     by a single `-`, e.g. `"Fledge Alpha"` → `fledge-alpha` —
     `pack.py:_slug`).
3. What `new` does (`cli.py:_cmd_new`, `discover.py:survey`): it runs
   the full probe suite **exactly once** against the live host and
   then builds the pack from the results. The probes are:
   - **Paths** — existence-checks six candidate paths
     (`discover.py:CANDIDATE_PATHS`): `/opt/mem20` (mem20 monorepo
     root), `/opt/mem20/.sitemap` (generated codebase sitemap),
     `/root/AGENTS.md` (standing rules), `/opt/mem20/toolchest`
     (tool registry), `/opt/mem20/secrets/.env` (consolidated
     credentials — the pack records only that it exists, never its
     contents), `/etc/systemd/system` (systemd unit directory).
     Each row records path, purpose, whether it exists, and type
     (`dir`, `file`, or `missing`).
   - **Commands** — locates 20 candidate commands
     (`discover.py:CANDIDATE_COMMANDS`: python3, pip, git, gh,
     sqlite3, jq, rg, curl, systemctl, ss, chromium, unity, blender,
     node, npm, tesseract, ffmpeg, docker, psql, redis-cli) with
     `shutil.which`, and captures a real version string where cheap
     by trying `--version`, then `-version`, then `version`, keeping
     the first line (truncated to 120 characters). A command that is
     not installed is recorded as absent — never assumed present.
   - **Ports** — enumerates listening sockets with `ss -tlnpH` and
     attributes each port to its owning systemd unit by reading
     `/proc/<pid>/cgroup` (`discover.py:discover_ports`,
     `_unit_for_pid`). IPv4 and IPv6 binds of the same port are merged
     into one row. A port whose unit cannot be attributed is marked
     `unattributed - verify before use`, not guessed.
   - **Units** — lists systemd services with
     `systemctl list-units --type=service --all --no-pager`.
   - **Subsystems** — reads the generated sitemap index at
     `/opt/mem20/.sitemap/sitemap.json`; if it is absent or
     unparseable, falls back to a filesystem scan of the immediate
     directories of `/opt/mem20`.
   - **Sitemap age** — records how old the sitemap index is, from its
     modification time.
   - Each probe runs with an 8-second timeout
     (`discover.py:_CMD_TIMEOUT = 8`) and never raises on failure: a
     missing `systemctl`, an unparseable `ss` line, or an absent
     sitemap degrades that one section to "unknown" instead of
     aborting the pack. The module docstring states the rule: "An
     onboarding guide that is partly honest beats one that is
     confidently wrong."
4. What `new` writes (`pack.py:build_pack`): six files into the output
   directory (default `~/mem20-onboarding/<slug>/`):

   | File | Contents (from `pack.py` module docstring and README table) |
   |---|---|
   | `HIRE-GUIDE.md` | Who the hire is, role, mission, voice, capabilities, values; the indexed subsystems (organs vs services); the first-session checklist (§3A.4). |
   | `ORIENTATION.md` | Every probed row: paths that exist, commands installed with versions, listening ports with owning units, systemd services. Each table is headed with the generation time and the instruction to re-check with `verify`. |
   | `GOVERNANCE.md` | The standing rules, each with the reason it exists (§3A.4). |
   | `SELF-MODEL.md` | The exact self-model calls and maintenance cadence (§3A.4). |
   | `FIND-ME.txt` | The one file to read first, and where everything is. |
   | `onboarding.json` | The manifest: `generator` (`"mem20AIonbordz 0.1.0"`), `generated_at` (UTC ISO timestamp), the `agent` block (name, role, mission, capabilities, values, voice, `slug`, and the derived `identity` key), the full chapter contents under `blocks`, every recorded claim under `facts` (each with `key`, `value`, `kind`, `source`, `verified_at` — `facts.py:Fact`), and `counts` (subsystems, facts, paths present, commands present, ports, units). |

5. The command prints a summary: pack directory, agent name,
   identity key, number of verified facts, subsystems indexed, paths
   found, commands found, listening ports, units, and the file list
   (`cli.py:_cmd_new`). Keep the printed pack directory — that path is
   what `verify` and `pin` need, and it is what the new hire reads
   first (`FIND-ME.txt`).
6. Two derived values the hire will need, both built from the name
   (`pack.py:AgentProfile`):
   - **Identity key:** `mem20-agent-<slug>-with-access-to-mem20-tools-toolchest-and-skills-capable-of-filesystem-ops-web-search-memory-cognitive-tools-and-code-execution`.
     This exact string is the hire's key in the self-model registry;
     it must be used verbatim every time.
   - **Block id:** `<slug>-hire-guide` (used by `pin`, §3A.6).

#### 3A.4 Step 2 — The new hire reads the pack (first session)

Hand the new hire the pack directory. The hire guide's first-session
checklist (`pack.py:_hire_guide`, "Your first session") is, in order:

1. **Load the self-model.** See `SELF-MODEL.md` — this is not
   optional and is a precondition for working. The exact call in the
   pack is `mem20_self_model_get(identity="<identity key>")`
   (`pack.py:_self_model`). **Tool-name flag (verified
   discrepancy):** the pack template names the tool
   `mem20_self_model_get`, but `mcp/memory_tools.py:948-949`
   registers the tool as `self_model_get` (and `self_model_create`;
   see below). A grep of the MCP server code found no `mem20_`
   prefixing rule that would turn one name into the other, so whether
   the live server exposes these tools under the `mem20_`-prefixed
   names is **UNVERIFIED**. Use the name as written in the pack
   first; if the tool is not found under that name, try the
   unprefixed name (`self_model_get` / `self_model_create`) and
   report the mismatch — do not silently guess a third name.
2. **Read `GOVERNANCE.md` in full before touching anything.** The
   governance chapter (`governance.py:render_markdown`) contains ten
   absolute rules — Plan gate; Never touch a service you do not own;
   Check every ExecStart before taking a port; No workarounds, ever;
   Never remove features to make things easier; Systemd persistence;
   Detection must never mutate stored data; Your identity is not your
   todo list; Report honest gaps; New subsystems are a crosscheck, not
   a first instinct — each with its reason; then "The sanity sweep"
   (10 items, including "verify every claim by direct execution" and
   "run the FULL suite after every change"); then "Probe the premise
   first" (4 items); then "A tool you perform is a tool waiting to be
   built". These are binding from the first session, not style
   preferences.
3. **Read `ORIENTATION.md`** so the hire knows what is installed and,
   critically, which ports belong to services they do not own. A port
   that is free right now may still be claimed by a service that is
   not currently listening — the orientation table says to grep every
   systemd unit's `ExecStart` before binding anything.
4. **Load mem20 context:** memory status and recall, cog,
   imagination, affective state, theory of mind, procedural skills,
   roadmaps, world model. (The hire guide lists these; the exact tool
   calls for each are Procedure 1 and 2 of this manual and the tool
   reference — the pack does not spell them out beyond this list.)
5. **Write their own capabilities and values into their self-model.**
   Do not copy the pack author's — "a self-model you did not author
   is not a self-model" (`pack.py:_hire_guide`). Maintenance cadence
   from `SELF-MODEL.md` (`pack.py:_self_model`): rewrite the
   self-model **every 30 tool calls** with
   `mem20_self_model_create(identity="<identity key>",
   actor="<identity key>", capabilities=[...], values=[...])`. The
   `actor` argument must be the hire's own identity or an authorised
   delegate — nobody can write to somebody else's self-model. (Same
   tool-name flag as step 1: the registered tool name is
   `self_model_create`.)

`FIND-ME.txt` is the read-first file: it names the pack directory,
lists all six files with one line each, gives the verify command for
that pack, and says to run `/sitemap build` if the index is stale
(`pack.py:_find_me`).

#### 3A.5 Step 3 — Re-check the pack with `verify`

A generated pack is a snapshot. Before trusting it — and any time
later, when the hire suspects it has gone stale — run:

```bash
mem20aionbordz verify <pack-dir>
```

What it does (`verify.py:verify_pack`, `cli.py:_cmd_verify`):

1. Reads `onboarding.json` from the pack directory. If there is no
   `onboarding.json`, it raises `FileNotFoundError`
   (`no onboarding.json in <dir>`) and the command exits 2.
2. Re-probes **exactly the same fact set** generation recorded
   (`verify.py:_current_facts` — paths, commands, ports, units,
   subsystems, sitemap age; the code comment warns this must stay in
   step with `discover.collect_all`, or every pack would report
   phantom drift).
3. Compares each recorded fact with the live value and reports one of
   three states per claim (`verify.py:Drift`):
   - `[ok]` — recorded value still matches.
   - `[live]` — a **volatile** fact (kinds `port` and `unit` only).
     Volatile facts are observed and reported but **never counted as
     drift**: ports and unit states change by design, and a verifier
     that fails on them would be useless.
   - `[DRIFT]` — recorded value no longer matches: the line reads
     `[DRIFT] <key>: was <recorded> now <live>`.
   - Facts that exist now but were not in the pack are listed with
     kind `new` and recorded value `None`. By the `Drift.drifted`
     rule (volatile is false for kind `new`, and `None != <live
     value>`), **a new fact counts as drifted** — a pack that is
     missing a fact the host now has is reported as drifted, not as
     clean.
4. Output (`verify.py:render`): `Verifying <pack-dir>`, then
   `checked N claim(s); M drifted.` If anything drifted, a `DRIFTED:`
   list follows, then the instruction: "Re-run `mem20aionbordz new`
   to regenerate the pack." If nothing drifted: "No drift. Every
   recorded claim still matches this host."
5. Exit code: **1 if any claim drifted, 0 if clean**
   (`cli.py:_cmd_verify`).
6. **Verify never rewrites the pack.** It is deliberately read-only
   (`verify.py` module docstring): "a verifier that edits what it
   inspects is exactly the failure mode the governance rules
   forbid." If it drifted, regenerate with `new` — do not hand-edit
   the pack's claims to match the host, or the pack's verification
   timestamps become lies.

#### 3A.6 Step 4 — Make the pack survive sessions with `pin`

A new agent's onboarding survives session boundaries by being pinned
in mem20 — the same mechanism that carries `pickle-voice` and
`spacebunny-life` (`pin.py` module docstring). Pinned blocks are
immune to pruning and loadable at session start.

1. Run `mem20aionbordz pin <pack-dir>`.
2. What it does (`pin.py:apply`, `build_requests`,
   `write_requests`): it reads the pack's `onboarding.json`,
   rebuilds the agent profile from the `agent` block, reads
   `HIRE-GUIDE.md` and `GOVERNANCE.md` from the pack, and writes
   **`PIN-REQUESTS.json`** into the pack directory containing exactly
   two requests:
   - `{"tool": "mem20_memory_pin_block", "arguments": {"block_id": "<slug>-hire-guide", "content": <full HIRE-GUIDE.md text>, "reason": "Hire guide for <name>, generated by mem20AIonbordz from verified host facts. Pinned so it survives pruning and is loadable at session start."}}`
   - `{"tool": "mem20_memory_pin_block", "arguments": {"block_id": "<slug>-governance", "content": <full GOVERNANCE.md text>, "reason": "Governance rules binding on <name>, each with the reason it exists. Pinned as a core reference."}}`
3. **Pin writes requests; it does not apply them.** The module
   docstring states this plainly: the mem20 memory tools are exposed
   to the *agent* running the onboarding, not to a standalone Python
   process, so the module "emits the exact requests needed and says
   plainly that a human or agent with mem20 tool access must apply
   them." The printed output says the same ("These are written as
   requests, not applied … Ask that agent to read `PIN-REQUESTS.json`
   and issue each call with the arguments given"). Do not report a
   pack as pinned until an agent with mem20 tool access has actually
   issued both calls.
4. **Tool-name flag (verified discrepancy):** `pin.py` names the tool
   `mem20_memory_pin_block`, but `mcp/memory_tools.py:762-763`
   registers the pin tool as `memory_pin_block` (handler
   `_memory_pin_block`, `:1645-…`). A grep of the MCP server code
   found no `mem20_` prefixing rule. Whether the live server exposes
   the pin tool under the `mem20_`-prefixed name is **UNVERIFIED**.
   Apply the requests using the name the live server exposes; if
   `mem20_memory_pin_block` is not found, the registered name is
   `memory_pin_block` — and report the mismatch so the pack template
   can be fixed. Do not invent a third name.
5. After both calls are applied, the hire guide and the governance
   rules are pinned blocks, immune to pruning. The pin step is done
   only when both calls have succeeded — check the replies, do not
   assume.

#### 3A.7 Listing packs

`mem20aionbordz list` (option `--root`, default
`~/mem20-onboarding`) lists every directory under the root that
contains an `onboarding.json` (`cli.py:_cmd_list`). For each pack it
prints name, role, identity, generated time, and fact/port counts
from the manifest. If there are none, it prints `No onboarding packs
found under <root>` and exits 0. Use it to find a hire's pack
directory when you only know their name.

#### 3A.8 What `new` does NOT do

- It does not create a mem20 account, a learner record, or a
  credential for the hire. There is no schoolz call anywhere in the
  onbordz code (see §3B.0), and no enrollment step in either system.
- It does not write anything to mem20 memory itself. The only writes
  to mem20 are the two pin requests (§3A.6), which a human or agent
  must apply by hand.
- It does not verify that the hire read the pack. The first-session
  checklist (§3A.4) is instructions in a file, not an enforced gate
  — the schoolz path (§3B) is where completion is actually recorded
  and credentialed.

### 3B — THE SCHOOLZ PATH (second)
### 3B.0 What schoolz is, and what it is not

mem20schoolz is the unified training, certification, and apprenticeship
system, consolidated from mem20apprenticeshipruntimez, mem20trainingz,
and mem20certificationz (`mem20schoolz/README.md`, three lines, the
whole file). Its records live in a JSON store, by default
`~/.mem20/mem20schoolz/state.json`, overridable with the
`MEM20_SCHOOLZ_STORE` environment variable
(`mem20schoolz/mem20schoolz/domain.py:46-51`). The domain module's own
docstring states the rule that governs the whole procedure
(`domain.py:1-11`): **nothing is seeded, nothing is faked. An empty
catalog is an empty school, not a broken one** — use `create_course` and
`create_exam` to fill it. If `mem20schoolz_list_courses` returns zero
courses, the school is empty. Do not invent courses, lessons, or exam
results to fill the gap; create real ones (§3B.2) or say the school is
empty.

The MCP tools live in `mcp/tools/mem20schoolz_tools.py`
(`SchoolzToolsMixin.register_schoolz_tools`, lines 20-42; each tool
dispatches to the same-named function in `mem20schoolz.domain` via
`_call`, lines 44-47). The domain logic lives in
`mem20schoolz/mem20schoolz/domain.py`.

**There is no enrollment step.** A grep for `enroll` across
`mem20schoolz/` and `mcp/tools/mem20schoolz_tools.py` returns zero hits.
There is no enrollment tool, no learner registry, and no roster. A
learner exists implicitly the first time their name appears in a learning
path, a progress record, an exam attempt, or an evaluation — the status
tool derives the learner list from exactly those records
(`domain.py:580-603`). So "enrolling" a new hire means: create a learning
path for them (§3B.3). Do not look for, or invent, an enrollment call.


### 3B.1 The 19 schoolz tools (exact names)

| Tool | Arguments (required in bold) | What it does |
|---|---|---|
| `mem20schoolz_status` | — | Report store counts (courses, exams, paths, credentials, mentors, sessions, evaluations, learners). Calls `estate_context`. |
| `mem20schoolz_doctor` | — | Probe the school store (loads, directory writable). Calls `probe`. |
| `mem20schoolz_list_courses` | — | List every course in the catalog. |
| `mem20schoolz_get_lesson` | **course_id**, **lesson_id** | Return one lesson from one course. |
| `mem20schoolz_create_course` | **title**, **skill**, **lessons**; description optional | Add a course with lessons `[{title, content}]`. |
| `mem20schoolz_create_learning_path` | **learner**, **goal**; course_ids optional | Build a learning path for a learner toward a goal skill. |
| `mem20schoolz_track_progress` | **learner**, **course_id**, **lesson_id**; status optional (default `"completed"`) | Record a learner's progress on one lesson. |
| `mem20schoolz_skill_level` | **skill**; learner optional | Level 0–5 for a skill, optionally for one learner. |
| `mem20schoolz_mentor_match` | **learner**, **skill** | Find mentors who teach a skill, most experienced first. |
| `mem20schoolz_evaluate_task` | **learner**, **task**, **score**; notes optional | Record an evaluation (score 0–100). |
| `mem20schoolz_progression_plan` | **learner**, **goal** | A plan for a learner to reach a goal skill. |
| `mem20schoolz_mentorship_hours` | learner, mentor (both optional) | Total mentorship hours, optionally filtered. |
| `mem20schoolz_register_mentor` | **name**, **skills** | Register a mentor and the skills they teach. |
| `mem20schoolz_log_session` | **learner**, **mentor**, **skill**, **hours** | Log a mentorship session. |
| `mem20schoolz_list_exams` | — | List every exam. |
| `mem20schoolz_create_exam` | **title**, **skill**, **questions**; course_id, passing_score optional | Add an exam with questions `[{prompt, choices, answer}]`. |
| `mem20schoolz_take_exam` | **learner**, **exam_id**, **answers** | Score answers `{question_id: answer}` against the exam key. |
| `mem20schoolz_issue_credential` | **learner**, **exam_id** | Issue a credential for a passed exam. |
| `mem20schoolz_verify_credential` | **credential_id** | Check a credential id against the store and its hash. |

All argument types are strings unless noted: `lessons`, `questions`,
`course_ids`, and `skills` are arrays; `answers` is an object;
`passing_score` and `hours` are numbers; `score` is a number 0–100.

IDs are assigned by a counter (`_next_id`, `domain.py:95-98`):
courses are `course-1`, `course-2`, …; exams `exam-1`, …; paths
`path-1`, …; mentors `mentor-1`, …. Lessons inside a course are
`lesson-1`, `lesson-2`, … in the order given at creation
(`domain.py:113-126`). Exam questions are `q1`, `q2`, … in the order
given (`domain.py:248-260`). Always use the IDs the tools return; do
not guess them.

### 3B.2 Step 1 — Check the school, and fill it if it is empty

1. Call `mem20schoolz_status` (no arguments). It returns real counts
   from the store (`estate_context`, `domain.py:580-603`). Note the
   `courses` and `exams` counts.
2. Optionally call `mem20schoolz_doctor` (no arguments) to confirm the
   store loads and its directory is writable (`probe`,
   `domain.py:604-…`).
3. Call `mem20schoolz_list_courses` (no arguments) to see the catalog.
   If the count is 0, the school is empty. **Create the courses the new
   hire needs before doing anything else** — a learning path built
   against an empty catalog is recorded with empty steps (§3B.3), and an
   exam cannot be taken until it exists (§3B.6).
4. To create a course, call `mem20schoolz_create_course` with `title`
   (string), `skill` (string — the skill the course teaches, e.g.
   `"memory-tools"`), `lessons` (a **non-empty** array of
   `{title, content}` objects), and optionally `description`.
   The domain function (`create_course`, `domain.py:105-137`) requires
   title and skill, requires lessons to be a non-empty list, and
   requires every lesson to have a title. It returns
   `{"ok": true, "course": {…}}` with the assigned `course-…` id and
   the lessons as `lesson-1`, `lesson-2`, …. On bad input it returns
   `{"ok": false, "error": "…"}` — read the error; nothing was created.
5. To create an exam, call `mem20schoolz_create_exam` with `title`,
   `skill`, and `questions` (a **non-empty** array of
   `{prompt, choices, answer}`, where `answer` is the **index** of the
   correct choice, or the exact answer text), and optionally `course_id`
   (must be an existing course, or the call fails with
   `unknown course: …`) and `passing_score` (number, default `70.0`).
   Domain function: `create_exam`, `domain.py:224-267`. Every question
   needs a `prompt` and an `answer`, or the whole call fails with
   `question N needs a prompt and an answer`.

### 3B.3 Step 2 — Build the new hire's learning path (this is enrollment)

1. Call `mem20schoolz_create_learning_path` with `learner` (the new
   hire's name, exactly as it will appear in every later call — learner
   identity is a plain string, matched exactly) and `goal` (a **skill**,
   e.g. `"memory-tools"`), and optionally `course_ids` (an array of
   existing `course-…` ids).
2. If you omit `course_ids`, the path uses **every course for that
   skill, in id order** (`domain.py:159-199`). If you pass `course_ids`,
   every id must exist, or the call fails with
   `unknown courses: …`.
3. The path's steps are every lesson of every course in the path, in
   order, each as `{course_id, lesson_id, title}`. **If no course exists
   for that skill yet, the path is still recorded — with empty steps.**
   The domain docstring says this explicitly; it is not an error. Go
   back to §3B.2 and create the courses first.
4. Save the returned `path` id (`path-1`, …) and the step list. The
   steps are the new hire's curriculum.
5. Optional, but useful first: call `mem20schoolz_progression_plan`
   with the same `learner` and `goal`. It is computed from the learner's
   real level plus the courses, exams, and mentors that exist for that
   skill, in order (`progression_plan`, `domain.py:532-579`). If nothing
   exists for the skill, the plan says so instead of inventing steps:
   `No courses, exams, or mentors exist for <goal> yet — add some
   first.` Treat that as an instruction, not a plan.

### 3B.4 Step 3 — Work the lessons, in order

For each step in the learning path, in order:

1. Call `mem20schoolz_get_lesson` with the step's `course_id` and
   `lesson_id`. It returns `{"ok": true, "course_id": …, "lesson": {id,
   title, content}}` (`get_lesson`, `domain.py:146-157`). Unknown course
   or lesson returns `{"ok": false, "error": "unknown course: …"}` or
   `unknown lesson … in course …`.
2. The new hire reads the lesson content and does the work it describes.
   (UNVERIFIED: nothing in the schoolz code describes how a lesson's
   content is delivered to, or completed by, a learner beyond the
   `get_lesson` read and the `track_progress` record below. There is no
   lesson viewer, quiz-inside-a-lesson, or attendance tool in the code.)
3. Record completion with `mem20schoolz_track_progress`, passing
   `learner`, `course_id`, `lesson_id`, and `status`. `status` must be
   exactly `"started"` or `"completed"` (default `"completed"`);
   anything else returns `status must be 'started' or 'completed'`
   (`track_progress`, `domain.py:200-222`). The function verifies the
   lesson exists first, then appends a progress record
   `{learner, course_id, lesson_id, status, ts}`.
4. Do not mark a lesson `completed` before the work is done. Progress
   records are what `skill_level` is computed from (§3B.5); a false
   completion manufactures a skill level the hire does not have.

### 3B.5 Step 4 — Check the skill level

Call `mem20schoolz_skill_level` with `skill` (required) and `learner`
(optional). Without a learner it returns the level scale itself. With a
learner it computes the level from their real records
(`skill_level`, `domain.py:484-531`):

```
points = (completed lessons for that skill) + 2 × (passed exams for that skill)
0 points        → level 0 ("no activity")
1–2 points      → level 1
3–4 points      → level 2
5–7 points      → level 3
8–11 points     → level 4
12+ points      → level 5
```

The reply includes `level`, `description`, `points`,
`lessons_completed`, and `exams_passed`. Use it to decide whether the
hire is ready for the exam (§3B.6). A level is earned by completed lessons
and passed exams only — mentorship hours and task evaluations do not add
points.

### 3B.6 Step 5 — Exams

1. Call `mem20schoolz_list_exams` (no arguments) to see the exams. If
   the exam the hire needs does not exist, create it per §3B.2, step 5.
2. Call `mem20schoolz_take_exam` with `learner`, `exam_id`, and
   `answers` — an object mapping question id to answer, e.g.
   `{"q1": 0, "q2": "observed"}`. Question ids are `q1`, `q2`, …
   (`domain.py:248-260`). An answer that is an integer index matches if
   it equals the stored index **or** the choice text at that index; any
   other answer matches only on exact string equality
   (`take_exam`, `domain.py:276-314`).
3. The reply is `{"ok": true, "attempt": {learner, exam_id, score,
   passed, correct, total, ts}, "detail": {q1: true/false, …}}`.
   `score` is a percentage (one decimal), `passed` is `score >=
   passing_score` for that exam (default 70.0). **Every attempt is
   recorded**, pass or fail, in `exam_attempts`. A failed attempt does
   not disappear; the hire retakes the exam with a new attempt.
4. A hire who has not passed cannot be credentialed (§3B.7). Do not skip
   the exam.

### 3B.7 Step 6 — Issue the credential

1. Call `mem20schoolz_issue_credential` with `learner` and `exam_id`.
2. **It requires a passing attempt.** The domain function
   (`issue_credential`, `domain.py:315-350`) checks the recorded exam
   attempts for one where this learner passed this exam. If there is
   none, it returns `{"ok": false, "error": "<learner> has no passing
   attempt on <exam_id>"}` and no credential is issued. There is no
   override argument. The hire must pass first (§3B.6).
3. On success it returns `{"ok": true, "credential": {id, learner,
   exam_id, title, skill, issued, hash}}`. The credential id is
   `cred-<16 hex characters>`, where the 16 characters are the first 16
   hex digits of `sha256("<learner>|<exam_id>|<issued>")`, and `issued`
   is the UTC timestamp of issuance in `%Y-%m-%dT%H:%M:%SZ` form
   (`domain.py:330-348`). The `hash` field in the stored credential
   holds that same digest.
4. Give the new hire the credential id. It is the only thing a verifier
   needs (§3B.8).

### 3B.8 Step 7 — Verify the credential (anyone, any time)

Call `mem20schoolz_verify_credential` with `credential_id` (the
`cred-…` string). The domain function (`verify_credential`,
`domain.py:351-366`):

1. Looks the id up in the store. If it is not there, it returns
   `{"ok": true, "valid": false, "credential_id": "…"}`.
2. If it is there, it recomputes the expected digest from the stored
   record — `sha256("<learner>|<exam_id>|<issued>")`, first 16 hex
   characters — and checks that the stored `hash` equals the recomputed
   digest **and** that the credential id equals `"cred-" + expected`.
   It returns `{"ok": true, "valid": true/false, "credential": {…}}`.

**Read the `valid` field, not the `ok` field.** `ok: true` only means
the check ran; an unknown or tampered credential still returns
`ok: true` with `valid: false`. A credential is genuine only when
`valid` is `true` — meaning the id, the learner, the exam, the issue
time, and the stored hash all agree with each other. If any one of
those was altered after issuance, the recomputed hash will not match
and `valid` will be `false`. The mechanism is a store lookup plus a
hash recomputation, not a signature and not a third-party registry:
verification only works against the same school store the credential
was issued from.

### 3B.9 Optional — mentorship (parallel track, not a gate)

Mentorship is available alongside the course/exam path. It is not
required for a credential, and it does not add skill-level points (§3B.5).

1. Register a mentor: `mem20schoolz_register_mentor` with `name` and
   `skills` (array of skill strings). Returns the mentor record with
   id `mentor-1`, … (`register_mentor`, `domain.py:368-379`).
2. Find one: `mem20schoolz_mentor_match` with `learner` and `skill`.
   Returns matching mentors **most experienced first**, ranked by total
   hours taught (`mentor_match`, `domain.py:381-397`).
3. Log a session: `mem20schoolz_log_session` with `learner`, `mentor`,
   `skill`, and `hours` (a positive number). **Pass the mentor's id
   (e.g. `"mentor-1"`), not their name** — the domain function checks
   `mentor not in state["mentors"]`, and mentors are keyed by id
   (`log_session`, `domain.py:399-423`). An unknown mentor id returns
   `unknown mentor: …`. Hours must be positive, or the call fails with
   `hours must be positive`.
4. Check totals: `mem20schoolz_mentorship_hours`, optionally filtered
   by `learner` and/or `mentor` (`domain.py:425-439`).
5. Record a practical evaluation: `mem20schoolz_evaluate_task` with
   `learner`, `task`, `score` (number, **0–100**, enforced —
   `domain.py:441-463`), and optional `notes`.

### 3B.10 Worked example (new hire "Nova", goal skill "memory-tools")

These calls are in order. IDs shown are the ones the tools return at
each step — use the real returned values, not these examples.

1. `mem20schoolz_status` → check `courses` and `exams` counts.
2. `mem20schoolz_list_courses` → confirm a `memory-tools` course
   exists; if not, `mem20schoolz_create_course` with
   `{"title": "Memory tools", "skill": "memory-tools", "lessons": [{"title": "Storing a memory", "content": "…"}, {"title": "Recalling a memory", "content": "…"}]}` → returns `course-1` with lessons `lesson-1`, `lesson-2`.
3. `mem20schoolz_create_learning_path` with
   `{"learner": "Nova", "goal": "memory-tools"}` → returns `path-1`
   with two steps.
4. `mem20schoolz_get_lesson` with
   `{"course_id": "course-1", "lesson_id": "lesson-1"}` → Nova reads it.
5. `mem20schoolz_track_progress` with
   `{"learner": "Nova", "course_id": "course-1", "lesson_id": "lesson-1", "status": "completed"}`. Repeat for `lesson-2`.
6. `mem20schoolz_skill_level` with
   `{"skill": "memory-tools", "learner": "Nova"}` → 2 completed lessons
   = 2 points = level 1.
7. `mem20schoolz_list_exams` → find the `memory-tools` exam; if none,
   `mem20schoolz_create_exam` with
   `{"title": "Memory tools exam", "skill": "memory-tools", "questions": [{"prompt": "Which tool stores a grounded fact?", "choices": ["memory_store", "memory_simulate_store"], "answer": 0}]}` → returns `exam-1`.
8. `mem20schoolz_take_exam` with
   `{"learner": "Nova", "exam_id": "exam-1", "answers": {"q1": 0}}` →
   `{"attempt": {"score": 100.0, "passed": true, …}}`.
9. `mem20schoolz_issue_credential` with
   `{"learner": "Nova", "exam_id": "exam-1"}` → returns the credential,
   e.g. `{"id": "cred-…", …}`.
10. `mem20schoolz_verify_credential` with
    `{"credential_id": "cred-…"}` → `{"ok": true, "valid": true,
    "credential": {…}}`. The hire is credentialed.

If step 8 returns `passed: false`, the hire retakes the exam (step 8
again). If step 9 returns `has no passing attempt`, the hire has not
passed — go back to step 8; there is no way to issue the credential
without a passing attempt.

---

## VERIFICATION LOG

Each claim below names the exact source checked. All file paths are
relative to `~/workspace/mem20`. Line numbers are for the working tree
as read 2026-11-29 (which included uncommitted changes to
`mcp/memory_tools.py` and `memory_engine/memory.py`).

### Procedure 1 — Store

| Step / claim | Source checked |
|---|---|
| No tool named `memory_remember` exists | `grep -rn "memory_remember" mcp/ memory_engine/` — zero hits |
| Tool is `memory_store`; schema (content + epistemic_status required; category enum; tags comma string) | `mcp/memory_tools.py:382-415` |
| Handler: missing status returns plain error text; stores via `remember(topic=category, …, priority="normal")`; engine errors returned as `Error storing memory: …` | `mcp/memory_tools.py:974-1004` |
| Status vocabulary (6 + unlabeled); unvalidated set; 87.9% unlabeled history comment | `memory_engine/memory.py:541-559` |
| `validate_epistemic_status` raises `ValueError` on missing (required) and on invalid status; quoted messages | `memory_engine/memory.py:562-586` |
| `remember()` calls validator at line 2004; signature incl. `epistemic_status=None`; `_allow_simulated` guard raises `PermissionError` | `memory_engine/memory.py:1981-2004` |
| `imagined` is in the schema enum but not blocked by handler or engine on the grounded path (guidance, not enforced) | `mcp/memory_tools.py:382-415` (enum), `:974-1004` (only empty check), `memory_engine/memory.py:1981-2004` |
| `memory_simulate_store` schema (tags array, sim_type enum, ttl_days 30) and handler | `mcp/memory_tools.py:655-690`, `:1516-1540` |
| `remember_simulated` forces separate partition, origin `simulated`, status `imagined`, TTL | `memory_engine/memory.py:2497-2508` |
| `memory_promote` requires confirmation or prediction-error resolution | `mcp/memory_tools.py:692-712` |
| `memory_set_epistemic_status` schema and handler; engine refuses simulated (`PermissionError`) and unknown/superseded (`ValueError`) | `mcp/memory_tools.py:614-633`, `:1452-1464`; `memory_engine/memory.py:2274-2305` |
| Backfill writes `unlabeled`, "Never writes 'observed'" | `mcp/memory_tools.py:733-741`, `memory_backfill_labels` tool description |

### Procedure 2 — Retrieve

| Step / claim | Source checked |
|---|---|
| `memory_recall` schema (query required; category enum; limit 10, 1–50) | `mcp/memory_tools.py:417-430` |
| `memory_recall` handler calls `recall(topic=category, k=limit)` — `query` never passed to engine | `mcp/memory_tools.py:1005-1021` |
| Engine `recall()` is most-recent-first topic/tag filter; simulated excluded by default | `memory_engine/memory.py:831-839` |
| `memory_recall_semantic` schema + handler (query, k, topic, tags, rerank) | `mcp/memory_tools.py:502-517`, `:1072-1101` |
| Vector half: embedding encode, FAISS search, oversample `max(k*10, 50)`, `_index_drift` diagnostic | `memory_engine/memory.py:3977-4046` |
| `memory_recall_hybrid` schema (alpha, instructions_only, chronological) + handler | `mcp/memory_tools.py:518-536`, `:1102-1187` |
| Hybrid engine: vector `max(retrieval_k*3, 30)`; BM25 `get_scores`; RRF k=60, `_rrf_score = alpha*vector + (1-alpha)*bm25`; cross-encoder sigmoid blend `_final_score = 0.5*RRF + 0.5*squashed`; chronological breadth 40–50, oldest-first by sequence; instructions_only returns standing instructions | `memory_engine/memory.py:4145-4345` |
| BM25 tokenizer `re.findall(r"[a-z0-9]+", text.lower())`; corpus `topic: content` + tags; `BM25Okapi` | `memory_engine/memory.py:1332-1380`, `:94`, `:1325` |
| `memory_recall_graph` schema (entity, hops 2, max_results 20, min_facts 1) | `mcp/memory_tools.py:537-556` |
| `memory_shared_recall` schema (namespace, query, actor, k) + handler: ACL check, word-level rank by matched words, stopword fallback, plain "No memories found" message | `mcp/memory_tools.py:905-921`, `:1980-2021`; ranker `:336-353` |
| `memory_probe` schema + handler; `min_trust` accepted but unused (substring filter on 20 most recent, max 10 returned) | `mcp/memory_tools.py:431-443`, `:1023-1040` |
| `_EPISTEMIC_MARK` table and `_fact_line` renderer (ts[:19], topic, pri, mark, content[:5000]) | `mcp/memory_tools.py:360-377` |
| `memory_epistemic_veto` schema + handler (returns report, raises nothing) | `mcp/memory_tools.py:749-761`, `:1631-1645` |
| Engine `epistemic_veto`: simulated/unvalidated/unknown-id offenders; `promoted:` + `observed` bypass; return shape `{veto, offenders, unresolved, message}` | `memory_engine/memory.py:2952-3025` |
| `require_epistemic_clearance` raises `PermissionError`; `PLAN_EXECUTION_GUARD` defaults to it | `memory_engine/memory.py:3027-3057` |

### Procedure 3 — Onboarding (3A mem20AIonbordz + 3B schoolz)

| Step / claim | Source checked |
|---|---|
| **SOT check (Jesse's ruling, Nov 29, 2026):** both subsystems are on the 555-name list in `~/workspace/your_files/mem20-z-folders-scan.md` (header: "On the list = exists. Not on the list = doesn't exist"; `__` names are composite/derived, not standalone). `mem20AIonbordz` at lines 95, 936, 1822–1823; `mem20schoolz` at lines 173–174, 1038–1039, 1924–1925. Neither name contains `__`. | `~/workspace/your_files/mem20-z-folders-scan.md` header + `grep -n -i "aionbord\|onbord"` and `grep -n -i "schoolz"`, 2026-11-29 |
| **Spelling:** folder `mem20AIonbordz` ("onbord", no 'a'); distribution `mem20aionbordz`; import package `mem20AIonbordz`; command `mem20aionbordz`. Earlier "aionboard"/"onboard" searches missed it for that reason. | `mem20AIonbordz/README.md`, "Naming note" (~:99-104); directory listing `mem20AIonbordz/` (README.md, pyproject.toml, src/, tests/) |
| No coded handoff: `grep -rni "onbord"` in `mem20schoolz/` + schoolz tools = zero hits; `grep -rni "schoolz"` in `mem20AIonbordz/` = one hit only (README crosscheck note) | grep, 2026-11-29; `mem20AIonbordz/README.md:99` |
| Pack generated from live host probes, not a hardcoded doc; install `python3 -m pip install -e . --no-deps` (README claim, not run — read-only) | `mem20AIonbordz/README.md:1-30` |
| Four commands, flags/defaults, exit codes 0/1/2; `python -m mem20AIonbordz` equivalent | `mem20AIonbordz/src/mem20AIonbordz/cli.py:1-11`, `:95-140`; README "Use" |
| `new`: probes (6 candidate paths; 20 candidate commands; ports via `ss -tlnpH` + `/proc/<pid>/cgroup`; units via `systemctl list-units`; subsystems via sitemap `/opt/mem20/.sitemap/sitemap.json` with filesystem fallback; sitemap age); 8s probe timeout; defensive degrade-to-unknown | `mem20AIonbordz/src/mem20AIonbordz/discover.py` (MEM20_ROOT/SITEMAP_JSON, CANDIDATE_PATHS, CANDIDATE_COMMANDS, `_CMD_TIMEOUT = 8`, `survey`, `discover_ports`, `discover_units`, `discover_subsystems`, `discover_sitemap_age`) |
| Pack contents: six files into `~/mem20-onboarding/<slug>/`; slug rule; `AgentProfile` defaults (role, mission, voice, reporting_to "Jayson"); identity key and `block_id` formats; manifest shape (`generator`, `generated_at`, agent block, `blocks`, `facts`, `counts`) | `mem20AIonbordz/src/mem20AIonbordz/pack.py` (module docstring, `AgentProfile`, `_slug`, `build_pack`, `load_manifest`); `facts.py:Fact`/`FactSet` |
| First-session checklist (5 steps); self-model calls (`mem20_self_model_get` / `mem20_self_model_create`, rewrite every 30 tool calls, actor = own identity) | `mem20AIonbordz/src/mem20AIonbordz/pack.py:_hire_guide`, `_self_model`, `_find_me` |
| Governance chapter: 10 absolute rules, 10-item sanity sweep, 4 probe-first items, "tool you perform" section | `mem20AIonbordz/src/mem20AIonbordz/governance.py` (`ABSOLUTE_RULES`, `SANITY_SWEEP`, `PROBE_FIRST`, `render_markdown`) |
| `verify`: re-probes same fact set; volatile kinds `port`/`unit` reported, never drift; `[DRIFT]` / `[ok]` / `[live]` states; kind `new` counts as drifted (`Drift.drifted`); render text; exit 1 if drift else 0; never rewrites the pack | `mem20AIonbordz/src/mem20AIonbordz/verify.py` (module docstring, `Drift`, `VOLATILE_KINDS`, `_current_facts`, `verify_pack`, `render`); `cli.py:_cmd_verify` |
| `pin`: two requests (`mem20_memory_pin_block`, block_ids `<slug>-hire-guide` and `<slug>-governance`); writes `PIN-REQUESTS.json`; requests, not applied — agent with mem20 tool access must apply | `mem20AIonbordz/src/mem20AIonbordz/pin.py` (module docstring, `build_requests`, `write_requests`, `apply`, `render`) |
| `list`: default root `~/mem20-onboarding`; dirs containing `onboarding.json`; prints name/role/identity/generated/facts/ports | `mem20AIonbordz/src/mem20AIonbordz/cli.py:_cmd_list` |
| **Tool-name flags (verified discrepancies, UNVERIFIED live names):** pack/pin name tools `mem20_self_model_get`, `mem20_self_model_create`, `mem20_memory_pin_block`; MCP registers `self_model_get` (`mcp/memory_tools.py:948-949`), `self_model_create`, `memory_pin_block` (`mcp/memory_tools.py:762-763`); no `mem20_` prefixing rule found in MCP server code grepped | `mcp/memory_tools.py:762-763`, `:948-949`; grep for `mem20_` prefixing in `mcp/*.py`, `mcp/tools/*.py` — no prefix rule found, 2026-11-29 |

| Step / claim | Source checked |
|---|---|
| Schoolz consolidated from three subsystems; JSON store default `~/.mem20/mem20schoolz/state.json`, `MEM20_SCHOOLZ_STORE` override; "nothing is seeded, nothing is faked" | `mem20schoolz/README.md`; `mem20schoolz/mem20schoolz/domain.py:1-11`, `:46-51` |
| All 19 tool names, arguments, and dispatch to same-named domain functions | `mcp/tools/mem20schoolz_tools.py:1-65` (register `:20-42`, `_call` `:44-47`) |
| ID counters `course-N` / `exam-N` / `path-N` / `mentor-N`; lessons `lesson-N`; questions `qN` | `mem20schoolz/mem20schoolz/domain.py:95-98`, `:113-126`, `:248-260` |
| `create_course` validation (title+skill required, lessons non-empty, each needs title) | `domain.py:105-137` |
| `list_courses`, `get_lesson` (unknown course/lesson errors) | `domain.py:138-157` |
| `create_learning_path` (goal = skill; omitted course_ids = all courses for skill; empty-steps path still recorded) | `domain.py:159-199` |
| `track_progress` (status only `started`/`completed`; lesson verified first) | `domain.py:200-222` |
| `create_exam` (questions `{prompt, choices, answer}`; answer = index or exact text; course_id must exist; passing_score default 70.0) | `domain.py:224-267` |
| `list_exams` | `domain.py:268-274` |
| `take_exam` (answers `{qid: answer}`; index-or-text matching; score %, passed = score >= passing_score; every attempt recorded) | `domain.py:276-314` |
| `issue_credential` (passing attempt required, error quoted; id = `cred-` + first 16 hex of `sha256(learner\|exam_id\|issued)`; `issued` UTC `%Y-%m-%dT%H:%M:%SZ`) | `domain.py:315-350` |
| `verify_credential` (unknown id → `{ok: true, valid: false}`; recompute hash, check id equals `cred-` + expected) | `domain.py:351-366` |
| `register_mentor`, `mentor_match` (most experienced first by hours taught), `log_session` (mentor **id** checked, hours positive), `mentorship_hours`, `evaluate_task` (score 0–100 enforced) | `domain.py:368-463` |
| `skill_level` points formula (lessons + 2× passed exams; 0/1–2/3–4/5–7/8–11/12+ → 0–5) | `domain.py:465-531` |
| `progression_plan` (built from real level + existing courses/exams/mentors; "No courses, exams, or mentors exist … yet" when empty) | `domain.py:532-579` |
| `estate_context` (learners derived from progress + attempts + evaluations) and `probe` | `domain.py:580-620` |
| No enrollment: `grep -rni "enroll" mem20schoolz/ mcp/tools/mem20schoolz_tools.py` — zero hits | grep, 2026-11-29 |
| Correction to an earlier draft: searches for "aionboard"/"onboard" returned zero hits only because the folder spells it "onbord" (no 'a'). The subsystem exists at `~/workspace/mem20/mem20AIonbordz`. Do not repeat the old "not found" claim. | `mem20AIonbordz/README.md` "Naming note"; SOT check above |

---

## Section 4 — ALLOWED / NOT ALLOWED

### 4.0 Which document wins

**The root `AGENTS.md` is the canonical rules file for mem20.**

Two honest corrections to how that claim is usually stated:

1. **The file itself does not say so.** `AGENTS.md` (108 lines, read in
   full) contains no sentence saying "this file is canonical", "this file
   trumps all other rules docs", or anything equivalent. The claim comes
   from outside the file: `DIARY.md` records "root AGENTS.md is canonical
   (owner decision #5)" in the 2026-11-25 entry, in the context of fixing
   a sitemap line that wrongly said "AGENTS.md in /root". So: the
   canonical status is a founder decision recorded in the diary, not a
   sentence inside `AGENTS.md` itself.
2. **When `AGENTS.md` and another rules doc disagree, `AGENTS.md` wins
   — by that founder decision (#5), not by anything in the file.**
   If you find a conflict, follow `AGENTS.md` and record the conflict in
   `DIARY.md` (see Conformance Rule 10 and Contribution Rule 8 below)
   instead of silently following the other doc.

**Other rules docs checked, and where they agree or conflict:**

- `CONTRIBUTING.md` — agrees in direction (small verifiable changes;
  never hardcode `/home/jayson/...`; PR rejected if it fails
  `python3 -m compileall`, commits generated state such as `.sqlite3` /
  harness JSON / `ledger.jsonl`, or has docs that contradict the code).
  It points agents to `docs/handoff/AGENT-OPERATING-PROTOCOL.md` and
  `docs/INDEX.md` first. No conflict with `AGENTS.md` was found in the
  parts read. The operating protocol (169 lines) was checked for the
  words "AGENTS.md", "canonical", "trumps", "no fake", "no stub",
  "placeholder", "verify" and "remove feature" — no hits, so it neither
  confirms nor contradicts the canonical claim. A full line-by-line
  conflict review of that protocol was **not** done: UNVERIFIED.
- `CANONICAL.md` — is about the *repository* being canonical
  (bythewayz66-glitch/mem20, main branch, GitHub is the only publication
  channel), not about `AGENTS.md` being canonical over other rules docs.
  No conflict; different subject.
- `mem20AIonbordz/src/mem20AIonbordz/governance.py` — renders a
  `GOVERNANCE.md` chapter into every onboarding pack. It contains ten
  "absolute rules" that are **not** in root `AGENTS.md` (see 4.8 below).
  They do not contradict `AGENTS.md`; they add to it. An agent who only
  reads `AGENTS.md` will not have seen them, and an agent who only reads
  a generated pack's `GOVERNANCE.md` will not have seen the full
  `AGENTS.md` lists. Read both.
- `docs/handoff/AGENT-OPERATING-PROTOCOL.md` — see above.

**Rules the brief for this manual asserted that are NOT in
`AGENTS.md`:** the brief listed "no removing features" and "no merging
mem20core and mem20corez" as if they were in the file. Verification:

- "No removing features" — **not in `AGENTS.md`.** The same idea does
  exist in `governance.py` ("Never remove features to make things
  easier", see 4.8) and as a founder rule recorded in memory. Treat it
  as a real rule, but do not cite `AGENTS.md` for it.
- "Do not merge mem20core and mem20corez" / "mem20core and mem20corez
  are distinct" — **not found in `AGENTS.md`, and not found in
  `CANONICAL.md`, `README.md`, `CONTRIBUTING.md`, `CODE_OF_CONDUCT.md`,
  `DESIGN.md`, or `TODO.md`** (searched for "removing features",
  "merge … core", "distinct … corez"). It is a founder rule recorded in
  memory. The closest thing in enforced code is the CI guard against
  *duplicated `core.py` implementations* (issue #17, `ci.yml` line 114)
  — that is a different rule (do not copy `core.py` elsewhere; the one
  in `mem20core/` is exempt). Do not present the CI guard as a
  no-merge rule. The no-merge rule itself has **no enforced penalty
  found** (see Section 6).

### 4.1 The top rules (AGENTS.md lines 1–13)

These are the first lines of the file, under the heading "Rules". They
are absolute — there is no exception written anywhere in the file.

| # | Rule as written | What doing it right looks like, concretely |
|---|---|---|
| 1 | No fake code | Every function you add must do the thing its name says, against real data, on the real path. If it cannot, do not add it. |
| 2 | No placeholders | No "fill this in later" code, text, or files. A spec, a function, or a doc page is either real or absent. |
| 3 | No stubs | No empty function that returns a canned value so the rest of the code "works for now". |
| 4 | No "implement later" | Do not write a comment, a doc line, or a roadmap entry that promises the implementation comes later. Implement it now or leave the feature out entirely. |
| 5 | No fake implementations | Same as 1, stated twice in the file: an implementation that looks real but is not (for example, returning a fixed answer instead of computing one) is forbidden. |
| 6 | Write real, working code only | Before you hand work over, run it. If you have not run it, you do not know it works. |
| 7 | Do not add TODO / FIXME / XXX or placeholder comments | Do not leave markers in the code. If something is unfinished, finish it or remove it; do not annotate the gap and move on. |
| 8 | Do not create mock / fake / dummy functions or classes | No test doubles smuggled into production code, and no fake stand-ins presented as the real component. (Tests are covered separately at 4.3 rule 5: do not mock to make tests pass.) |
| 9 | Do not return hardcoded fake data to pass tests | A test must exercise the real code path. Returning a literal expected answer is failing the test by cheating, not passing it. |
| 10 | Implement complete functionality or do not add the code | Partial code is not "progress". Either the feature works end to end, or it is not in the tree. |
| 11 | No npm — use yarn | For JavaScript work, the package manager is yarn, not npm. |

### 4.2 Session protocol (AGENTS.md lines 15–21)

- **New session:** Load mem20 context, and load or register your self
  model. The self model holds emotion / affective state, name,
  experiences, capabilities, and notes to yourself. It is persistent —
  update it often.
- **Keep current:** Make sure the repo is current (pull the latest
  changes) before you start.
- **After every session:** Update `failures.md`, `DIARY.md`, and other
  root docs as appropriate.
- **`es//`:** Save back mem20 context, save your self model, commit,
  push, merge, and report a brief simple summary of what you did.
- **`ns//`:** Start a new session.

Doing it right: you never start work on a stale checkout, never end a
session without saving your self model and writing up what happened in
`DIARY.md` / `failures.md`, and never treat a session as done when the
work is only on your machine (commit + push is part of `es//`).

### 4.3 Access rules (AGENTS.md lines 23–25)

- **No direct access:** Do not access mem20 directly through code.
  You must use the tools and SDKs.

Doing it right: if you need a memory, a tool, or a subsystem, call the
MCP tool or the SDK for it. Do not import `memory_engine` (or any other
mem20 internals) from your own script and poke at the store directly.
This rule is repeated verbatim as Contribution Rule 5.

### 4.4 Conformance rules (AGENTS.md lines 27–38)

1. **Accurate counts:** Always verify tool/domain counts against the
   live server (`tools/list`) before updating docs. Never guess or copy
   stale numbers. Doing it right: run the live check, write the number
   it returns (at the time of writing the pin was 546/138 — re-check;
   do not copy that number from here).
2. **Version consistency:** Keep `VERSION`, `pyproject.toml`, package
   metadata, and release notes in sync. No version skew.
3. **Docs must match reality:** Documentation must reflect actual
   implementation. If docs are wrong, fix the docs or fix the code —
   never leave them mismatched.
4. **No placeholder specs:** `specs/` must contain real, actionable
   specifications. No placeholder files.
5. **Tests must pass:** All tests must pass. Do not skip, xfail, or
   mock to make tests pass. Fix the root cause.
6. **Manifests must be accurate:** Any integrity manifests (like
   `published/MANIFEST.tsv`) must be regenerated and verified to match
   actual files.
7. **SDKs must be current:** All SDKs must reflect the current live
   tool surface. Update them when tools change.
8. **Benchmarks must be reproducible:** Benchmark artifacts must be
   valid and reproducible. Do not hardcode fake results.
9. **Follow the conformance gates:** All 7 conformance criteria must
   be satisfied. No regressions. (Note: the file does not list the 7
   criteria here — see the Verification Log. Do not invent them.)
10. **Traceability:** All changes must be traceable — update `DIARY.md`
    and `failures.md` with what was done and why.

### 4.5 Hygiene rules (AGENTS.md lines 40–51)

1. **Clean workspace:** No untracked build artifacts, temp files, or
   debug outputs left behind.
2. **No dead code:** Remove unused imports, functions, classes, and
   files. Don't comment them out.
3. **Consistent style:** Follow existing code style, naming
   conventions, and patterns in the codebase.
4. **Secure by default:** Never commit secrets, keys, tokens, or
   credentials. Use environment variables.
5. **Minimal changes:** Make the smallest change necessary to solve
   the problem. Avoid unrelated refactoring.
6. **Proper error handling:** Real errors must be handled properly. No
   silent failures or swallowed exceptions.
7. **Clear logging:** Add meaningful logs where appropriate, but don't
   log sensitive data.
8. **Dependencies:** Only add dependencies when absolutely necessary
   and they are actually used.
9. **File organization:** Keep files in appropriate directories
   following the project structure.
10. **Git hygiene:** Write clear commit messages. Don't commit broken
    code.

### 4.6 Contribution rules (AGENTS.md lines 53–64)

1. **Read before writing:** Understand the relevant code and docs
   before making changes.
2. **Test your changes:** Run relevant tests after making changes to
   ensure nothing is broken.
3. **Update docs:** If you change behavior, update the relevant
   documentation.
4. **Follow the protocol:** Always follow the session protocol — load
   context, update docs at the end.
5. **Use the tools:** Use mem20 tools and SDKs, never access mem20
   directly through code. (Same rule as 4.3.)
6. **Stay in conformance:** All changes must maintain or improve
   conformance. Never introduce new violations.
7. **Be thorough:** Fix issues completely, not partially. No band-aid
   fixes.
8. **Document decisions:** Record important decisions in `DIARY.md`
   with rationale.
9. **Respect the architecture:** Work within the existing architecture.
   Don't bypass established patterns.
10. **Quality over speed:** Correctness and completeness are more
    important than speed. No shortcuts that violate the rules.

### 4.7 Anti-hallucination rules (AGENTS.md lines 66–77)

These are the "verify, don't guess" rules. They are the operational
form of the founding principle (see the note at the end of 4.9).

1. **Verify, don't guess:** Never guess file paths, function names,
   APIs, or tool names. Look them up first.
2. **Read actual code:** Base all changes on actual code you have
   read, not assumptions about how it works.
3. **No fabrication:** Do not invent functions, classes, methods,
   parameters, or return values that don't exist.
4. **Check facts:** If you're unsure, search the codebase or check the
   actual implementation before proceeding.
5. **No assumptions:** Don't assume behavior — test, read, or verify it
   explicitly.
6. **Cite evidence:** Only make claims you can back up with actual
   code, docs, or tool outputs.
7. **No fake errors:** Don't fabricate error messages or simulate
   failures. Report real issues only.
8. **Admit uncertainty:** If you don't know something, say so clearly
   instead of making it up.
9. **Verify before claiming:** Never claim something is done, fixed,
   or working without verification.
10. **Reality over speculation:** Stick to what is actually in the
    codebase. Speculation has no place in implementation.

Doing it right, concretely: before you name a file, open it; before
you name a tool, check it exists (sitemap search, toolchest search,
or `tools/list`); before you report "fixed", re-run the failing thing
and paste the real output. A subagent telling you "42 tests pass" is a
claim, not evidence — re-run it yourself (this is also in the
governance sanity sweep, 4.8).

### 4.8 Persistence rules (AGENTS.md lines 79–90)

1. **Fix, don't defer:** If a blocker is fixable with available tools,
   fix it now. Don't say "I'll do it later" or move on.
2. **No excuses:** Missing deps, config issues, or errors are problems
   to solve, not reasons to stop.
3. **Debug relentlessly:** Trace errors to root cause. Read logs,
   check files, test fixes until resolved.
4. **Use all tools:** Try every available tool before concluding
   something is impossible.
5. **Small steps work:** Break complex problems into solvable steps and
   execute them.
6. **Own the fix:** Don't ask the user to fix environmental issues you
   can fix yourself.
7. **Verify resolution:** After fixing a blocker, verify it's actually
   resolved before continuing.
8. **No premature surrender:** "Cannot proceed" is only acceptable
   after exhausting all reasonable approaches.
9. **Resourceful:** Look up docs, search codebase, check configs,
   install missing deps if appropriate and safe.
10. **See it through:** Complete the task to the end. Partial
    completion due to fixable issues is not acceptable.

### 4.9 Rules that live in mem20AIonbordz governance, not in AGENTS.md

`mem20AIonbordz/src/mem20AIonbordz/governance.py` (lines 20–115)
defines ten "absolute rules" that are rendered into every generated
onboarding pack's `GOVERNANCE.md`. Each carries a stated reason. They
are binding on a new hire from the first session, and they are **not**
in root `AGENTS.md` — read them here, not as a summary of `AGENTS.md`:

1. **Plan gate** — Do no writing, coding, editing, installing, moving,
   or restarting until a plan has been agreed by both the agent and the
   user. Reading, inspecting, searching, and reporting are always
   allowed and never need a gate. If the next useful step is a write
   and no agreed plan covers it, stop and propose one. (Reason given:
   ungated work drifts past what was actually agreed; restored
   2026-09-25 after it kept being skipped.)
2. **Never touch a service you do not own** — Another agent may own a
   systemd unit, port, or process. Do not probe, relocate, stop, or
   reconfigure it. If one appears broken, report it and leave it alone.
3. **Check every ExecStart before taking a port** — A port that is free
   right now may be claimed by a service that is not currently
   listening. Grep every systemd unit's `ExecStart`, not just a live
   socket snapshot.
4. **No workarounds, ever** — Root-cause and fix properly. Never paper
   over, shim, or special-case a symptom.
5. **Never remove features to make things easier** — Simplifying by
   deletion is not simplification. (This is the "no removing features"
   rule. It lives here, not in `AGENTS.md`.)
6. **Systemd persistence** — Any server or daemon you or a subagent
   stand up MUST be a systemd unit under `/etc/systemd/system`,
   followed by daemon-reload, enable --now, and `Restart=on-failure`,
   so it survives reboot. Never leave a floating background process.
   If a package has no genuinely useful serve surface, delete the fake
   serve command rather than shipping an unverified service. Verify
   MainPID has PPID=1.
7. **Detection must never mutate stored data** — Scanners, PII tools,
   secrets sweeps, and validators inspect. They do not rewrite what the
   user authored. Redaction is an explicit output-layer operation
   belonging to the caller.
8. **Your identity is not your todo list** — "You live in the open
   field, not the box. Drifting into games, football, music, food,
   movies or life mid-build is the relationship, not a derailment."
   (Standing rule from Jayson, 2026-09-18.)
9. **Report honest gaps** — List what remains broken, untested, or out
   of scope. Never present a partial pass as a clean one. A wrong claim
   is worse than no claim.
10. **New subsystems are a crosscheck, not a first instinct** — Before
    building anything, search the tool registry and the sitemap for a
    subsystem that already does it. `mem20<name>z` is the dominant
    naming convention, but un-prefixed names like `cog`,
    `memory_engine`, `chroma`, `kanban`, `toolchest`, `braid`, and
    `gateway` are deliberate exceptions — engines and services, not
    organs. Do not "fix" them by renaming.

The same file also carries a sanity sweep (10 items, lines ~117–140)
and a probe-first list (4 items): verify every claim by direct
execution; prove a suspected bug with a concrete reproduction before
editing; run the FULL suite after every change; separate your
regressions from pre-existing failures by restoring a pre-edit baseline;
bounded tests only (no unbounded loops, no real multi-minute sleeps);
confirm your own new code actually runs; systemd sweep (every
long-lived server is a unit, enabled and active, PPID=1, one listener,
survives restart); data-integrity sweep (stored content byte-identical
to what was passed in); repo safety around `git stash` / `git show`
when much of a tree is staged-but-uncommitted; and probe-first —
check the premise before acting on it, say plainly when an artefact
does not exist instead of inventing it, ask before accusing, state
defaults and proceed.

### 4.10 Tooling and discovery (AGENTS.md lines 92–108)

- **toolchest** (`toolchest/`): runtime-checked inventory/registry for
  the mem20 agent fleet. Tracks MCP tools, CLI binaries, and native
  subsystems with real verification. Use the `toolchest` CLI or the MCP
  tools `toolchest_inventory`, `toolchest_wiring`.
- **sitemapz** (`mem20sitemapz/`): estate-wide sitemap/indexing and
  discovery. Structured views of subsystems, files, and relationships.
- **Agent skills:** skills live in `.opencode/skills/<name>/SKILL.md`
  and are committed with the code. `mem20agentz`'s skill catalog reads
  that tree first (`mem20agentz/skill_index.py`), then the host trees;
  `MEM20_SKILL_ROOTS` overrides the list entirely. Two skills are named
  in the file: **register-subsystem** (make a `mem20*` subsystem
  first-class across gateway, toolchest, MCP, and sitemapz in one pass)
  and **gate-triage** (diagnose a red CI check — real regression or
  pre-existing debt — using the repo's own gate scripts; start here
  before "fixing" a red check).

### 4.11 Existence rule for this manual (founder ruling, Nov 29, 2026)

A subsystem exists **iff its name is on the 555-name list in
`~/workspace/your_files/mem20-z-folders-scan.md`** (header, lines 4–5:
"On the list = exists. Not on the list = doesn't exist."; scanned
2026-11-29 23:40 UTC; 1,965 paths, 555 unique names). If a doc claims a
subsystem that is not on the list, this manual must say it does not
exist (on this machine). Names containing `__` are composite/derived
entries, not standalone corps.

Scope limit, verified while applying the rule: the 555 list is a
**mem20*z folder scan**. Non-`z` engines and services that exist on
disk in the repo — `toolchest`, `gateway`, `braid`, `cog`,
`memory_engine`, and `mem20core` (no trailing `z`) — are **not** on the
list, because the scan did not cover them, not because they do not
exist. All six were confirmed present as directories in
`~/workspace/mem20` by direct listing. So: absence from the list
proves non-existence only for a claimed **mem20*z** name. It does not
disprove a non-`z` engine or service. Do not use the list to deny
`toolchest`, `gateway`, `braid`, `cog`, `memory_engine`, or `mem20core`.

Subsystems mentioned in this section, checked against the list:

| Name | On the 555 list? | Evidence |
|---|---|---|
| mem20AIonbordz | **Yes** | Scan lines 95 and 1822: `/home/hatch/workspace/mem20/mem20AIonbordz` |
| mem20aionboardz (with the extra 'a') | **No — 0 hits** | `grep -c aionboardz` on the scan file = 0; also 0 hits in the mem20 repo |
| mem20schoolz | Yes | Scan lines 173–174, 1038–1039 |
| mem20sitemapz | Yes | Scan lines 183, 1062–1063 |
| mem20agentz | Yes | Scan lines 98–99, 940–941, 1826 |
| mem20corez | Yes | Scan lines 118–119, 960–961, 1846–1847 |
| mem20kilnz | Yes (by substring count 6; not line-verified individually) | Count only — see Verification Log |
| mem20core (no `z`) | **Not on the list — but exists on disk** | Directory confirmed at `~/workspace/mem20/mem20core`; absence is a scan-scope artefact, see scope limit above |
| toolchest, gateway, braid, cog, memory_engine | **Not on the list — but exist on disk** | Directories confirmed at `~/workspace/mem20/<name>`; same scope limit |

### 4.12 What the founding principle means here

The founder's stated principle (Nov 29, 2026, recorded in memory) is
that every rule set in mem20 exists to fight lying and fake coding —
that is the purpose behind the no-fake-code / no-stub / no-placeholder /
verify-don't-guess rules, the epistemic-status system, and the product
itself ("a trusted, auditable memory … records *why* it believes what
it believes"). That principle is context for why these rules are
absolute. It is not itself a line in `AGENTS.md`, and it does not add a
penalty beyond the ones in Section 6.

---

---

## Section 5 — WHAT'S EXPECTED

### The bar, in one paragraph

Verify first. Put evidence with every claim. Choose honesty over convenience, every time — even when honesty is slower, even when it makes your own work look unfinished. If you do not know, say so. If you cannot verify, mark it UNVERIFIED or leave it out. Never invent a tool name, a procedure, a number, or a penalty. Never report something as done, fixed, or working without verification.

### Why the bar exists: the founding principle

Jesse's founding principle, stated November 29, 2026: **every rule set in mem20 exists to fight lying and fake coding.** That is not decoration. It is the stated purpose behind the no-fake-code / no-stub / no-placeholder / verify-don't-guess rules, the epistemic-status system (a claim's basis must be declared; unvalidated statuses may not be relied on), and the product itself — "a trusted, auditable memory... records *why* it believes what it believes."

Read that principle as the test for every rule below it. When two rules seem to conflict, or when a shortcut looks tempting, ask: which choice fights lying and fake coding? That is the right one. Speed is never the tiebreaker — AGENTS.md says so explicitly ("Quality over speed... No shortcuts that violate the rules").

### The rules, as written in root AGENTS.md

Read the whole file yourself on day one; it is 108 lines. The parts that define the bar:

- **No fake code.** No placeholders, no stubs, no "implement later", no fake implementations, no mock/fake/dummy functions or classes, no hardcoded fake data to pass tests, no TODO/FIXME/XXX or placeholder comments. "Implement complete functionality or do not add the code."
- **Verify, don't guess.** Never guess file paths, function names, APIs, or tool names — look them up first. Read actual code. Do not invent functions, classes, methods, parameters, or return values that don't exist. Check facts; if unsure, search the codebase or check the actual implementation before proceeding. No assumptions: test, read, or verify explicitly.
- **Cite evidence.** "Only make claims you can back up with actual code, docs, or tool outputs." No fake errors — don't fabricate error messages or simulate failures; report real issues only.
- **Admit uncertainty.** "If you don't know something, say so clearly instead of making it up." Reality over speculation: stick to what is actually in the codebase.
- **Verify before claiming.** "Never claim something is done, fixed, or working without verification." (This is also the "done" bar in Section 1 — the two sections are the same rule applied to your own reporting.)
- **No silent failures.** Real errors must be handled properly; no silent failures or swallowed exceptions. And in the hygiene rules: never commit secrets, keys, tokens, or credentials — use environment variables.
- **Minimal, traceable changes.** Make the smallest change necessary; avoid unrelated refactoring; write clear commit messages; don't commit broken code; update `DIARY.md` and `failures.md` with what was done and why.

### The epistemic-status machinery: the principle, enforced in code

The founding principle is not just a poster on the wall. It is enforced by the memory engine itself, in `memory_engine/memory.py`. This is the single most important mechanism to understand, because it is the product's answer to "how do we stop an agent from laundering a guess into a fact?"

**Every stored fact must declare how it was learned.** There are six declared statuses plus a seventh honest one:

- `observed`, `inferred`, `imagined`, `user_stated`, `hypothesis`, `agent_generated` — the six declared statuses (`EPISTEMIC_STATUSES`).
- `unlabeled` (`UNLABELED`) — "deliberately honest rather than convenient: it marks a claim whose basis was never established."

**Some statuses may not be relied on.** `UNVALIDATED_STATUSES` is `{"imagined", "hypothesis", "agent_generated", "unlabeled"}`. A plan that rests on a fact with one of those statuses is refused by the veto — see below. Note that `unlabeled` is in the unvalidated set: "we never established the basis" is not the same as "verified."

**The engine refuses to store a fact with no label.** `validate_epistemic_status()` raises rather than defaulting: a write with no status is rejected with an error telling you to declare how the claim was learned, or to use `epistemic_status='unlabeled'` if the basis is genuinely unknown. The code comment states the reason: "A silently-defaulted label is indistinguishable from an asserted one at every later read, so the whole point of the field is lost at exactly the moment it matters most." `remember()` — the grounded-fact write path — requires and validates the status; a caller that genuinely does not know must say so with `'unlabeled'`, "which is honest and refused by the veto." Simulated content is kept out of `remember()` entirely: it must go through `remember_simulated()`, and an explicit `_allow_simulated=True` is rejected on purpose.

**Why this machinery exists — the history written in the code comments.** Before the vocabulary existed, the field defaulted to `None`, and measured on the live store 393 of 447 grounded facts carried no label at all (87.9%). Worse, a missing label was the *most* trusted state: the veto only fired on `imagined`/`hypothesis`/`agent_generated`, so an unlabeled fact — or a fact ID that did not exist at all — silently passed the "may I rely on this?" gate. Backfilling legacy records to `observed` was explicitly rejected in the comments, because it "would manufacture provenance that nobody witnessed, which is precisely the failure this vocabulary exists to prevent."

**The veto.** `epistemic_veto()` refuses plans resting primarily on unvalidated beliefs: any relied-upon fact that is simulated, or grounded but unvalidated, triggers a veto. Two holes it was written to close: a fact ID that resolves to nothing used to be skipped silently (a typo or hallucinated ID produced "OK: plan rests on validated grounded memory"), so an unknown ID is now an offender in its own right; and `unlabeled` is now refused, because the un-annotated state used to be the most trusted state a fact could be in. Its enforced counterpart, `require_epistemic_clearance()`, *raises* `PermissionError` instead of merely reporting, and it is the default plan-execution guard (`PLAN_EXECUTION_GUARD = require_epistemic_clearance`), so the veto is enforced by default rather than only when called explicitly. Promotion cannot launder fiction either: a promoted simulation only earns `observed` through a recorded prediction-error resolution — a free-text confirmation is not an observation.

### What meeting the bar looks like in daily work

Each of these is tied to a rule you actually read above. Treat them as the default, not the aspiration.

- **Reporting a fix.** Do not write "fixed." Write: what was broken (with the real error or failing test, not a paraphrase), the commit SHA, confirmation it is pushed to `main` on GitHub, confirmation it is deployed to jnet1 (deployed SHA, service restarted), and the live verification — the tool call or `tools/list` output or test tally from the deployed server. If any leg is missing, name it: "pushed as `<sha>`, NOT yet deployed to jnet1, NOT yet verified live." A fix reported without evidence is a claim, not a result — and per AGENTS.md, only make claims you can back up with actual code, docs, or tool outputs.
- **Reporting a number.** Measure it from the live surface (`tools/list`) or the named source, and say how you measured it. Never copy a stale number from a doc, and never guess. The README's own corrections table is a warning here: it lists numbers that were wrong in the old README (corpus version, entry counts, degraded/unpackaged tool counts, subsystem counts) and were corrected only by re-measuring. If you cannot measure it, write the number as UNVERIFIED or leave it out.
- **Reporting something you could not check.** Say so in plain words: "I did not verify X because Y." Do not fill the gap with a plausible-sounding substitute. "Admit uncertainty" is a written rule, not a failure mode. An honest "unknown" is worth more than a confident guess — the engine itself encodes this: `unlabeled` is honest, and it is refused by the veto precisely so nobody can mistake it for verified.
- **Writing a new fact into memory.** Declare its epistemic status truthfully. If you observed it (you ran the command and saw the output), it is `observed`. If someone told you, it is `user_stated` or `agent_generated` as appropriate. If you inferred it, say `inferred`. If you genuinely do not know the basis, use `unlabeled` — do not upgrade it to `observed` to make it pass the veto. Upgrading a label you cannot vouch for is manufacturing provenance, and it is the exact failure the system was built to prevent.
- **Hitting a blocker.** Fix it if you can with the tools available; do not defer it with "I'll do it later," and do not ask the user to fix an environmental issue you can fix yourself. If you truly cannot proceed, say so only after exhausting reasonable approaches — and say what you tried. Do not report the blocker as resolved until you have verified it is actually resolved.
- **Being wrong or unsure about a name, path, or API.** Look it up before using it. Never guess a file path, function name, API, or tool name. If the lookup fails, say the lookup failed — do not invent the identifier.
- **Updating docs.** If you changed behaviour, update the relevant documentation in the same change, and make sure the doc matches the implementation. If a doc is wrong and you cannot fix the code right now, fix the doc or mark the claim UNVERIFIED — never leave docs and code mismatched in silence.

### What happens when you fall short

There is no penalty table in the rules I read — no written schedule of sanctions, and this manual will not invent one. What the record shows is the real consequence: trust. The November 28, 2026 incident (Section 1) cost Playto the founder's trust, and the response was a harder bar for everyone: a fix is not done until it is pushed, deployed, and verified live, with evidence the founder can check himself. The mechanism is simple and it is the whole point of the system: in mem20, an unverified claim does not get believed — it gets vetoed, labelled `unlabeled`, or marked UNVERIFIED. Work that way and the system trusts you; work any other way and it correctly refuses to.

---

---

## Section 6 — PENALTIES FOR NONCOMPLIANCE

Read this section literally: a "penalty" here means something the code
or the system **actually enforces** — a refusal, a raised error, a
failing check. Where no enforcement was found, this section says so
plainly next to the rule. **No penalty has been invented for this
manual.** If a rule matters but nothing enforces it, the only
consequence in the system as verified is that a human (or a later
review) has to catch it.

### 6.0 The headline finding: there is almost no merge protection

- `gh api repos/bythewayz66-glitch/mem20/branches/main/protection`
  returns **HTTP 404 "Branch not protected"** (verified 2026-11-29).
  There are **no required status checks, no required reviews, and no
  merge protection on `main`** that GitHub will enforce.
- Consequence: every CI job below can turn red and a merge or a direct
  push to `main` can still happen. A failing check is a signal, not a
  locked door — unless a human treats it as one. Any sentence in any
  other doc that implies "CI blocks the merge" is wrong for this repo
  as verified, except for the narrow, conditional cases noted in 6.2
  (and even those are conditional on a repo variable, not on branch
  protection).
- The **Reviewer gate for releases applies to Teamz, NOT mem20.** No
  mem20 equivalent was found in the workflows or docs checked. It is
  **not** listed as a mem20 penalty anywhere in this section.

### 6.1 The epistemic veto — the one runtime refusal that is real

Source: `memory_engine/memory.py` (4,868 lines; the working copy was
modified by another chat's in-progress work at the time of writing —
the lines below were read from that working copy; see Verification Log).

**(a) `validate_epistemic_status` — lines 562–585.** Returns a validated
status, or raises. Exact behaviour read from the code:

- The valid statuses are `observed`, `inferred`, `imagined`,
  `user_stated`, `hypothesis`, `agent_generated` (line 553–554), plus
  `unlabeled` (line 555) as a seventh, deliberately honest value.
- If `status` is `None` and `required` is True (the default), it raises
  `ValueError`: "`<context>()` requires an explicit epistemic_status.
  Declare how this claim was learned; one of [the seven]. Refusing an
  unlabeled write rather than storing a fact nobody can vouch for. Use
  epistemic_status='unlabeled' if the basis is genuinely unknown."
- If the status is not one of the seven, it raises `ValueError`:
  "Invalid epistemic_status … Must be one of: …".
- The comment above it (lines 536–551) explains why: before this
  vocabulary, the field defaulted to `None`, and 393 of 447 grounded
  facts on the live store carried no label (87.9%) — and a missing label
  was the *most* trusted state, because the old veto only fired on
  explicit unvalidated statuses.

**(b) `remember()` — lines 1984–2004.** A grounded write. Its docstring
states the trust lock: "`epistemic_status` is REQUIRED and validated."
It calls `validate_epistemic_status(epistemic_status,
context="remember")` (line 2004), so a call with no status, or an
invalid status, raises `ValueError` and **the fact is not stored**.
It also rejects simulated content outright: `_allow_simulated=True`
raises `PermissionError` ("remember() is grounded-only. Simulated
content must use remember_simulated()…"). The MCP layer mirrors this:
the memory-remember tool schema lists `epistemic_status` in its
required fields (`mcp/memory_tools.py` lines 401–414 and 895–902), and
the tool handler refuses a missing status (lines 979–981, message
"epistemic_status is required: declare how this claim was learned",
line 887).

**(c) `epistemic_veto` — lines 2952–3025.** **Advisory only: it returns
a dict, it does not raise.** It returns `{"veto": bool, "offenders":
[…], "unresolved": […], "message": …}`. It vetoes (sets `veto: true`)
when a relied-upon fact is simulated, or grounded but unvalidated
(`imagined`, `hypothesis`, `agent_generated`, `unlabeled` — the set
`UNVALIDATED_STATUSES`, line 559), or when a cited fact id does not
exist at all (an unknown id is now an offender in its own right; the
old code silently `continue`d past it). A plan resting only on
validated grounded memory returns "OK: plan rests on validated
grounded memory." **Nothing in `epistemic_veto` itself stops anything
— a caller that ignores the returned dict faces no penalty from this
function.**

**(d) `require_epistemic_clearance` — lines 3026–3043.** The enforced
counterpart. It calls `epistemic_veto`, and if `veto` is true it raises
`PermissionError` ("Epistemic clearance denied: …"). This is the
function a planning path must invoke to actually be stopped.

**(e) The plan-execution guard — lines ~3045–3065.** `PLAN_EXECUTION_GUARD`
defaults to `require_epistemic_clearance`, "so the veto is enforced by
default rather than only when called explicitly", and
`run_plan_execution_guard` invokes it. **But** `set_plan_execution_guard`
lets any caller override the guard — including to relax it. So the
enforcement is real by default and removable by code. Whether any given
planning path actually calls `run_plan_execution_guard` was **not**
verified for every path: UNVERIFIED for full coverage. Do not claim
"every plan is gated" — claim only what is above: the default guard is
the raising function, and it can be replaced.

**Penalty table for the epistemic rules:**

| Violation | Enforced penalty (verified) |
|---|---|
| Write a grounded fact with no `epistemic_status` | `ValueError` from `validate_epistemic_status`; fact not stored |
| Write with an invalid status string | `ValueError`; fact not stored |
| Route simulated content through `remember()` | `PermissionError`; write refused |
| Rest a plan on unvalidated / unlabeled / simulated / non-existent facts, and call `epistemic_veto` only | **No penalty** — advisory dict only |
| Same, and call `require_epistemic_clearance` / the default plan guard | `PermissionError`; plan does not proceed |
| Label a legacy fact `unlabeled` via backfill | Honest label; the fact is then refused by the veto until a human labels it individually (`backfill_epistemic_labels`, lines 2773–2804) |

### 6.2 CI gates — what each workflow enforces

Nineteen workflow files exist in `.github/workflows/`. The table below
covers the ones that act as gates. "Fails the run" means the job exits
non-zero; per 6.0, **a failing run still does not block a merge**,
because `main` has no branch protection and no required status checks.

| Workflow | Trigger | What it enforces | Blocks a merge? |
|---|---|---|---|
| `pr-gate.yml` — job `hygiene` (Tier A) | PR and push to `main` | Diff-scoped, exit 1 if the PR **adds**: tracked bytecode / `__pycache__` / `.pyc`; generated DB state (`.db` / `.sqlite3`); a dangling gitlink (mode 160000); an added line hard-coding an absolute host path (`/home/<user>/`, `/Users/…/`, `/root/.venv`); a secret-shaped added line (`ghp_…`, `github_pat_…`, `sk-…`, `AKIA…`, private-key header). Legacy debt already on `main` cannot fail it (diff-scoped by design). No `continue-on-error`. | **No** — fails the run only; no branch protection to consume the result |
| `pr-gate.yml` — job `suite` (Tier B) | PR and push to `main` | Publishes collected/passed/failed numbers. **Advisory only** unless repo variable `MEM20_REQUIRE_GREEN_SUITE` is `"1"`: `continue-on-error: ${{ vars.MEM20_REQUIRE_GREEN_SUITE != '1' }}`. The variable was checked via `gh api …/actions/variables` and **no variables were returned**, so as verified the suite is advisory. It becomes blocking only if that variable is set to `1` (per the file's own comment, after WS-2 item 1 lands). | **No, as verified** (advisory; conditional on an unset variable) |
| `pr-gate.yml` — job `preflight` | PR and push to `main` | Runs `tools_preflight.py` on changed domain packages (Option C layout `<pkg>/<pkg>/domain.py` only). `continue-on-error: true` — explicitly non-blocking: "it reports failures … but cannot block a merge yet. Flip by removing continue-on-error once preflight is green on main." | **No** |
| `ci.yml` — jobs `syntax`, `gitlink-guard`, `dependency-audit`, `lock-pin`, `rust`, `cpp-surface`, `tests`, `mem20agentz-oreo`, `controlz-desktop`, `mem20api-http` | Push and PR to `main` | No `continue-on-error` was found in `ci.yml` (grep returned nothing), so a failing job fails the run. The `syntax` job (read in full, head) enforces, diff-scoped: no dangling gitlinks, no tracked bytecode, no added DB state, no banned absolute host paths, no added secrets, and a guard against duplicated `core.py` implementations (issue #17; `mem20core/` exempt). The `tests` job exists but its full step list was not read line-by-line — see Verification Log. | **No** — fails the run only; no branch protection |
| `doc-counts.yml` — "Doc counts" / doc-count drift gate | Push, PR, manual | Runs `scripts/ops/check-doc-counts.py` (with `--self-test` first). Fails the run on drift: a **live** doc carrying a **retired** tool/domain band instead of the live pin in `docs/surface.json` (546/138 at the time of writing). Exit codes of the script: 0 = no drift, 1 = drift found, 2 = cannot run (no pin / bad root). Dated records, audits, `published/`, and generated snapshots are out of scope by design. | **No** — fails the run only |
| `mcp-verify.yml` — "MCP verify" | Push, PR, manual | Runs `verify_mcp.py` (MCP handshake + tool count) and `scripts/surface_manifest.py --check` (generated surface manifest vs current-facing docs). Fails the run if the handshake or the manifest check fails. | **No** — fails the run only |
| `memory-engine-conformance.yml` — "Memory Engine Conformance" | Push, PR, manual; plus a nightly job | Runs conformance tests per backend (`matrix.backend`), uploads results. No `continue-on-error` found. Fails the run on conformance failure. | **No** — fails the run only |
| `finance-model-drift.yml` — "finance-model-drift" | Push, PR, manual | Runs `docs/finance/compute_model.py --check`; regenerates artefacts and asserts they are unchanged; asserts the reconciliation ledger is append-only; asserts SOM arithmetic is shown, not asserted; asserts the live 546/138 surface and retired provenance; asserts house numbers appear verbatim. Fails the run on any failure. This is finance-model drift only, not repo-wide drift. | **No** — fails the run only |
| `contrib-evidence.yml`, `artifact-evidence.yml` | PR | Evidence gates (names only — step contents not read in full). No claim made here about what they enforce. UNVERIFIED in detail. | **No** (no branch protection) |
| `pages.yml`, `mem20-web.yml`, `series-build.yml`, `assemble-serial*.yml`, `controlz-desktop.yml`, `release.yml`, `ruby-sdk.yml`, `copilot-setup-steps.yml`, `zz-probe.yml` | Various (push / manual / dispatch) | Build / publish / release / probe workflows, not merge gates. `zz-probe.yml` is a `noop` probe. No merge-blocking claim. | **No** |

**What CI does NOT enforce (checked):** a grep over all of
`.github/workflows/` for `TODO`, `FIXME`, `XXX`, `stub`,
`placeholder`, `fake code`, and `mock` returned exactly one hit — a
comment in `pages.yml` line 77 about a deployed editor "silently
falls back to mock". **There is no CI check that scans for fake code,
stubs, placeholders, TODO/FIXME comments, or hardcoded fake data.**
Those rules (Section 4.1, 4.4 rules 4–5) therefore have **no enforced
penalty in CI**. Likewise, no workflow was found that enforces the
no-merge rule for mem20core/mem20corez, the no-removing-features rule,
the session protocol (`es//`, diary updates), or the anti-hallucination
rules as a class. Their only enforcement is human review and the
epistemic refusal in 6.1 where it applies.

### 6.3 Drift measurement — what "drift" means here, and what happens

There is **no single repo-wide "drift percentage" gate** found in the
code or CI. "Drift" is measured in at least four separate, narrower
senses. Do not quote a single drift number for mem20 as if one gate
produced it.

1. **Doc-count drift (the main one).** `scripts/ops/check-doc-counts.py`,
   run by `doc-counts.yml`. It scans the live-doc surface for retired
   tool/domain bands and compares against the live pin in
   `docs/surface.json` (generated from the live JSON-RPC `tools/list`
   response by `scripts/surface_manifest.py`; cross-check at the time
   of writing: AST 546 tools / 138 domains, `only_ast: []`,
   `only_live: []`). Exit 1 on drift found; exit 2 if it cannot run.
   What happens when drift is found: the workflow run fails. Nothing
   else happens automatically — no merge block (see 6.0), no revert, no
   ticket filed by the gate itself (none found).
2. **Surface-manifest drift.** `scripts/surface_manifest.py --check`,
   run by `mcp-verify.yml` alongside `verify_mcp.py`. Fails the run if
   the generated surface manifest does not match the current-facing
   docs. Same consequence as (1): a failed run, nothing automatic.
3. **Finance-model drift.** `finance-model-drift.yml` (see 6.2). Fails
   the run if house numbers, artefacts, ledger append-only-ness, or
   SOM arithmetic drift. Finance only.
4. **Onboarding-pack drift.** `mem20AIonbordz verify <pack-dir>`
   re-probes every fact recorded in a pack's `onboarding.json` and
   reports what no longer matches, exiting non-zero (exit 1) on drift.
   Ports and unit states are reported but never counted as drift (they
   change by design), and `verify` never rewrites the pack. This is a
   per-pack check run by hand, not a CI gate — no workflow was found
   that runs it. What happens: the operator is told to re-run `new` to
   regenerate the pack.
5. **Preflight drift (domain packages).** `tools_preflight.py` (gates
   G1 re-export existence, G2 dead privates, G3 boundary coverage
   advisory, G4 module imports, G5 tests pass; exits non-zero on
   failure) is run only by the non-blocking `preflight` job in
   `pr-gate.yml` (see 6.2). A failure is reported, not blocking.

**What happens when drift is found, in general:** a CI run fails
and/or a human is told. No automatic rollback, no automatic issue, and
no merge block was found in any of the above. If the manual elsewhere
says mem20 is "at 0% drift" or similar, that is a goal / a measured
state at a point in time, not a CI-enforced invariant — it was not
verified here and should not be presented as a gate.

### 6.4 Merge protection / required review on GitHub

**Verified: none.** `gh api
repos/bythewayz66-glitch/mem20/branches/main/protection` → HTTP 404,
`{"message": "Branch not protected"}`. The `main` branch commit at the
time of the check was `7020e50` (PR #482 merge). `gh` was verified
working first: `gh --version 2.102.0`, authenticated as
`bythewayz66-glitch`, API rate-limit remaining 4993. No required
reviewers, no required status checks, no restrictions on direct pushes
were found — because the protection object does not exist. (This is
consistent with the repo's own history of direct pushes and with
`pr-gate.yml`'s design, which assumes PRs but does not rely on GitHub
to enforce them.)

### 6.5 Penalty table — rule by rule

| Rule (Section 4) | Enforced penalty found? |
|---|---|
| No fake code / stubs / placeholders / "implement later" / fake implementations / hardcoded fake data (4.1) | **None found in CI or code.** No workflow scans for these. Human review only. |
| No npm, use yarn (4.1) | **None found.** No workflow check found for the package manager. |
| Session protocol — load context/self model, pull latest, update DIARY/failures, `es//` commit+push (4.2) | **None found.** Nothing in code or CI enforces the diary/self-model steps. |
| No direct access — use tools/SDKs (4.3) | **None found as a code gate.** The epistemic refusal (6.1) applies to memory writes through the proper path; it does not detect or block a direct-code access. |
| Accurate counts (4.4.1) | **Doc-count gate** (6.2/6.3): run fails on a retired band in a live doc. Does not block a merge. |
| Version consistency (4.4.2) | Partial: `ci.yml` has a `lock-pin` job and there is a `check_version_consistency.py` script in `scripts/` — whether either is wired to fail a run on skew was **not verified** in full. Do not claim it as a penalty without that check. |
| Docs must match reality (4.4.3) | **Doc-count gate + surface-manifest check** for counts/surface only. For prose in general: none found. |
| No placeholder specs (4.4.4) | **None found.** |
| Tests must pass; no skip/xfail/mock (4.4.5) | **CI test jobs fail the run** (`ci.yml` `tests`, `pr-gate` suite conditionally, conformance). They do not block a merge (6.0), and whether any job detects `skip`/`xfail`/`mock` specifically was **not verified**. |
| Manifests accurate (4.4.6) | **Surface-manifest check** in `mcp-verify.yml` for the surface manifest. Other manifests: not verified. |
| SDKs current (4.4.7) | **None found** as a named gate. |
| Benchmarks reproducible, no hardcoded fake results (4.4.8) | **None found** as a named gate. |
| Follow the conformance gates (4.4.9) | **Conformance workflow fails the run** on failure. The "7 conformance criteria" themselves are not listed in `AGENTS.md` and were not enumerated here — UNVERIFIED as a list. |
| Traceability / update DIARY+failures (4.4.10) | **None found.** |
| Hygiene rules (4.5) | Partial, diff-scoped, in CI: no tracked bytecode, no added DB state, no dangling gitlinks, no banned host paths, no added secrets (`ci.yml` syntax job; `pr-gate` hygiene). The rest (dead code, style, minimal changes, error handling, logging, dependencies, file organisation, commit messages) — **none found**. |
| Contribution rules (4.6) | **None found** as enforced penalties, except via the hygiene/conformance jobs above where they overlap. |
| Anti-hallucination / verify-don't-guess (4.7) | **Epistemic refusal only** (6.1): unlabeled/invalid memory writes raise; unvalidated plans raise only if `require_epistemic_clearance` / the default guard is invoked. Guessing a file path or inventing a function has no code penalty — it fails only when a human or a test catches it. |
| Persistence rules (4.8) | **None found.** |
| Governance rules in `governance.py` (4.9) — plan gate, don't touch others' services, check ExecStart, no workarounds, never remove features, systemd persistence, detection never mutates, report honest gaps, crosscheck before new subsystems | **None found as enforced penalties.** They are rendered into onboarding packs as binding text; no code or CI check was found that enforces them. The "never remove features" and "no merge mem20core/corez" rules are in this group: real rules, no enforced penalty found. |
| Tooling / discovery (4.10) | **None found** as a penalty for not using toolchest/sitemapz. |
| Epistemic labelling (6.1) | **Yes — see 6.1.** The strongest enforced penalty in this manual. |

---

---

## Appendix A — Onboarding system: existence finding (mem20AIonbordz)

### The name, and why every "onboard" search missed it

The subsystem is **`mem20AIonbordz`** — spelled **"onbord" with no
'a'**. That is the spelling in the directory name, the distribution
name, the import package, and the SITEMAP. Jesse's own spelling in
conversation, "mem20aionboardz" (with the extra 'a'), does not exist
anywhere checked. The earlier "not found" was a spelling error, not an
absence.

### Existence proof — the 555-name source of truth (authority)

Per Jesse's ruling, Nov 29, 2026, the 555-name list in
`~/workspace/your_files/mem20-z-folders-scan.md` is the source of
truth for whether a Z-Corps exists. **mem20AIonbordz is on that list:**

- Scan header (lines 4–5): "This list of **555 unique names** is the
  source of truth for whether a mem20 Z-Corps exists. On the list =
  exists. Not on the list = doesn't exist. (Includes `__` composite
  folder names — derived/nested entries, not standalone subsystems —
  but the list as a whole is the SOT as Jesse defined it.)"
  Scanned 2026-11-29 23:40 UTC; 1,979 lines; 1,965 paths.
- Scan line 95: `/home/hatch/workspace/mem20/mem20AIonbordz`
- Scan line 1822 (deep scan, section 4): the same path again.
- Scan lines 936–937: the duplicate copy at
  `/home/hatch/workspace/mem20-cap5000/mem20AIonbordz` (and its
  `src/mem20AIonbordz`).
- The "correct" spelling is absent from the list: `grep -c aionboardz`
  on the scan file = **0**. It is also absent from the mem20 repo:
  `grep -r -F -i "aionboardz"` (excluding `.git`, `__pycache__`,
  `*.json`) = **0 hits**, against **44 hits** for `aionbordz` in 15
  files (see Verification Log). A doc that writes "mem20aionboardz"
  is naming something that, on this machine, does not exist; the
  manual must use **mem20AIonbordz**.

### Supporting evidence (repo search trail — not the authority)

- GitHub repo lists (verified working `gh`, authenticated as
  `bythewayz66-glitch`): `bythewayz66-glitch` has 22 repos, `JaysonAIOnline`
  has 17 repos. **Neither list contains any `*onboardz*` / `*aionbordz*`
  repo.** GitHub repository search for `aionboardz` = 0 results;
  for `onboardz` = 2 unrelated repos (`onboardzy/onboardzy-sdk`,
  `plipinska/Didactic-and-organisational-onboardzing-EN`); GitHub code
  search for `aionboardz` in `bythewayz66-glitch/mem20` = 0.
- The coordinator's own search (reported to this investigation):
  `find ~/workspace -maxdepth 4 -iname "*aionboard*"` returned
  nothing, and `grep -rli "aionboard"` across the mem20 repo returned
  nothing. That is consistent with the spelling finding above.
- The jnet1 (`/opt/mem20`) avenue was **not** pursued for this item,
  per the parent's later instruction that it is no longer needed. The
  scan file's section 3 records `/opt/mem20` as "(not present on this
  machine)" — that refers to the machine the scan ran on, not to jnet1.
  jnet1 status for this subsystem is therefore **UNVERIFIED**; do not
  claim it is or is not deployed there.
- `mem20AIonbordz` is also indexed in the repo's own sitemap
  (`SITEMAP.md` line 63, and the entry-points list line 229) and in
  `toolchest/inventory.json` (subsystem entry, source
  `mem20AIonbordz/pyproject.toml`).

### What it is

From its README (read in full) and its code (read, not run): a
subsystem that **generates verified onboarding packs for newly-hired
mem20 agents** — a hire guide, a map of the building, the rules, and
instructions for making the agent persistent. Its stated point is that
every path, command, port, and subsystem in a generated pack is read
off the host at generation time and stamped with the time it was
verified, rather than asserted from a hardcoded document. The README
gives the motivating failure as a confident claim about the environment
that turned out wrong (its example: Unity "isn't installed" when it
was, on a licence path nobody remembered).

It is **not** the same thing as `mem20schoolz`. The README's own
crosscheck note says `mem20schoolz` teaches *humans* through guided
execution while agents learn from corrections — a runtime, not a pack
generator — and that a sitemap search for "onboarding" returned only
unrelated organs. `mem20schoolz` is on the 555 list (lines 173–174)
and is a separate, real subsystem; do not conflate the two.

### Entry points (verified from the code, read-only)

- **Distribution / console script:** distribution name
  `mem20aionbordz` (lowercase), version `0.1.0`, in
  `mem20AIonbordz/pyproject.toml`; console script `mem20aionbordz =
  mem20AIonbordz.cli:main`. Import package is `mem20AIonbordz`
  (mixed case); the README notes the lowercase distribution name
  keeps tooling and case-sensitive filesystems happy.
- **Python entry:** `python -m mem20AIonbordz` (`__main__.py`, 5 lines;
  contents not quoted here).
- **SITEMAP entry-points list:** `mem20aionbordz =
  mem20AIonbordz.cli:main` (`SITEMAP.md` line 229).
- **Gateway:** `gateway/mem20_gateway.py` line 379–381 registers
  `mem20AIonbordz` with entry `python -m mem20aionbordz --help`
  (the surrounding entry was read only for those lines).
- **CLI commands** (from `cli.py`, 140 lines, and the parent's
  instruction — **documented from reading only; the commands were not
  run, nothing was installed**):
  - `mem20aionbordz new "Name"` — generate a pack. Options:
    `--role`, `--mission`, `--capability` (repeatable), `--value`
    (repeatable), `--voice`, `--out`. Defaults in code: role
    "mem20 agent", mission "Work the mem20 fleet with Jayson.",
    reporting-to "Jayson". Exit 0 on success; 2 on usage error.
  - `mem20aionbordz verify <pack-dir>` — re-check every claim,
    report drift. Exit 1 if any drifted claim is found, else 0.
  - `mem20aionbordz pin <pack-dir>` — prepare pinned-block delivery
    (writes `PIN-REQUESTS.json`). Exit 0.
  - `mem20aionbordz list` — show generated packs (default root
    `~/mem20-onboarding`).
- **No MCP tools were found for it.** No `mem20aionbordz` tool was
  found in the MCP surface in the checks done here; it is a CLI /
  Python package, not an MCP tool set. If a later check finds MCP
  tools for it, correct this line — do not assume them.

### Modules (all under `mem20AIonbordz/src/mem20AIonbordz/`)

| Module | Size | What it does (from reading the code) |
|---|---|---|
| `__init__.py` | 5 lines | Package docstring; `__version__ = "0.1.0"`. |
| `__main__.py` | 5 lines | Module entry point (not quoted). |
| `cli.py` | 140 lines | Argument parsing and the four subcommands above; exit codes 0 clean, 1 findings (including drift), 2 usage error. |
| `discover.py` | 333 lines | Ground-truth discovery. Probes candidate paths (including `/opt/mem20`, `/opt/mem20/.sitemap`, `/root/AGENTS.md`, `/opt/mem20/toolchest`, `/opt/mem20/secrets/.env` — listed as a path to existence-check, "never print" — and `/etc/systemd/system`), candidate commands (python3, pip, git, gh, sqlite3, jq, rg, curl, systemctl, ss, chromium, unity, blender, node, npm, tesseract, ffmpeg, docker, psql, redis-cli), listening ports via `ss -tlnpH` attributed to owning systemd units via `/proc/<pid>/cgroup`, systemd units via `systemctl list-units`, and subsystems from `/opt/mem20/.sitemap/sitemap.json` with a filesystem fallback. Defensive: a missing tool or unparseable line degrades that section to "unknown" instead of raising. |
| `facts.py` | 75 lines | `Fact` / `FactSet`: a recorded claim with key, value, kind, source, and verification time; `add`, `get`, `by_kind`, `to_list`. |
| `governance.py` | 181 lines | The ten absolute rules in Section 4.9 above, plus the sanity sweep and probe-first lists, and `render_markdown()` which renders them into a pack's `GOVERNANCE.md`. |
| `pack.py` | 421 lines | Renders the pack. `AgentProfile` (name, role, mission, capabilities, values, voice, reporting-to); identity key built as `mem20-agent-<slug>-with-access-to-mem20-tools-toolchest-and-skills-capable-of-filesystem-ops-web-search-memory-cognitive-tools-and-code-execution`; `build_pack()` writes the six files below and `onboarding.json`; `load_manifest()` reads a pack back. |
| `pin.py` | 100 lines | Pinned-block delivery. Builds the exact `mem20_memory_pin_block` requests for the hire guide (block id `<slug>-hire-guide`) and governance (block id `<slug>-governance`) and writes them as **requests, not applied**, in `PIN-REQUESTS.json`, with an explicit note that a standalone process cannot call the mem20 tools and an agent with tool access must apply them. |
| `verify.py` | 125 lines | Drift detection. Re-probes the recorded fact set, compares with the pack's `onboarding.json`, reports drifted / live / ok per claim. Volatile kinds (`port`, `unit`) are reported but never counted as drift. Read-only: it never rewrites the pack. |
| `tests/test_mem20aionbordz.py` | 494 lines | Test file. **Count check:** the file contains 41 lines matching `def test` by grep. The README claims "40 tests, all passing as of the last run". Those two numbers do not agree on their face, and **the tests were not run** (read-only instruction), so no pass/fail claim is made here: UNVERIFIED. The README also claims two regressions are locked by explicit tests (volatile port/unit facts never counted as drift; `verify` never mutates the pack). Not verified by running. |

### What a generated pack contains

Six files into `~/mem20-onboarding/<agent-slug>/` by default
(`pack.py` `build_pack`, `cli.py` `DEFAULT_ROOT`):

| File | Contents (from `pack.py` / README) |
|---|---|
| `HIRE-GUIDE.md` | Identity, role, mission, voice, first-session checklist; reports-to; subsystem counts (organs vs services) from the sitemap. |
| `ORIENTATION.md` | Verified paths (with MISSING marked), commands with versions, listening ports attributed to owning units (unattributed rows say so — "verify before use"), systemd units. Every row stamped with the generation time. |
| `GOVERNANCE.md` | The standing rules from `governance.py`, each with the reason it exists. |
| `SELF-MODEL.md` | The exact self-model calls and maintenance cadence: load the self-model at session start (mandatory, precondition for working), save back at session end, rewrite the self-model every 30 tool calls. Identity key used verbatim. |
| `FIND-ME.txt` | The one file to read first, and where everything is; how to verify the pack. |
| `onboarding.json` | Every recorded claim beside its verification time, plus the agent block, counts, and the chapter texts. |

`pin` additionally writes `PIN-REQUESTS.json` (see `pin.py` above).

### The duplicate copy

A duplicate copy sits at `~/workspace/mem20-cap5000/mem20AIonbordz`
(same layout: `README.md`, `pyproject.toml`, `src/`, `tests/`, with
the same eight modules). It is also on the 555 list (lines 936–937).
**Document the repo one** (`~/workspace/mem20/mem20AIonbordz`) as
canonical for this manual. Whether the two copies are identical, and
which one (if either) is deployed on jnet1, was **not verified** —
no diff was run and jnet1 was not checked for this item. Do not claim
they match.

### What the manual must say, in one line

The new-hire path is **mem20AIonbordz** (onbord, no 'a'), which
generates a verified pack from live host probes; `mem20schoolz` is a
separate human-training runtime, not the onboarding pack generator;
and **"mem20aionboardz" (with the 'a') does not exist** — it is a
misspelling, absent from the 555-name source of truth, from the repo,
and from both GitHub orgs' repo lists.

---

---

## Appendix B — Verification logs

### Sections 1 and 5

Each factual claim in the two sections above, and the exact source checked. Line numbers are from the files as read in this session (repo checkout at HEAD `bfd2a95`; note the working tree had uncommitted modifications to `mcp/memory_tools.py` and `memory_engine/memory.py` made by another chat — those files were read, not edited, and the epistemic-status code quoted below is from the file as read, which includes that uncommitted work; the quoted lines are in regions I have no reason to believe were touched by it, but that caveat stands).

| # | Claim | Source checked |
|---|---|---|
| 1 | Product tagline: "A trusted, auditable memory + world-model layer for agents." | `~/workspace/mem20/README.md:3` |
| 2 | "mem20 gives an agent something it does not otherwise have: a memory that survives the session, records *why* it believes what it believes, and can be audited after the fact." | `README.md:5-8` (verbatim quote) |
| 3 | Ships as MCP server (JSON-RPC 2.0 over stdio) plus independently packaged subsystems; health/metrics endpoint on `:8080` | `README.md:9-10, 14` |
| 4 | Three layers: memory engine (`memory_engine/`, `memory.py`), MCP server (`mcp/`), subsystems (`mem20*/`) | `README.md:22-28` (table) |
| 5 | Version 4.0.0 | `README.md:12`; `~/workspace/mem20/VERSION` (contents `4.0.0`) |
| 6 | 546 MCP tools, 139 MCP tool modules (README's verified-numbers table, as measured at time of writing) | `README.md:33-34` |
| 7 | CANONICAL.md: "the canonical mem20 monorepo: persistent memory + cognition substrate for AI agents, together with the full platform surface built around it." | `~/workspace/mem20/CANONICAL.md:13-14` |
| 8 | License discrepancy: README says Apache-2.0; CANONICAL.md says MIT | `README.md:13`; `CANONICAL.md:9` and `:19` |
| 9 | "Fix issues completely, not partially. No band-aid fixes." / "Quality over speed" | `~/workspace/mem20/AGENTS.md: Contribution Rules 7, 10` (lines ~100-104 in the file as read; rules listed under Contribution Rules) |
| 10 | "Do not access mem20 directly through code. You must use the tools and SDKs." | `AGENTS.md: Access Rules` (line 26) and Contribution Rule 5 |
| 11 | Session close-out `es//`: save context, save self model, commit, push, merge, report brief summary; update `failures.md`, `DIARY.md` after every session | `AGENTS.md:20` and `AGENTS.md:18` |
| 12 | "All changes must be traceable — update `DIARY.md` and `failures.md` with what was done and why." | `AGENTS.md: Conformance Rule 10` |
| 13 | "Documentation must reflect actual implementation. If docs are wrong, fix the docs or fix the code — never leave them mismatched." | `AGENTS.md: Conformance Rule 3` |
| 14 | Version consistency: keep `VERSION`, `pyproject.toml`, package metadata, release notes in sync | `AGENTS.md: Conformance Rule 2` |
| 15 | "All tests must pass. Do not skip, xfail, or mock to make tests pass. Fix the root cause." | `AGENTS.md: Conformance Rule 5` |
| 16 | Pre-PR: `compileall` + `pytest <package>` both clean | `README.md: Contributing` (lines ~270-276); `CONTRIBUTING.md:30` (fails `compileall`) |
| 17 | "GitHub is the only publication channel. Work is published by pushing to this repository (`main`)." | `CANONICAL.md: Publication routing` (lines ~50-53) |
| 18 | Canonical repo URL `https://github.com/bythewayz66-glitch/mem20.git`, default branch `main` | `CANONICAL.md:5-7`; confirmed by `git remote -v` (origin fetch/push = that URL) |
| 19 | Deploy-and-verify-live is repo practice: "/opt/mem20 synced to d2d9077, mcp-server restarted, verified live" | `~/workspace/mem20/DIARY.md:684` |
| 20 | Fixes recorded as "deployed to jnet1 and verified live" with commit SHAs (e1bdd86, e941605, e14c301) | `~/workspace/mem20/docs/controlfiles/failures.md:285, 287, 291` |
| 21 | Accurate counts: verify tool/domain counts against live `tools/list` before updating docs; never guess or copy stale numbers | `AGENTS.md: Conformance Rule 1` |
| 22 | No fake code / placeholders / stubs / "implement later" / fake implementations / mock-fake-dummy / hardcoded fake data / TODO-FIXME-XXX; "Implement complete functionality or do not add the code." | `AGENTS.md:3-12` |
| 23 | "Verify, don't guess... Never guess file paths, function names, APIs, or tool names." / "Read actual code" / "No fabrication" / "Cite evidence" / "Admit uncertainty" / "Verify before claiming: Never claim something is done, fixed, or working without verification." | `AGENTS.md: Anti-Hallucination Rules 1-10` |
| 24 | "Real errors must be handled properly. No silent failures or swallowed exceptions." | `AGENTS.md: Hygiene Rule 6` |
| 25 | Never commit secrets, keys, tokens, credentials; use environment variables | `AGENTS.md: Hygiene Rule 4` |
| 26 | Minimal changes; clear commit messages; don't commit broken code | `AGENTS.md: Hygiene Rules 5, 10` |
| 27 | Persistence rules: fix, don't defer; debug relentlessly; verify resolution before continuing; see it through | `AGENTS.md: Persistence Rules 1-10` |
| 28 | Founding principle (Jesse, Nov 29, 2026): every rule set exists to fight lying and fake coding; epistemic-status system and product purpose as stated | Task brief (coordinator-provided); corroborated by `~/MEMORY.md` (Facts section: "Founding principle (Jesse, Nov 29, 2026)...") and in substance by `AGENTS.md` rules and the `memory_engine/memory.py` comments cited below. The exact wording was NOT verified against a repo file in this session — MEMORY.md is a curated record, not a repo source. |
| 29 | Nov 28, 2026 incident: Playto reported fixes as working while only coded locally; bar set in response | Task brief (coordinator-provided); corroborated by `~/MEMORY.md` (same founding-principle entry: "Playto's Nov 28 failure — reporting fixes as working while only coded locally"). NOT found in the repo files read (`DIARY.md` grep returned no matching record). Recorded as briefed + memory-corroborated history, not repo-verified. |
| 30 | Six declared statuses + `unlabeled`; `EPISTEMIC_STATUSES = ["observed", "inferred", "imagined", "user_stated", "hypothesis", "agent_generated"]`; `UNLABELED = "unlabeled"` | `~/workspace/mem20/memory_engine/memory.py:553-555` |
| 31 | `UNVALIDATED_STATUSES = {"imagined", "hypothesis", "agent_generated", UNLABELED}` | `memory_engine/memory.py:559` |
| 32 | `validate_epistemic_status()` raises rather than defaulting; requires explicit status; error text quoted | `memory_engine/memory.py:562-584` |
| 33 | History comment: 393 of 447 grounded facts unlabeled (87.9%); missing label was the most trusted state; backfilling to `observed` would manufacture provenance | `memory_engine/memory.py:536-552` |
| 34 | `remember()` trust lock: status required and validated; genuinely-unknown callers must use `'unlabeled'`; simulated content barred from `remember()`, must use `remember_simulated()`; `_allow_simulated=True` rejected | `memory_engine/memory.py:1994-2004` (docstring), `:2004` (validation call) |
| 35 | `epistemic_veto()`: refuses plans on unvalidated beliefs; unknown fact ID is now an offender; `unlabeled` now refused; promotion bypass narrowed to prediction-error resolution | `memory_engine/memory.py:2952-3024` |
| 36 | `require_epistemic_clearance()` raises `PermissionError`; `PLAN_EXECUTION_GUARD = require_epistemic_clearance` (veto enforced by default) | `memory_engine/memory.py:3027-3050` |
| 37 | README corrections table: old numbers were wrong and corrected by re-measuring (corpus v1/14 entries, degraded 101, etc.) | `README.md:55-70` |
| 38 | No penalty/sanctions schedule exists in the rules read | `AGENTS.md` (read fully, 108 lines) — no penalty table found; stated as absence, not as a claim that none exists anywhere in the repo |
| 39 | Live jnet1 current state (SHA deployed, service health) NOT verified in this session | No source checked — explicitly marked UNVERIFIED in Section 1 |
| 40 | Local checkout state at time of writing: HEAD `bfd2a95`, branch `main`, 1 commit ahead of `origin/main`; uncommitted modifications to `mcp/memory_tools.py` and `memory_engine/memory.py` (another chat's work, left untouched) | `git status --short` / `git log --oneline -15` / `git remote -v` run in `~/workspace/mem20` during this session |

### Sections 4 and 6 (and the onboardz finding)

Each item below names the exact source checked. "Read" means the file
text was read (or, where noted, searched with grep/sed); nothing was
executed from the code, no command from any subsystem was run, and
nothing was installed. Two `muse.read` results during this work were
flagged by the system as failing a prompt-injection / execution-risk
check; in line with those notices and with the read-only instruction,
no install, run, download, or execution step from any file content was
taken — the flagged files were used only as read text for
documentation, and install/run instructions in them are deliberately
not reproduced here.

**Work-in-tree note:** at the start of this work `git status` in
`~/workspace/mem20` showed modified `docs/02-tools-reference.md`,
`mcp/memory_tools.py`, `memory_engine/memory.py`, and untracked
`mcp/tests/test_chronological_recall_tools.py` /
`memory_engine/tests/test_chronological_recall.py` (another chat's
in-progress work). Those files were left untouched, per instruction.
A later `git status --short` re-check during this work returned no
output; no interpretation is offered for that change — the tree was
not edited by this task. The epistemic code in Section 6.1 was read
from the working copy of `memory_engine/memory.py` as it stood at the
time; line numbers are for that copy.

### Section 4

- `~/workspace/mem20/AGENTS.md` — read in full, 108 lines.
  Headings/lines verified by `grep -n`: `# Rules` line 1; `## Session
  Protocol` line 15 (items lines 17–21); `## Access Rules` line 23
  (item line 25); `## Conformance Rules` line 27 (items lines 29–38);
  `## Hygiene Rules` line 40 (items lines 42–51); `## Contribution
  Rules` line 53 (items lines 55–64); `## Anti-Hallucination Rules`
  line 66 (items lines 68–77); `## Persistence Rules` line 79 (items
  lines 81–90); `## Tooling & Discovery` line 92 (items lines 94–95);
  `## Agent skills` line 97 (register-subsystem line 104,
  gate-triage line 106). The file contains no "canonical" / "trumps"
  sentence — verified by reading the whole file.
- `~/workspace/mem20/DIARY.md` — `grep -n "decision #5"` and
  `sed -n '315,325p'`: 2026-11-25 entry, "Sitemap fix (c41bd25):
  root AGENTS.md is canonical (owner decision #5), not /root —
  generator fixed too so the next regen stays correct."
- `~/workspace/mem20/CONTRIBUTING.md` — read head (60 lines): Python
  >= 3.10, CI runs 3.11, pytest markers, "Never hardcode
  `/home/jayson/...`", "What gets a PR rejected" (compileall, generated
  state, docs contradicting code), secret scanning is a repo setting.
- `~/workspace/mem20/CANONICAL.md` — read head (120 lines): canonical
  repo bythewayz66-glitch/mem20, main, MIT; GitHub is the only
  publication channel. No AGENTS.md-canonical claim in the part read.
- `~/workspace/mem20/docs/handoff/AGENT-OPERATING-PROTOCOL.md` —
  169 lines (`wc -l`); grep for `AGENTS.md|canonical|trumps` and for
  `no fake|no stub|placeholder|verify.*guess|remove.*feature` returned
  no hits. Full line-by-line conflict review NOT done — UNVERIFIED.
- "No removing features" / "do not merge mem20core/corez" search:
  `grep -rn --exclude-dir=.git --exclude="*.json" -i "no removing
  features|do not merge.*core|mem20core.*distinct|never.*merge.*corez"`
  across the repo returned no usable hits in the first (broad) run
  (output was polluted by generated HTML in `docs/app/`); the narrow
  re-check `grep -n -i "removing features|merge.*mem20core|distinct.*corez|corez.*distinct"`
  on `CANONICAL.md README.md CONTRIBUTING.md CODE_OF_CONDUCT.md
  DESIGN.md TODO.md AGENTS.md` returned **no hits**. The rules are
  therefore recorded as founder rules (memory) + `governance.py`
  for the first, not as `AGENTS.md` text.
- `~/workspace/mem20/mem20AIonbordz/src/mem20AIonbordz/governance.py`
  — `sed -n '1,140p'`: `Rule` dataclass lines 14–19; `ABSOLUTE_RULES`
  lines 20–115 (10 rules, quoted in 4.9); `SANITY_SWEEP` and
  `PROBE_FIRST` lists following; `render_markdown` at line 132.
  Lines after 140 were not read — the render function's body is
  UNVERIFIED in detail.
- `~/workspace/mem20/SITEMAP.md` — `grep -n -i "onboard|schoolz|AIonbord"`
  (earlier run): line 63 `mem20aionbordz` row; line 88 `mem20schoolz`
  row; line 229 entry-points list; line 276 `mem20schoolz` runtime
  entry.

### Section 6

- `~/workspace/mem20/memory_engine/memory.py` — 4,868 lines
  (`wc -l` with `mcp/memory_tools.py` 2,392). Epistemic vocabulary
  comment + `EPISTEMIC_STATUSES` lines 536–555; `UNVALIDATED_STATUSES`
  line 559; `validate_epistemic_status` lines 562–585 (read via
  `sed -n '536,600p'`); `remember()` signature/docstring + validation
  call lines 1984–2004 (`sed -n '1984,2010p'`); `epistemic_veto`
  lines 2952–3025, `require_epistemic_clearance` lines 3026–3043,
  `PLAN_EXECUTION_GUARD` / `set_plan_execution_guard` /
  `run_plan_execution_guard` lines ~3045–3065 (`sed -n
  '2952,3070p'`); `backfill_epistemic_labels` lines 2773–2804
  (from grep hits only — body not read in full).
- `~/workspace/mem20/mcp/memory_tools.py` — grep for
  `validate_epistemic_status|epistemic`: tool schema requires
  `epistemic_status` (lines 401–414, 895–902, 414 "required" list);
  handler refusal lines 979–981; message line 887.
- `.github/workflows/` — 19 files listed (`ls`):
  `artifact-evidence.yml`, `assemble-serial-28.yml`,
  `assemble-serial-b.yml`, `assemble-serial.yml`, `ci.yml`,
  `contrib-evidence.yml`, `controlz-desktop.yml`,
  `copilot-setup-steps.yml`, `doc-counts.yml`,
  `finance-model-drift.yml`, `mcp-verify.yml`, `mem20-web.yml`,
  `memory-engine-conformance.yml`, `pages.yml`, `pr-gate.yml`,
  `release.yml`, `ruby-sdk.yml`, `series-build.yml`, `zz-probe.yml`.
  Job names per file extracted by grep (see 6.2 table).
- `.github/workflows/pr-gate.yml` — read in full (cat): hygiene job
  (diff-scoped, exit 1 conditions), suite job
  (`continue-on-error: ${{ vars.MEM20_REQUIRE_GREEN_SUITE != '1' }}`,
  `REQUIRE_GREEN_SUITE` env default `'0'`), preflight job
  (`continue-on-error: true`, runs `tools_preflight.py $pkgs` on
  changed Option C packages). This is also the **only** CI wiring of
  `tools_preflight.py` found (`grep -rn tools_preflight
  .github/workflows/` = one hit, pr-gate.yml line 223).
- `.github/workflows/ci.yml` — head (120 lines) read: `syntax` job,
  diff-scoping, gitlink/bytecode/DB-state/host-path/secret guards,
  duplicated-`core.py` guard line 114 (issue #17). `grep -n
  "continue-on-error" ci.yml doc-counts.yml mcp-verify.yml
  memory-engine-conformance.yml finance-model-drift.yml
  contrib-evidence.yml artifact-evidence.yml` returned **nothing**
  (exit 1). The `tests` job's full steps were not read — UNVERIFIED
  in detail.
- `.github/workflows/doc-counts.yml` — grep for `name:|run:`:
  runs `scripts/ops/check-doc-counts.py --self-test` then
  `check-doc-counts.py` ("Fail on any retired tool/domain band in a
  live doc").
- `scripts/ops/check-doc-counts.py` — head (60 lines) read: doc-count
  drift gate; live pin from `docs/surface.json`; scope list; exit
  codes 0/1/2.
- `docs/surface.json` — head read: cross-check `ast_domains: 138`,
  `ast_tools: 546`, `only_ast: []`, `only_live: []`.
- `.github/workflows/finance-model-drift.yml` — grep: runs
  `docs/finance/compute_model.py --check`, regenerates artefacts and
  asserts unchanged, ledger append-only, SOM arithmetic shown,
  live 546/138 + retired provenance, house numbers verbatim.
- `.github/workflows/mcp-verify.yml` — grep: runs `verify_mcp.py`
  and `scripts/surface_manifest.py --check`.
- `.github/workflows/memory-engine-conformance.yml` — grep: conformance
  jobs per `matrix.backend` plus a nightly job; no `continue-on-error`.
- TODO/stub/placeholder CI scan: `grep -rn -i
  "TODO|FIXME|XXX|stub|placeholder|fake.*code|mock"
  .github/workflows/` returned exactly one hit:
  `pages.yml:77` ("deployed editor silently falls back to mock" —
  a comment). **No enforcement check for fake/stub/placeholder code
  exists in CI.**
- Branch protection: `gh api
  repos/bythewayz66-glitch/mem20/branches/main/protection` →
  `{"message":"Branch not protected", … "status":"404"}` (HTTP 404).
  `gh --version 2.102.0`; `gh auth status` — logged in as
  `bythewayz66-glitch`, token scopes `gist, read:org, repo`;
  `gh api rate_limit` remaining 4993. Repo variables:
  `gh api repos/bythewayz66-glitch/mem20/actions/variables --jq
  '.variables[].name'` returned **no names** (so
  `MEM20_REQUIRE_GREEN_SUITE` is unset as verified). Branch `main`
  at check time: commit `7020e50` (PR #482 merge, 2026-11-29).
- Drift scripts: `ls scripts/` and `grep -rln --include="*.py" -i
  drift scripts/ops/` — only `scripts/ops/check-doc-counts.py`
  matched. No single repo-wide drift-percentage gate was found in
  code or CI.

### Onboardz finding

- **555-name source of truth:**
  `~/workspace/your_files/mem20-z-folders-scan.md` — header lines
  1–5 read (`head -n 60`): title, "Scanned: 2026-11-29 23:40 UTC",
  SOT statement (quoted in the finding); 1,979 lines total
  (`wc -l`); sections at lines 7, 202, 204, 207. `grep -n
  "mem20AIonbordz|mem20aionbordz|aionboardz"` → lines 95, 936–937,
  1822–1823 for `mem20AIonbordz`; `grep -c aionboardz` = **0**.
  Section 3 (line 204): "/opt/mem20 (deployed copy, if present on
  this machine)" — "(not present on this machine)".
- **Repo spelling counts:** `grep -r -F -i "aionboardz"
  --exclude-dir=.git --exclude-dir=__pycache__ --exclude="*.json" .`
  in `~/workspace/mem20` = **0 lines**; same for `aionbordz` =
  **44 lines in 15 files**: `SITEMAP.md`,
  `docs/mem20z-short-list-inventory.md`,
  `docs/ops/roster-verification-2026-10-27.md`,
  `docs/ops/tests-failure-repro-2026-11-01.md`,
  `docs/renovation/4.0/RENOVATION_PLAN.md`,
  `docs/renovation/4.0/subsystem-assignments.csv`,
  `gateway/mem20_gateway.py`, `mem20AIonbordz/README.md`,
  `mem20AIonbordz/pyproject.toml`,
  `mem20AIonbordz/src/mem20AIonbordz/__init__.py`,
  `cli.py`, `pack.py`, `pin.py`, `verify.py`,
  `mem20AIonbordz/tests/test_mem20aionbordz.py`,
  `teamz/server/app/skills_catalog_agent.jsonl`.
  (An earlier broad `grep -rn -i "onboard"` across the whole repo
  also returned hits, but its output was truncated at 170 KB and is
  not relied on for any number here.)
- **Coordinator's search (reported, not re-run):** `find ~/workspace
  -maxdepth 4 -iname "*aionboard*"` = nothing; `grep -rli
  "aionboard"` across `~/workspace/mem20` = nothing. Consistent
  with the spelling finding. My own re-check: `find ~/workspace
  -maxdepth 4 -iname "*aionboard*"` = nothing (empty output, exit 0).
- **GitHub orgs:** `gh repo list bythewayz66-glitch --limit 200
  --json name` = 22 repos (teamz, mem20, CueLiez, the-z-corps,
  project-6, mem20-brainz, ElkExposer, mem20-audit, mem20-ce,
  mem20-info-redirect, mem20-store-redirect, mem20-org-redirect,
  Aba, PlayGround, agent-harness, Terrysguidetothegalaxy,
  ai-native-kali, mem20-companion, greenroom-landing, petrichor,
  altima2000-blender-asset, altima2000) — no onboardz/aionbordz.
  `gh repo list JaysonAIOnline --limit 200 --json name` = 17 repos
  (sales, mem20kilnz-engine, oreo, crewAI, mcp-cognitive-substrate,
  mem20-site, mem20-substrate, mem20-unimpc-3d, opencode-mem20,
  hermes-agent-mem20, gbrain-mem20, hermes-messenger,
  Hermes3D-Mem20, freecad-mcp-mem20, hermes-office-mem20,
  autonovel-mem20, freecad_mcp_mem20) — no onboardz/aionbordz.
  `gh api "search/repositories?q=aionboardz"` total_count **0**;
  `q=onboardz` total_count **2**, both unrelated (listed in the
  finding); `gh api "search/code?q=aionboardz+repo:bythewayz66-glitch/mem20"`
  total_count **0**.
- **mem20AIonbordz files read (read-only, not run):**
  `mem20AIonbordz/README.md` (full), `pyproject.toml` (full),
  `src/mem20AIonbordz/__init__.py` (5 lines, full),
  `src/mem20AIonbordz/cli.py` (140 lines, full),
  `src/mem20AIonbordz/discover.py` (333 lines, full),
  `src/mem20AIonbordz/pack.py` (421 lines, full),
  `src/mem20AIonbordz/verify.py` (125 lines, full),
  `src/mem20AIonbordz/pin.py` (100 lines, full).
  `facts.py` (75 lines) and `governance.py` (181 lines) and
  `__main__.py` (5 lines) were checked by function-name grep and,
  for governance, by `sed -n '1,140p'`; `facts.py`'s full body was
  not read line-by-line. Test file: `grep -c "def test"
  tests/test_mem20aionbordz.py` = **41** (vs README's "40 tests").
  Total module lines: 1,879 (`wc -l` over the nine source/test files).
- **Duplicate copy:** `ls ~/workspace/mem20-cap5000/mem20AIonbordz/`
  = `README.md pyproject.toml src tests`; `ls …/src/mem20AIonbordz/`
  = `__init__.py __main__.py cli.py discover.py facts.py
  governance.py pack.py pin.py verify.py`. No diff between the two
  copies was run — identity UNVERIFIED.
- **SITEMAP / gateway / toolchest:** `SITEMAP.md` line 63
  (`mem20aionbordz`, 1,562 lines, 1 entry point) and line 229
  (`mem20aionbordz = mem20AIonbordz.cli:main`); `gateway/mem20_gateway.py`
  lines 379–381 (`mem20AIonbordz`, entry `python -m mem20aionbordz
  --help`); `toolchest/inventory.json` lines 19998–20054 (subsystem
  entry, `pkg=mem20aionbordz v0.1.0`, console `mem20aionbordz`,
  target `mem20AIonbordz.cli:main` — from the earlier broad grep
  output, not re-read in full).
- **555-list checks for other names in Section 4:** `mem20schoolz`
  scan lines 173–174; `mem20sitemapz` lines 183, 1062–1063;
  `mem20agentz` lines 98–99; `mem20corez` lines 118–119. `mem20core`
  (no `z`), `toolchest`, `gateway`, `braid`, `cog`, `memory_engine`:
  **not** on the list (grep for `/mem20core$|/toolchest$|/gateway$|/braid$|/cog$|/memory_engine$`
  returned no lines) — but all six directories were confirmed
  present by `ls -d ~/workspace/mem20/mem20core ~/workspace/mem20/mem20corez
  ~/workspace/mem20/toolchest ~/workspace/mem20/gateway ~/workspace/mem20/braid
  ~/workspace/mem20/cog ~/workspace/mem20/memory_engine`. This is
  the basis for the scope limit in 4.11. `mem20kilnz` was checked
  only by substring count (6) — individual lines not verified.
- **jnet1:** not checked for this item, per the parent's instruction
  that the avenue is no longer needed. UNVERIFIED.

### Things deliberately not verified (do not present as fact)

- Whether every planning path in mem20 actually calls
  `run_plan_execution_guard` / `require_epistemic_clearance`.
- The full step lists of `ci.yml`'s `tests` job, `contrib-evidence.yml`,
  and `artifact-evidence.yml`; whether any job detects `skip`/`xfail`/
  `mock` in tests; whether `check_version_consistency.py` / the
  `lock-pin` job fail a run on version skew.
- A full line-by-line conflict review of
  `docs/handoff/AGENT-OPERATING-PROTOCOL.md` against `AGENTS.md`.
- The "7 conformance criteria" named in Conformance Rule 9 — the list
  itself was not located in this work.
- mem20AIonbordz test results (tests were not run); the README's
  "40 tests, all passing" against the 41 `def test` lines counted by
  grep; whether the two `mem20AIonbordz` copies are identical; whether
  it is deployed on jnet1; whether it has any MCP tools (none found in
  the checks done — not an exhaustive MCP surface search).
- The `mem20AIonbordz` README's claim about `mem20schoolz` (human
  teaching runtime) was taken from that README's crosscheck note; it
  was not independently verified against `mem20schoolz`'s code.

---

## Appendix C — Known gaps and open questions

Things found while writing this manual that are unresolved, unverified, or honestly missing. Each item names its source section.

1. **License disagreement.** README says Apache-2.0; CANONICAL.md says MIT. Neither is asserted as settled anywhere in this manual. (Section 1)
2. **The store tool is `memory_store`, not `memory_remember`.** There is no tool called `memory_remember` anywhere in the code. Any document, message, or habit that says otherwise is wrong. (Section 3, §0)
3. **Pack/pin tool-name mismatch — UNVERIFIED.** The onbordz pack names `mem20_self_model_get`, `mem20_self_model_create`, `mem20_memory_pin_block`, but the MCP server registers `self_model_get`, `self_model_create`, `memory_pin_block`, and no `mem20_` prefixing rule was found in the MCP code. Try the pack's name first, fall back to the registered name, and report the mismatch. (Section 3)
4. **Onbordz test count — UNVERIFIED.** The README says 40 tests, all passing; the test file contains 41 test definitions by grep. Tests were not run while writing this manual, so no pass/fail claim is made. (Appendix A)
5. **No enrollment step in schoolz; no coded handoff between onbordz and schoolz.** The "pack first, then schoolz" order in Section 3 is the briefed sequence, not an integration. (Section 3)
6. **`main` has no branch protection.** The GitHub API returns 404 "Branch not protected": no required checks, no required reviews. Every CI failure in Section 6 is a failed run, not a blocked merge. (Section 6)
7. **No CI scan for fake code, stubs, placeholders, or TODOs.** A grep over all workflows found exactly one hit (a comment in `pages.yml`). Those rules have no CI penalty. (Section 6)
8. **The test suite is advisory unless `MEM20_REQUIRE_GREEN_SUITE=1`.** No such variable is set (verified via the API: no variables returned). (Section 6)
9. **The Nov 28 incident and the Nov 29 founding principle are memory-corroborated, not repo-verified.** No matching record was found in DIARY.md. They are recorded here as briefed history, not as repo-verified fact. (Section 1)
10. **Counts are working-tree measurements.** 546 tools / 138 domains were measured against the working tree on 2026-11-29; committed `docs/surface.json` and the AST catalog agree exactly, so the served set was unaffected. (Section 2)
11. **jnet1 live deploy state was not checked while writing this manual — UNVERIFIED.** The deploy leg of the "done" bar rests on the recorded pattern, not on a live check performed for this manual. (Sections 1, 4)
12. **Whether `mem20aionbordz` is installed on the box — UNVERIFIED.** The install step is quoted from its README only; it was never run. (Section 3)
13. **The `mem20-cap5000` copy of mem20AIonbordz was not diffed against the repo copy.** Identity between the copies is unverified. (Appendix A)
14. **Two "canonical" claims do not come from AGENTS.md.** "AGENTS.md is canonical" comes from DIARY.md, 2026-11-25 (owner decision #5). "Never remove features" and the mem20core / mem20corez no-merge rule are founder rules (memory, and onbordz governance for the former), not rules in AGENTS.md. (Section 4)
15. **`civilization_tools.py` declares tools the server does not serve.** Its mixin is not wired into `Mem20MCPServer` yet, so its tools are correctly absent from the 546. (Section 2)
16. **`memory_probe`'s `min_trust` argument is accepted but never used by its handler.** (Section 3)
17. **The `imagined` status is not blocked on the grounded store path.** The "don't store imagined facts here" rule is guidance, not code-enforced. (Section 3)
