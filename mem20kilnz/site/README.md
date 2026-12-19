# kilnz.mem20.com

Live since Dec 14, 2026 (Jesse's go-ahead that evening). A Cloudflare
Worker (`kilnz-site`) on the custom domain `kilnz.mem20.com` serves,
straight from this repo's `main` branch:

- `/` — `site/index.html` (landing page, verified counts only)
- `/install.sh` — `site/install.sh` (honest Linux source-build
  installer; the PyPI wheel is not published yet)
- `/features.json`, `/usage.json`, `/docs_index.json` — the
  machine-readable docs from `mem20kilnz/`

Pushing `main` updates the site (5-minute edge cache). mem20.com
itself stays on GitHub Pages; the Worker only owns the `kilnz`
subdomain.

## Redeploy the Worker

Only needed when `worker.js` itself changes:

    PUT /accounts/<account_id>/workers/scripts/kilnz-site
        (multipart: metadata {main_module: "worker.js"} + worker.js)
    PUT /accounts/<account_id>/workers/domains
        {hostname: "kilnz.mem20.com", service: "kilnz-site",
         zone_id: <mem20.com zone id>, environment: "production"}

The custom-domain call creates the DNS record and certificate.

## Dynamic status (18 Dec 2026)

The landing counts are read live from `/features.json` at page load.
The Worker also generates `/status.json` (alias `/health`) at request
time from that same generated `features.json` — version, op count,
AI-only count — plus `/robots.txt` and `/sitemap.xml`. Estate-wide
live status: https://status.mem20.com (source: `mem20statusz/site/`).
