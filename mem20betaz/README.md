# mem20betaz — Beta Testing (AI beta-testing of live production)

An AI beta-tester that probes the LIVE production surfaces for edge cases
and reports every failure with proof: what was probed, what was sent,
what came back, what should have happened.

## Safety boundary (hard rule)

Safe mutations only. Test accounts and synthetic events are allowed;
everything else is refused and the refusal is recorded.

- Test accounts are created with the `betaz-` prefix and a
  `@betaz-test.invalid` email, and disabled again in a `finally` block.
- Stripe events are synthetic, signed with the webhook secret the same
  way the shop's own tests sign them. **No real money moves, no real
  charge is ever created, no real customer data is ever touched.**
- Any probe step naming a non-betaz username, a non-betaz email, or a
  target outside the known live surfaces is refused.

## Surfaces (money paths first)

| surface | base (live) | probes |
|---|---|---|
| shop | 127.0.0.1:8891 | health, readiness, catalog, checkout refusals (unknown SKU, empty SKU, quantity 0, bad Bearer), webhook refusals (no signature, bad signature), synthetic grant, replay refusal, unknown event type |
| store | 127.0.0.1:8893 | health, readiness, catalog |
| accounts | 127.0.0.1:8891 | login refusals (unknown user, empty, wrong password), test-account login, /me bad token + test token, claim with no grants, entitlement list |
| mcp | 127.0.0.1:8082 | tools/list anonymous (full surface), tools/list with a one-entitlement token (strictly smaller) + a call outside it refused, bad token 401 |
| control | 127.0.0.1:8890 | health, auth status, dreams admitted from loopback, dreams + dreams manifest refuse proxied loopback (401) |
| docs | 127.0.0.1:8894 | home page, product page |

33 probes in total. Every finding is stored in a SQLite WAL database
with its expected outcome, observed outcome, and evidence.

## CLI (runnable)

```bash
cd /opt/mem20
PYTHONPATH=/opt/mem20 /opt/mem20/.venv/bin/python -m mem20betaz --version
PYTHONPATH=/opt/mem20 /opt/mem20/.venv/bin/python -m mem20betaz status
PYTHONPATH=/opt/mem20 /opt/mem20/.venv/bin/python -m mem20betaz doctor
PYTHONPATH=/opt/mem20 /opt/mem20/.venv/bin/python -m mem20betaz probe all
PYTHONPATH=/opt/mem20 /opt/mem20/.venv/bin/python -m mem20betaz probe shop
PYTHONPATH=/opt/mem20 /opt/mem20/.venv/bin/python -m mem20betaz probe shop_webhook_synthetic_grant
PYTHONPATH=/opt/mem20 /opt/mem20/.venv/bin/python -m mem20betaz report
PYTHONPATH=/opt/mem20 /opt/mem20/.venv/bin/python -m mem20betaz serve --port 8838
```

Base URLs can be overridden for verification against test ports, e.g.
`--shop-base http://127.0.0.1:18991`. The accounts surface follows the
shop base. The webhook secret comes from `STRIPE_WEBHOOK_SECRET` — the
same variable the shop reads; when it is absent, the synthetic-event
probes are skipped with a reason instead of being signed with a guess.

## Peers (6)

`mem20shopz` (catalog), `mem20accountz` (entitlements),
`mem20controlz` (dreams manifest), `docs/product` (generated pages),
`mem20sitemapz` (skip policy), `toolchest` (inventory).

## State

SQLite WAL `findings` + `runs` (`~/.mem20/mem20betaz/state.sqlite3`
or `--store` / `MEM20_BETAZ_STORE`).

## MCP tools

`betaz_status`, `betaz_doctor`, `betaz_probe`, `betaz_report` — see
`mcp/tools/mem20betaz_tools.py`. The probe tool runs live probes through
the same domain code as the CLI.
