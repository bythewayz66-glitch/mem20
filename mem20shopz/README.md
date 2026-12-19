# mem20shopz

The mem20 storefront: catalog, Stripe Checkout, signature-verified webhooks, and
once-only auto-provisioning.

Sandy runs shopz/storez. Prices, publishing, spending and secrets stay with
Jesse — nothing in this package changes a price, publishes, spends, or reads a
secret value into a page or a log. The operator line the shops publish is
rendered from `mem20shopz/operator.json`, not copied into HTML.

## Run it

```sh
systemctl status mem20shopz        # 127.0.0.1:8891
systemctl restart mem20shopz
curl -s http://127.0.0.1:8891/api/health
curl -s http://127.0.0.1:8891/api/readiness
```

`python -m mem20shopz --readiness` prints readiness and **exits 1 when the shop
cannot sell**, so it can be used as a gate in a deploy.

## Configuration

Read from the environment, falling back to `/opt/mem20/secrets/.env`.

| Key | Purpose |
| --- | --- |
| `STRIPE_SECRET_KEY` | server-side only; creates Checkout Sessions |
| `STRIPE_PUBLISHABLE_KEY` | safe for the browser |
| `STRIPE_WEBHOOK_SECRET` | verifies that a webhook really came from Stripe |
| `STRIPE_MODE` | optional; may narrow the mode but never promote a test key |

**The mode follows the key prefix, not the variable.** `sk_live_` means live.
Setting `STRIPE_MODE=live` alongside a `sk_test_` key still reports `test`,
because a mis-set variable must not be able to point a real storefront at test
keys while claiming otherwise.

## Second shop (store.mem20.com)

The same code runs the second shop as a second service instance, with its own
catalog, brand, event ledger and webhook secret:

| Variable | Main shop | Second shop |
| --- | --- | --- |
| `MEM20SHOP_CATALOG_PATH` | (default `catalog.json`) | `.../mem20shopz/catalog-store.json` |
| `MEM20SHOP_EVENTS_DB` | `/opt/mem20/store/shop/events.sqlite3` | `/opt/mem20/store/store/events.sqlite3` |
| `MEM20SHOP_PUBLIC_URL` | unit default `http://127.0.0.1:8891` (the Buy button sends the page origin, so returns still land right) | `https://store.mem20.com` |
| `MEM20SHOP_BRAND` | `mem20.shop` | `mem20.store` |
| `MEM20SHOP_TITLE` | `mem20 shop` | `mem20 store` |
| `MEM20SHOP_HERO_TITLE` / `MEM20SHOP_HERO_LEDE` / `MEM20SHOP_META` | main-shop copy | store copy |
| `STRIPE_WEBHOOK_SECRET` | shop endpoint secret | store endpoint secret (`/opt/mem20/secrets/store.env`) |

The catalog file may declare its own `"groups"`; without the key the six
default groups are used. The Buy button POSTs `{sku_id, base_url}` to
`/api/checkout` — a GET answers 405, so the button must send the SKU.

`scripts/create-store-prices.py` creates the store's Stripe Products and
Prices from `store-products.json` (idempotently) and writes
`mem20shopz/catalog-store.json`. Run it on jnet1, where the Stripe secret
already lives; it writes the webhook signing secret straight to
`/opt/mem20/secrets/store.env` and never prints it.

## What fails closed, and why

These are refusals, not fallbacks:

- **No secret key** — no checkout session is created. Never a free one.
- **No webhook secret** — every event is rejected. Without it we cannot tell a
  real payment from a forged one, so trusting the body would let anyone POST a
  fake `checkout.session.completed` and provision themselves an account.
- **No Stripe Price or no amount** — the SKU is not purchasable. A price id with
  no amount could bill the wrong figure; an amount with no price id cannot be
  charged at all. Both are treated as unsellable.
- **Unparseable or unsigned body** — rejected before any handler runs.

## Webhooks

`POST /api/webhooks/stripe` takes the raw body, because the signature is
computed over the exact bytes Stripe sent — a re-serialised body will not verify.

Verification uses the Stripe SDK's `construct_event`, which is constant-time and
rejects timestamps outside a 300s tolerance, so a correctly signed but old
payload is refused as a replay. After verification the payload is parsed from
those same bytes, so there is no gap between what was checked and what is acted
on.

Three event types provision: `checkout.session.completed` (grant the
purchase), `invoice.paid` (ensure a subscription entitlement is held and
record the subscription → account mapping), and
`customer.subscription.deleted` (revoke the entitlement that subscription
bought, only when no other live subscription still pays for it). Every
other event type is acknowledged and ignored, so a new Stripe event cannot
quietly start creating accounts.

## Exactly once

Stripe redelivers, and a redelivery usually arrives after a restart. Event ids
are recorded in SQLite (`/opt/mem20/store/shop/events.sqlite3`) **before**
provisioning runs, and the primary key makes the check-and-claim atomic. A
repeat is refused. A crash mid-provision leaves the event claimed, so the retry
is refused rather than creating a second account for one payment.

## Auto-provisioning

The `accountz` handler (registered by the service at import, in `app.py`)
grants the purchased entitlement automatically from a verified webhook:
a logged-in purchase goes straight to the account named in the checkout
metadata, a guest purchase is parked as a pending grant keyed by the
Stripe customer email until an account claims it with that email, and a
subscription payment ensures the entitlement is held while a cancellation
revokes it. Grants are set semantics and event ids are claimed before the
work runs, so a redelivery cannot hand out a second copy.

The default handler is **dry-run for everything beyond the entitlement**:
it records the manual fulfilment that still remains — service build-out,
a fulfilment card, a notice to the team — and does none of it. The
payment path can therefore be exercised end to end, a real sale grants a
real entitlement, and the work no webhook does for anyone is still written
down instead of silently dropped. `provisioning.register()` adds a real
handler at deployment; a handler that raises is recorded as a failed step
and the remaining handlers still run.

`GET /api/webhooks/status` reports the registered handlers, so "is provisioning
real or dry?" is answerable without reading code.

What is automatic now, and what is still manual:

- **Automatic:** entitlement grant on a verified payment (logged-in or
  guest-via-claim), subscription ensure-on-invoice and revoke-on-cancel.
- **Still manual:** anything beyond the entitlement — building out the
  service a SKU promises, the fulfilment card, telling the team. The
  dry-run handler records that remainder on every payment.

## Catalog

`mem20shopz/catalog.json` holds the SKUs across the six groups, one-time and
subscription. Four tier SKUs (`team`, `business`, `scale`, `enterprise`) are
priced from the v3 house ladder — Team $6,000, Business $18,000, Scale
$36,000, Enterprise $80,000 per year, each with a real live-mode Stripe Price
(see `docs/pricing/PRICING_DECISION_2026-11-25.md`). The fifteen a-la-carte
SKUs are priced live too. A SKU is sellable only once both `price_id` and
`amount_cents` are filled in; until then the storefront shows "price not
set" with the reason, and checkout returns 409. Nothing is guessed.
`can_sell` also requires the webhook secret: selling without it would take
money the service cannot verify or provision from.

## Fresh rendering (no copied counts, prices or links)

Every count, price, status and link the shops publish is rendered at request
time from its source of truth (`mem20shopz/fresh.py`), re-read on every call
so a changed source is live without a restart:

- Tool/domain counts come from `docs/surface.json`, generated from the live
  MCP `tools/list` response. Catalog copy uses `{{tools}}` / `{{domains}}`
  tokens; if the pin is unavailable they render as "live-counted", never a
  remembered number. `/api/catalog` and `/api/readiness` carry the counts
  and their source.
- Bundle arithmetic uses `{{price:<sku>}}`, `{{sum:<sku>+...}}` and
  `{{saves:<bundle>:<sku>+...}}`, computed from the catalog amounts, so a
  component price change rewrites every bundle claim. The Stripe sync
  scripts render the same tokens before updating Stripe product copy.
- Documentation links are `docs_url` per SKU (`MEM20SHOP_DOCS_BASE` + id),
  rendered by the API; the pages hardcode no docs host.
- The login page's lockout/token numbers come from `GET /api/accounts/policy`,
  which reads the constants the server enforces.
- The entitlement catalog cache is keyed on the catalog files' mtime/size,
  so a regenerated catalog is picked up without a restart.

## Customer accounts

The shop is the login front door for the shared hosted mem20
(`mem20accountz`). Accounts live in the estate store
(`/opt/mem20/store/accounts/accounts.json`, scrypt hashes only, never
committed) and entitlements are one per sellable SKU, derived from the real
catalogs — 19 shop SKUs + 27 store SKUs = 46 entitlements.

The front door is a page now, not just an API: **`GET /login`** serves the
login form and, once signed in, **My products** — the account's real
entitlements from the live API, each with its real name, price, what it
unlocks (tool domains and tool count, computed from the same mapping the
MCP server enforces), a link to its `docs.mem20.com` page, and a **Use it**
path into the hosted version. The use path is the hosted mem20 MCP surface
with the account's session token as a Bearer token: the page shows the MCP
endpoint, the token (masked until revealed, copyable), and a Claude
Desktop config snippet built from the live endpoint and the real token.
Both shops configure `MEM20SHOP_MCP_PUBLIC_URL=https://mcp.mem20.com`, and
that endpoint answers MCP protocol requests; when no public address is
configured the API says so plainly instead of pointing at a URL that does
not work. The token lives in `sessionStorage`
(this tab only, gone when the tab closes); the password is never stored.
The page also has a small claim form for guest buyers, and a log out that
clears the tab's token.

- `GET /api/accounts/mcp` — `{endpoint, public_endpoint, transport, path,
  note}`. The MCP address the page shows. `endpoint` comes from
  `MEM20SHOP_MCP_URL` (default: the jnet1 Tailscale address
  `http://100.87.46.34:8082`); `public_endpoint` comes from
  `MEM20SHOP_MCP_PUBLIC_URL` and is `null` until a public address is
  configured, in which case `note` says so in plain language.
- `GET /api/accounts/entitlements` — the public entitlement catalog, each
  entry now also carrying `domains` (the tool domains it unlocks, sorted)
  and `tool_count`, computed live from `mem20accountz/mapping.py`.
- `POST /api/accounts/login` — `{username, password}` →
  `{username, token, entitlements}`. Wrong password and unknown user both
  return 401 with the same message; five wrong passwords lock the account
  for fifteen minutes (423).
- `POST /api/accounts/claim` — `{username, password, email}` → creates the
  account (or logs into it) and attaches every pending grant bought with
  that email, consuming each one exactly once. A claim with a different
  email attaches nothing; an account that already has a different email
  gets 409.
- `POST /api/checkout` — accepts an optional `Authorization: Bearer
  <token>`; a valid token records the purchase against that account, so
  the webhook grants it there directly. An invalid token is 401, not a
  silent guest purchase.

Accounts are created with the `mem20-account` CLI (`mem20-account create
--username Jammee [--email jammee@example.com]`, password via stdin or
prompt, never as an argument). The MCP tool surface is gated per user by
the same entitlements (see `mcp/hosted_auth.py`): a session token filters
`tools/list` and refuses non-entitled calls, while no token still sees the
full surface, so Teamz is untouched.

## Tests

```sh
python3 -m pytest tests -q
ruff check mem20shopz tests
```

Webhook signatures are produced by the Stripe SDK's own
`generate_signature_header`, so the tests exercise the same HMAC construction
Stripe uses rather than a hand-rolled approximation. Coverage includes: valid
signature, missing header, wrong secret, tampered body, garbage signature, stale
timestamp, missing secret, replayed event, replay surviving a restart, unrelated
event types, dry-run default, and a failing handler not stopping the rest.
Provisioning coverage includes: logged-in checkout grants to that account,
guest checkout parks a pending grant, claim attaches it exactly once, claim
with the wrong email attaches nothing, invoice-paid ensures a subscription
entitlement and records the mapping, subscription-deleted revokes only when
no live subscription remains and never touches a one-time purchase,
checkout with a valid token records the account in Stripe metadata, and
checkout with an invalid token is 401 without calling Stripe.
Account coverage includes: login returning a token and all 46 entitlements,
`/me` with a valid and an invalid token, the identical 401 for a wrong
password and an unknown user, lockout after five wrong passwords, the
entitlements endpoint listing the real catalog with each entry's domains
and tool count (enterprise unlocking every domain), the `/mcp` endpoint
naming the server and saying plainly when no public address is configured,
and the `/login` page serving the form, the My products shell, and its
script, with the catalog linking to it.

Note: `generate_signature_header` does not decode bytes the way `verify_header`
does, so tests must hand it a decoded string or it signs the repr of the bytes.
