# Retired infra purge — allowlist and verification (G8)

**Task:** purge retired `Sidney` / `gabe` / `jaysonai` references from `main`, and verify no live
service or systemd unit still points at them.
**Owner directive:** `docs/ops/owner-directive-2026-11-01.md` @ `06fa1220e964f84aabac78127fc18463dfa6798d`, row 5 (Server Builder, gap G8).
**Baseline:** `main` = `48c241a1` (`v4.0.0`).
**Branch:** `chore/g8-purge-retired-infra-2026-11-01`.

## 1. Two different things share the name "retired" — do not treat them alike

| Identity | What it is | State (verified 2026-11-01) | Action |
|---|---|---|---|
| `jaysonai.online` **zone** and the hosts in it (`mem20.`, `shop.`, `control.`, `docs.`, `jnet1.`, apex, `www`) | the retired **infrastructure**: a DNS zone plus the boxes behind it | `jaysonai.online` apex → **NOERROR** (zone still delegated to Cloudflare NS); `mem20.jaysonai.online` → **NXDOMAIN, Status 3** on both Cloudflare and Google DoH | **purged** from live code and live docs |
| the retired **publish host** (`216.198.115.91`) and its **publish gate** | the SSH/rsync target and the gate that routed to it | host unreachable: `2222` → no route, `22` → timeout, `80` → timeout; `sidney` and `gabe` do not resolve | **purged** from live code and live docs |
| `JaysonAIOnline` **GitHub org** | a *different, live* thing: the upstream org still serving `JaysonAIOnline/oreo` (**HTTP 200**), a pinned dependency of `mem20agentz` | **live** | **kept** — attribution and a dependency source, not retired infra |

`mem20.jaysonai.online` is **not** recreated by this change. It is NXDOMAIN on both resolvers and
`jaysonai.online` is delegated to Cloudflare NS; the directive says to leave it dead. Nothing in
this branch creates a DNS record, a host, or a tunnel. Re-verified after the final commit:
`mem20.jaysonai.online` → Status **3** on both resolvers.

## 2. What was purged

Live code paths — the ones that could actually *act* on a retired name:

| File | Before | After |
|---|---|---|
| `mem20controlz/mem20controlz/websites.py` | `FLEET_SITES` shipped **8 retired hostnames** as the panel's fleet inventory, each rendered by the Websites tab | `FLEET_SITES = []`; the planned-vs-observed drift mechanism and its tests are unchanged |
| `mem20controlz/.../web/src/tabs/Websites.jsx` | comment named the retired zone | comment describes the state without naming it |
| `tools/gen_completion_audit.py` | comment named the retired zone | comment describes the state without naming it |
| `packaging/deb/build-deb.sh` | `Maintainer: JaysonAI <noreply@jayson.ai>` — shipped in **every `.deb`** | `Maintainer: mem20 maintainers <bythewayz66@gmail.com>` |
| `mem20-sdk-ruby/lib/mem20/version.rb` | comment tied `SERVER_VERSION` to the retired host | states the validated server release only |

Live docs — served or read as current guidance:

| File | Why it mattered |
|---|---|
| `docs/dashboard.html` | **served on GitHub Pages.** A whole panel titled *"Publish path — Sidney via gabe"* told readers the canonical publish target *is* the retired server. Replaced with the real rule: GitHub is the only publication channel. |
| `CANONICAL.md` | the canonical-designation document; named the host and gate |
| `CHANGELOG.md`, `docs/releases/v3.1.0.md` | release records naming the host and gate |
| `mem20-sdk-ruby/README.md`, `docs/EVIDENCE.md`, `docs/API.md`, `docs/INSTALL.md` | SDK docs naming the host as the verification/publication surface |
| `docs/ops/corrections-2026-10-26.md` | said "GitHub is the delivery surface **until Sidney is back**" — an instruction to wait for a host that will never return. Now a dated historical record. |

## 3. Allowlist — the only places the tokens may remain

`git grep -ciE 'sidney|gabe'` on this branch returns **94 files / 758 hits**, and every one of them
is accounted for below: **78 files** are the `published/` archive (A1) and **16 files** are the
named entries A2–A16. There are **0** hits outside this allowlist.

> **Amended 2026-12-11 (issue #449).** The gate's bare case-insensitive `sidney|gabe`
> pattern had gone permanently red (841 hits / 88 files on `main` @ `0a214d2`): "Gabe" is
> now a comic/live-action character and "Sidney" is the agents' chat room, neither of
> which is retired infrastructure. The pattern now matches identifier forms only —
> lowercase `sidney`/`gabe` word tokens, their path/command compounds
> (`sidney-mem20-deploy`, `deploy_to_sidney.sh`, `gabe-bundle/`, `~/.ssh/sidney*`), the
> retired host IP `216.198.115.91`, the retired zone `jaysonai.online`, and capitalised
> "Sidney" in an infrastructure context ("Sidney host", "Sidney/gabe", "via Sidney").
> Adding the IP/zone surfaced dated retirement records that name them; those are A17–A21
> below. Measured after the change: **115 files / 789 hits, 0 non-allowlisted**, gate
> passed including the `mem20controlz` suite (33 passed). Proper-noun character/room
> mentions (`Gabe's Water Shack`, `Sidney room`, `gabes-watershack-*.pdf`) no longer
> match; `ssh sidney`, `deploy via gabe`, the IP, and the zone still do.
>
> **Amended 2026-11-07.** A14–A16 were added when the G8 gate was found failing on five
> non-allowlisted files. Two of them (`serial-2026-11-01.md`, `serial-2026-11-01b.md`) are the
> chronicle's own account of the retirement and cannot be rewritten without falsifying the
> measurement they publish; the recon inventory and its generator must be able to name the
> pattern they detect; and `reference/v3/cities15000.txt` is a GeoNames gazetteer whose `Sidney`
> and `Gabela` hits are place names. The gate now reports **0 non-allowlisted files**.

Each entry is a *reason the token cannot be removed without destroying evidence or breaking a real
path*, not a convenience exemption.

| # | Path | Category | Why it must stay |
|---|---|---|---|
| A1 | `published/**` (78 files) | **immutable archive** | `published/` is the GitHub-side permanent copy of every delivered artifact, integrity-pinned by `published/MANIFEST.tsv` (per-file sha-256). Editing a preserved file breaks the manifest and destroys the record of what was actually shipped. `published/README.md` rule 3: *"never edit a preserved file in place."* Many of these files *are* the deploy scripts and publish reports that named the retired host — rewriting them would falsify the delivery record. |
| A2 | `.sitemap/sitemap.json` (2) | **generated snapshot** | a point-in-time index (`root: /opt/mem20`, `generated_at: 2026-10-28T23:54:00-0600`) of README text, including `published/README.md` verbatim. `sitemap build` regenerates it wholesale; hand-editing would desynchronise the index from the tree it describes and would not survive the next build. |
| A3 | `docs/ops/branch-inventory-2026-10-31.md` (8) | **dated audit record** | names the git branch `chore/retire-jaysonai-sidney-gabe`. A branch name is a git ref, not infrastructure; rewriting it would falsify the inventory. This document is also what *records* G8. |
| A4 | `docs/ops/branch-disposition-2026-10-31.md` (10) | **dated audit record** | same branch name, plus the dated retirement finding. |
| A5 | `docs/ops/owner-directive-2026-11-01.md` (5) | **the directive itself** | quotes the gap statement and the verified DNS/host findings. It is the authorising document; it cannot be edited to hide what it authorises. |
| A6 | `docs/ops/tag-audit-2026-10-31.md` (1) | **dated audit record** | already states *"Sidney and gabe are retired and are not used by this audit"* — a correct retirement statement, not a live reference. |
| A7 | `docs/ops/roster-verification-2026-10-27.md` (1) | **dated audit record** | same: records the retired host as dark. |
| A8 | `docs/gtm/claim-ledger.md` (1) | **verbatim commit subject** | quotes the subject of `f1672473` — *"chore(infra): purge retired jaysonai.online / Sidney / gabe references (#145)"*. Altering it would make the ledger cite a commit message that does not exist. |
| A9 | `docs/market/market-claims-consistency-2026-10-31.md` (4) | **real on-disk path** | cites `published/sites/54ed398d-…/documents/mem20-market-research-v3/gabe-bundle/`, a directory that **exists** in the archive. The path is the citation. |
| A10 | `docs/pricing/RECONCILIATION_NOTE.md` (2) | **real on-disk path** | same `gabe-bundle` directory. |
| A11 | `scripts/sweep-tool-counts.py` (2) | **real on-disk path** | its `ROWS_PAGES` / `PASS2_FILES` sets must name the file they rewrite; that file lives under `gabe-bundle/`. Removing the entry would silently stop the sweep from correcting that page. |
| A12 | `docs/ops/retired-infra-allowlist-2026-11-01.md` | **this document** | it must be able to name what it allows. |
| A13 | `scripts/verify-retired-infra-purge.sh` | **the gate** | it must be able to name the pattern it enforces. |
| A14 | `docs/app/narrative/serial-2026-11-01.md`, `docs/app/narrative/serial-2026-11-01b.md` | **dated chronicle** | these two instalments are the serial's own account of the retirement. `serial-2026-11-01b.md` §7 is titled *"Sidney and gabe: retired, and still on `main`"* and its evidence block is a set of `git grep` commands whose **output** is the retired tokens. The tokens are the subject of the record, not a live reference; rewriting them would falsify the measurement the post exists to publish. |
| A15 | `docs/recon/README.md`, `docs/recon/stale-file-inventory-2026-11-07.json`, `scripts/stale-file-inventory.py` | **the inventory and its generator** | the reconnaissance inventory records *which files carry the retired tokens*; its `stale_pattern` column and the generator's `RETIRED` regexes must be able to name the pattern they detect. Removing the tokens would make the inventory claim zero findings while the gate still fails. |
| A16 | `reference/v3/cities15000.txt` | **false positive — data file** | a GeoNames gazetteer (34,195 rows). Its `Sidney` hits are an alias of **Sydney, AU** (`2147714`) and its `Gabe`/`Gabela` hits are **Gabela, AO** (`3348613`) and `Gabrovo`/`Mangabeira` place names. These are unrelated proper nouns, not the retired host or publish gate. The file is reference data and must not be edited. |
| A17 | `docs/app/narrative/serial-2026-11-21.md`, `docs/app/narrative/serial-2026-11-21b.md` | **dated chronicle** | same rationale as A14: later instalments recounting the retirement and quoting the gate's own output/paths. |
| A18 | `docs/series/chronicles/**`, `docs/series/data/chronicles.json` | **generated chronicle rendering** | the published HTML/feed/index generated from the A14/A17 serial instalments; hand-editing generated pages would desynchronise them from their source instalments. |
| A19 | `docs/recon/stale-file-inventory-2026-11-21.json` | **inventory data** | same rationale as A15: the 2026-11-21 recon inventory records which files carry the retired tokens. |
| A20 | `CHANGELOG.md`, `DIARY.md`, `docs/controlfiles/DIARY.md`, `docs/releases/v3.1.0.md`, `docs/ops/corrections-2026-10-26.md`, `docs/ops/agent-contribution-plan-2026-11-07.md`, `ops/workload-roster-2026-11-01.md`, `docs/renovation/4.0/RENOVATION_PLAN.md`, `roadmaps/mem20-fleet-build.json` | **dated retirement records / constraints** | each names the retired zone or host IP only to record that it is retired/dark/NXDOMAIN or to forbid wiring it back in. Removing the name would destroy the retirement evidence the gate exists to protect. |
| A21 | `docs/analytics/dashboard.html`, `docs/analytics/data/repo-analytics.json` | **generated snapshot** | generated 2026-11-16 analytics data; the zone appears only inside a historical commit-author email in the generated commit data. |

**Not allowlisted, and therefore purged:** every other tracked file. In particular the previously
offending `docs/dashboard.html` (3 hits), `CANONICAL.md` (4), `CHANGELOG.md` (2),
`docs/releases/v3.1.0.md` (2), `mem20-sdk-ruby/**` (6), `mem20controlz/**` (2),
`docs/ops/corrections-2026-10-26.md` (3), `packaging/deb/build-deb.sh` (1) and
`tools/gen_completion_audit.py` (1) now return **0**.

### `jaysonai` — a separate question

`git grep -ciE 'jaysonai'` is **not** the acceptance gate (the directive's gate is `sidney|gabe`).
For completeness, the surviving `jaysonai` hits (77 files) fall into three classes and all three are
kept:

1. **`JaysonAIOnline` GitHub org** — `CANONICAL.md`, `README.md`, `docs/README.md`,
   `docs/sdk/cpp/source-ledger.md`, `docs/hygiene/oreo-gitlink.md`, `mem20agentz/pyproject.toml`.
   Live org (HTTP 200), pinned dependency, deliberate attribution.
2. **Dated audit records / branch names** — `docs/ops/*-2026-10-3*.md`, `docs/gtm/claim-ledger.md`,
   `CHANGELOG.md` (the `JaysonAIOnline/mem20` → `bythewayz66-glitch/mem20` URL migration note).
3. **Product/brand strings** — `mem20gamez` `companyName`, `mem20officez` harvested dashboard,
   `mem20botz/identity.py` operator profile, `entries/project.md`, `roadmaps/*`. The operator's own
   name and branding, not the retired DNS zone. Removing a person's name from their own product is
   not this task.

The retired **zone** `jaysonai.online` now appears only in `CHANGELOG.md` and
`docs/releases/v3.1.0.md` as the dated retirement record, plus the A1/A2 archive.

## 4. No live service or systemd unit points at them

| Check | Command | Result |
|---|---|---|
| Remote-host directives in any unit | `git grep -nE 'Host=\|HostName\|ssh \|rsync\|sftp\|scp \|StrictHostKey' -- '*service*' '*timer*' ':!published/'` | **no matches** |
| Shipped unit template | `systemd/mem20.service.template` | clean — `ExecStart=__MEM20_VENV_PYTHON__ __MEM20_WORKDIR__/mcp/mcp_server.py`, local only |
| Deployed unit generator | `packaging/deb/build-deb.sh` | clean — rewrites `ExecStart` to `/opt/mem20/venv/bin/mem20-mcp` |
| Unit health probe list | `mem20controlz/.../websites.py` `UNIT_CANDIDATES` | 5 local units (`mcp-server`, `mem20controlz`, `mem20cviz`, `mem20ucgz`, `mem20sensorz`) — none remote |
| CI workflows | `git grep -nE 'sidney\|gabe\|jaysonai\|216\.198' -- '.github/*'` | **no matches** |
| Archived units | `published/.../mem20-sync.service`, `mem20-sync.timer`, `mem20.service` | archive only (A1). `ExecStart` is local; the only host mention is a comment in the timer. Not installed from this repo. |
| Host reachability | `curl` + `/dev/tcp` to `216.198.115.91` | `2222` → no route; `22` → timeout; `80` → timeout |
| Name resolution | `getent hosts sidney` / `gabe` | both **NXDOMAIN** |

## 5. Acceptance

```bash
bash scripts/verify-retired-infra-purge.sh
```

The gate greps the branch, subtracts exactly the allowlist above, and exits non-zero if anything
else matches. It also re-runs the `mem20controlz` suite, because the `FLEET_SITES` change touches
tested code.

Measured on the final commit, from a **clean clone of the remote branch**:

```
BRANCH_SHA=5b8c636fbb4585fd55586e8bbb67d9a7cf4800bd
== files with a hit: 88   hits: 660
== non-allowlisted files: 0   non-allowlisted hits: 0
GATE PASSED: every remaining reference is allowlisted.
== mem20controlz suite
33 passed
```

Re-measured 2026-11-07 on `fix/stale-refs-2026-11-07` after A14–A16 were added:

```
BRANCH_SHA=54435ef580d97d4f3968218cd87e514e5ae58b19
== files with a hit: 94   hits: 758
== non-allowlisted files: 0   non-allowlisted hits: 0
GATE PASSED: every remaining reference is allowlisted.
== mem20controlz suite
33 passed
```

## 6. What this does not do

- Does not delete or rewrite the `published/` archive or its manifest.
- Does not touch DNS. `mem20.jaysonai.online` stays NXDOMAIN; no record is created.
- Does not remove the `JaysonAIOnline` org attribution or the pinned `oreo` dependency.
- Does not close the `chore/retire-jaysonai-sidney-gabe` branch — that is GitHub Repo Assistant's
  row (directive §3 row 1 / `branch-disposition` §8).
- Does not restore the executable bit on `tools/gen_completion_audit.py`. The commit API cannot set
  file modes, so that file landed as `100644` where `main` has `100755`. Content is byte-identical
  apart from the one comment hunk; `chmod +x tools/gen_completion_audit.py` fixes the mode.
