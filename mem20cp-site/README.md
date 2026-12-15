# mem20cp-site — creative.mem20.com

Public home of mem20 Creative Productions (mem20CP), the creative division of
mem20. Approved by Jesse Dec 15, 2026: "Mem20.com can carry a link but the
world needs its own home" — built at creative.mem20.com.

## How it serves

Same pattern as kilnz.mem20.com: a Cloudflare Worker (`mem20cp-site`,
source in `worker.js` here) fetches `index.html` from this folder on the
repo's `main` branch and serves it at creative.mem20.com. Pushing `main`
updates the site (5-minute cache). No build step.

## Deploy / redeploy the worker

Via the Cloudflare API (connector CLI `cloudflare execute`):

1. `PUT /accounts/<account>/workers/scripts/mem20cp-site` — multipart upload
   of `worker.js` with metadata `{main_module: "worker.js"}`.
2. `PUT /accounts/<account>/workers/domains` with
   `{hostname: "creative.mem20.com", zone_id: <mem20.com zone>, service: "mem20cp-site", environment: "production"}`.

## Updating the Watch / Listen links

The documentary and commercials buttons in `index.html` carry ids
`documentary-link` and `commercials-link`. When the YouTube upload is public,
replace those `href="#watch"` values with the real URLs and update the button
text — one edit, push to `main`, done.
