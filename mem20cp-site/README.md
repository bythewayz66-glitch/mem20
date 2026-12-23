# mem20cp-site — creative.mem20.com

Public home of mem20 Creative Productions (mem20CP), the creative division of
mem20. Approved by Jesse Dec 15, 2026: "Mem20.com can carry a link but the
world needs its own home" — built at creative.mem20.com.

## Dynamic: catalog.json is the single source of truth

The site is rendered, not hand-written. `catalog.json` holds every property,
team, and watch/listen item; `build.py` (Python stdlib only) renders
`index.html` (hero, dynamic counts, featured only), section pages
`comics/`, `novels/`, `watch/`, `planned/`, `teams/` (each with search/filter),
the store as category tiles at `store/` with one short page per category
(`store/<category>/`, from `store.categories` + each product's `category`
in the catalog — never one mile-long product page). Figurines
(`store/figurines/`, Jesse Dec 20, 2026): comic tiles, one short page per
comic, one page per figure/building (`store.figurines` +
`store.figurine_comics` in the catalog, images in `store/figurines/img/`).
213 pieces (210 figures + 3 buildings), each with 3 different poses = 639 choices;
every comic has at least 15 figures (15 x 3 = 45 variants), The z's 30 singles + core crew set.
Figures are 6-1/2 inches, buildings 14 inches; Pose A 3D printed $13.99,
Pose B hand painted $19.99, Pose C ceramic $23.99 (`store.figurine_variants`, enforced by
`--check`),
`properties/<slug>/index.html`, `teams/<slug>/index.html`, and `sitemap.xml` from it. Every count on the site — properties, comics
published, planned novels, team seats, watch/listen items — is computed from
the catalog at render time. There are no hand-maintained counts anywhere.

### Publish flow (the whole thing)

1. Edit `catalog.json` (add/flip the property, team, or watch/listen item;
 set `"updated"` in `meta` to today).
2. Drop any asset files into this folder, following the existing naming:
 `<slug>/issue-01.pdf`, `<slug>/issue-01.cbz`,
 `<slug>/issue-01-audiobook.mp3`, `<slug>/cover.jpg`, or `watch/<file>`
 for watch/listen media. Keep each file under GitHub's 100 MB limit;
 anything bigger stays a "complete — public link pending" catalog
 entry (`"url": null`) until it has a real public home.
3. Run `python3 build.py` (renders the pages), then `python3 build.py --check`
 (fails on drift or a catalog link with no file behind it).
4. Commit and push to `main`. Live in about five minutes (worker cache).

No worker redeploy, no route table to edit, no counts to update by hand.
GitHub Actions (`.github/workflows/mem20cp-site.yml`) runs the same
`--check` on every push/PR touching this folder.

Label rule: finished work without a public link is catalogued as
complete with `"url": null` and renders as "public link pending" — never
invent a link, and never label planned work as started.

## How it serves

Same pattern as kilnz.mem20.com: a Cloudflare Worker (`mem20cp-site`,
source in `worker.js` here) serves this folder from the repo's `main` branch
at creative.mem20.com. The worker is generic: directory URLs resolve to
their `index.html`, assets are served by an extension allowlist
(html/json/xml/pdf/cbz/mp3/mp4/images/srt/txt — `build.py`, `worker.js`,
and this README are not public), path traversal is rejected, unknown slugs
return 404, and `/catalog.json` plus `/sitemap.xml` are served like any
other asset. Pushing `main` updates the site (5-minute cache).

## Deploy / redeploy the worker

Only needed when `worker.js` itself changes. Via the Cloudflare API
(connector CLI `cloudflare execute`):

1. `PUT /accounts/<account>/workers/scripts/mem20cp-site` — multipart upload
 of `worker.js` with metadata `{main_module: "worker.js"}`.
2. `PUT /accounts/<account>/workers/domains` with
 `{hostname: "creative.mem20.com", zone_id: <mem20.com zone>, service: "mem20cp-site", environment: "production"}`.

### Stripe checkout (Jesse Dec 20, 2026)

Every store product and figurine pose is a Stripe product/price/payment link
on the live mem20 account. SKUs: `MCP-<CATEGORY>-<slug>` for products,
`MCP-FIG-<slug>-A|B|C` for figurine poses (A 3D $13.99, B hand painted
$19.99, C ceramic $23.99). `stripe_sync.py` builds the manifest from
`catalog.json`; the sync runs on jnet1 where the secret key lives (never in
this repo) and is idempotent by `metadata[sku]`. Only `buy_url`/`sku` land in
the public catalog; the full product/price/link ID mapping is private
(`stripe-catalog-private.json`, not committed). US shipping $8 flat,
made to order, ships in 7–14 days, success page `/store/thanks/`.

### Premium private storage + per-copy barcodes (Jesse Dec 20, 2026 22:58)

Premium files (160, `premium-manifest.json`) are NOT in public HEAD. They
live in private storage: jnet1 `/opt/mem20cp-premium/files` served by
`premium-origin/server.py` (systemd `mem20cp-premium`, localhost:8897,
secret-header only) through the Cloudflare tunnel at
premium-origin.mem20.com (403 without the worker's secret). The worker
serves premium paths from that origin only after barcode unlock; dropdowns
show Issue 1 free and the rest locked, Watch/Listen lists Issue 1s and free
marketing only, and public `catalog.json` carries no direct premium links.
R2-ready: R2 is not enabled on the Cloudflare account (dashboard enable is
Jesse's tap); once enabled, create bucket `mem20cp-premium`, copy the files,
bind it as `PREMIUM_BUCKET` and the worker serves from R2 instead.
History note: premium files remain in git history before the removal commit;
rewriting history is irreversible and is Jesse's decision.

Per-copy barcode issuance for fulfillment: `POST /__issue-code` with the
owner code in `x-owner-code` header and JSON `{scope, sku, order}` returns a
new code once; only its SHA-256 hash + scope (`*`, `series:<slug>`,
`novel:<slug>`, or exact path) is stored in KV `mem20cp-unlock-codes`.
`POST /__revoke-code {code}` revokes. Unlock cookies are scope-signed, so a
Dreamz code opens Dreamz premium only.

### Comic subscriptions (Jesse Dec 21, 2026 00:20)

Every published comic has a monthly ($4.99) and yearly ($49.99)
subscription in the store (`store/subscriptions/`, one page per series,
cover photo, both buy buttons), plus an All Comics bundle ($9.99/month,
$99.99/year). Pricing checked against the market Dec 21, 2026: Marvel
Unlimited $9.99/mo / $69/yr and DC Universe Infinite $7.99/mo / $74.99/yr
for whole libraries; indie single-series Patreons cluster at $3–$5/mo.
Plans live in `catalog.json` under `store.subscriptions.plans` (dynamic
counts/descriptions, build guards require a plan per published comic plus
the bundle, each with monthly+yearly Stripe buy buttons and a scope).

Stripe: recurring prices + Payment Links (SKUs `MCP-SUB-<SLUG>-MONTHLY|
YEARLY`, scope in product/price/link/subscription metadata). Checkout
redirects to `/subscribe/unlock?session_id={CHECKOUT_SESSION_ID}`; the
worker asks the premium origin (jnet1, where the Stripe secret lives) to
verify the session and live subscription, then sets a signed unlock
cookie scoped `series:<slug>` (or `comics:all` for the bundle — comics
only, not novels) expiring at period end. The origin re-verifies the
subscription is still active on every premium file serve, so renewals
keep access and cancellations stop at the end of the paid period.
Bookmarking the return URL re-unlocks on a new device. Issue 1 stays
free for everyone.

### Accounts + My Library (Jesse Dec 23, 2026)

Real accounts on the worker, no new service: email + PBKDF2-hashed
password in the existing `mem20cp-unlock-codes` KV (prefixed `acct:` /
`sess:` keys; barcode-code records untouched). Separate short pages —
`/login/`, `/signup/`, `/library/`, `/redeem/`, `/account/`, `/unlock/` —
rendered by `worker.js` with the identical thin navbar (hamburger left,
sign-in top right; signed-in shows My Library · Account · Sign out),
cover pictures, and dynamic counts (library totals/pagination computed
from `catalog.json` + the account's entitlements, 12 per page, category
tabs). Magic-link sign-in is gated on SMTP Jesse must provide/approve
(same blocker as Reward Forge reset mail), so v1 is password-first and
password reset is owner-assisted.

Entitlements tie to the account: redeeming a per-copy barcode/code at
`/redeem/` makes it single-account; returning from a Stripe subscription
checkout while signed in stores scope + subscription id + period end on
the account (signed-out returns set the unlock cookie and claim into the
account on sign-up, same for legacy barcode unlocks — nobody loses an
unlock). Premium files still 303 to `/unlock/?item=<slug>` without an
entitlement, Issue 1 stays free, and the premium origin re-verifies live
subscription status on every serve (`/__verify-subscription-id` refreshes
account period ends on renewal). Owner access: redeeming the owner code
into an account gives it the owner role (grant/revoke scopes on
`/account/`); no shared master password beyond the existing owner code.
Master redeem code (Jesse Dec 23, 2026): `POST /__issue-code`
`{scope:"*", master:true}` (owner-code header) mints a longer
`MCP-MASTER-…` code, hash-only in KV, multi-account redeem at
`/redeem/` granting owner/all premium; `POST /__revoke-code {code}`
revokes it and strips grants it made on next account load. Rotation =
revoke old, issue new. Code is shown once at issuance, never logged.
Tests: `node --test mem20cp-site/test_worker.mjs` (mocked KV/catalog/
origin, dummy secrets). Worker redeploy preserves bindings via
`inherit` metadata for the KV namespace and both secrets.
