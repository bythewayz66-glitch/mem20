# Subdomain audit — 18 Dec 2026 (Jesse order 23:02 MST)

Scope: kilnz / control / mcp / app / status, plus inventory of every
other public page/subdomain in the estate census. creative.mem20.com
owned by another team — not touched. No spending, no secrets, no
price changes. Kilnz engine untouched (site content/deploy only).

Truth used: Kilnz 1,593 ops / 1,323 AI-only, v9 slice 1 live, CI
1,953/0/0; mem20 602 tools / 146 domains; 369 agents. The 602 was
re-verified live by MCP `tools/list` during this audit.

## Per-subdomain before / after

### kilnz.mem20.com — Cloudflare Worker `kilnz-site`, serves repo `main`
- Before: 200. Counts already dynamic (page reads `/features.json`
  at load; fallback markup 1,593/1,323). Stale: "v8 run complete"
  banner + meta description; `/status.json`, `/health`, `/sitemap.xml`
  404.
- After: banner/meta say v9 slice 1 live (v8 completion kept as
  history); dated CI line "18 Dec 2026: 1,953 passed / 0 failed /
  0 skipped"; Worker generates `/status.json` + `/health` at request
  time from the live generated `features.json`, plus `robots.txt` /
  `sitemap.xml`. Mechanism: push `main` updates the site (5-min edge
  cache); Worker redeployed for the new routes.
- Evidence: live page shows v9/CI text; `/status.json` 200 with
  op_count 1593, ai_only 1323, version 6.0.0, fresh generated_at.

### control.mem20.com — tunnel `mem20-control` → jnet1 :8890
- Before/after (unchanged, verified honest): SPA shell 200;
  `/api/health` 200 `{"status":"ok","service":"mem20-control",
  "version":"0.1.0","uptime_s":…}` (dynamic uptime, ~12 days);
  protected APIs (`/api/registry`, `/api/websites/health`) 401
  without auth; unknown API routes 404 JSON; no stale counts in the
  JS bundle (all data via `/api/*`). Not a stub — a real auth-gated
  control plane. Dynamic status: now probed by status.mem20.com.
- Remainder: none in this slice. Changing the control service
  itself means a jnet1 deploy/restart — deliberately not done for a
  status page.

### mcp.mem20.com — tunnel → jnet1 :8082, MCP protocol endpoint
- Before/after (unchanged, verified honest): bare GET 400
  "Missing session ID" (correct protocol behaviour, not a web page);
  `initialize` 200 with session id; `tools/list` returns **602**
  tools live. Dynamic status: status.mem20.com performs a real
  initialize + tools/list handshake (120 s cache, session deleted).
- Gap: `serverInfo.version` is an empty string. Fixing it means
  editing/restarting the MCP server on jnet1 — flagged for the
  mem20 core owner, not faked around here.

### app.mem20.com — was dead, now honest landing
- Before: connection failure (000). Root cause: **nothing existed**
  — no DNS record, no tunnel ingress, no Worker. Census line "ready
  once a runner is listening" had no runner behind it.
- After: Worker `mem20-status` custom domain. Page states plainly
  there is no standalone mem20 app yet, links what exists (MCP,
  docs, control), and shows the same live-probed counts/status.
  No fake app, no new infra, no spending.

### status.mem20.com — was dead, now live-probe status
- Before: connection failure (000), same root cause as app
  ("waiting on a status service" — the service never existed).
- After: same Worker. At request time (120 s edge cache) it probes
  every public surface, Kilnz `features.json`, control
  `/api/health`, and MCP `tools/list`; renders HTML at `/` and JSON
  at `/api/status.json` (200 all-ok / 503 degraded). Counts are
  live-sourced; 369 agents / 146 domains have no live public source
  and are labelled census-dated in the JSON, never as live.
- Evidence: first live probe all-ok — 602 tools, 1,593/1,323 Kilnz,
  11 surfaces 200.

## Full public inventory (census said 11 subdomains, 9 respond)

Actual DNS/Worker/tunnel state found 18 Dec 2026 — 14 subdomains
plus apex/www, all responding after this slice:

| Host | Mechanism | State |
|---|---|---|
| mem20.com / www | GitHub Pages | 200 / 301 |
| creative.mem20.com | Worker `mem20cp-site` | 200 (other team) |
| claim.mem20.com | Worker `claim-site` | 200 |
| kilnz.mem20.com | Worker `kilnz-site` | 200, dynamic (above) |
| status.mem20.com | Worker `mem20-status` | **new, 200 dynamic** |
| app.mem20.com | Worker `mem20-status` | **new, 200 honest landing** |
| control.mem20.com | tunnel → :8890 | 200, auth-gated app |
| mcp.mem20.com | tunnel → :8082 | MCP protocol, 602 tools |
| shop.mem20.com | tunnel → :8891 | 200 (shop team) |
| store.mem20.com | tunnel → :8893 | 200 (shop team) |
| docs.mem20.com | tunnel → :8894 | 200; "602-tool" hardcoded in copy — correct today, will drift; docs owner should source it from status JSON |
| teamz.mem20.com | tunnel → :8895 | 302 → /teamz/ 200 (not in census) |
| cueliez.mem20.com | tunnel → :8896 | 200 (not in census) |
| rewardforge.mem20.com | tunnel → :8787 | 200; HEAD 501, GET fine |
| mem20.org / .store / .info | GitHub Pages stubs | 200 |
| control/shop.jaysonai.online | same tunnel | ingress exists (legacy zone) |

Notes for other owners (not changed here): shop/store static copy
contains both "Shop open" and "Not selling yet" (JS toggles one —
verify no-JS rendering); docs product counts read 27 store / 19
shop; rewardforge HEAD returns 501.

## Commits / deploys

- PR #607 merged to `main` (fc075a0): kilnz site + `mem20statusz/site/`.
- Workers deployed: `kilnz-site` (new routes), `mem20-status`
  (new) with custom domains status + app (DNS + certs created by
  Cloudflare). Same account/plan as existing Workers — $0.
- Remainder: MCP `serverInfo.version` empty (jnet1 core owner);
  docs hardcoded 602 (docs owner); live public source for agent /
  domain counts does not exist yet — status page labels them dated
  until one does.
