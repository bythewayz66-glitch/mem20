// kilnz.mem20.com — Cloudflare Worker front door for Kilnz.
//
// Serves the landing page, the install script, and the machine-readable
// docs straight from the mem20 repo (main branch), so pushing the repo
// updates the site. No build step, no stored copies to drift.
//
// Deploy (see README.md in this directory):
//   PUT /accounts/<account>/workers/scripts/kilnz-site
//   PUT /accounts/<account>/workers/domains  {hostname: kilnz.mem20.com}

const RAW = "https://raw.githubusercontent.com/bythewayz66-glitch/mem20/main/mem20kilnz";

const ROUTES = {
  "/": [`${RAW}/site/index.html`, "text/html; charset=utf-8"],
  "/index.html": [`${RAW}/site/index.html`, "text/html; charset=utf-8"],
  "/install.sh": [`${RAW}/site/install.sh`, "text/x-shellscript; charset=utf-8"],
  "/install": [`${RAW}/site/install.sh`, "text/x-shellscript; charset=utf-8"],
  "/features.json": [`${RAW}/features.json`, "application/json"],
  "/usage.json": [`${RAW}/usage.json`, "application/json"],
  "/docs_index.json": [`${RAW}/docs_index.json`, "application/json"],
};

export default {
  async fetch(request) {
    const url = new URL(request.url);
    const route = ROUTES[url.pathname];
    if (!route) {
      return new Response(
        "kilnz.mem20.com — try /, /install.sh, /features.json, /usage.json\n",
        { status: 404, headers: { "content-type": "text/plain; charset=utf-8" } },
      );
    }
    const [upstream, contentType] = route;
    const res = await fetch(upstream, { cf: { cacheTtl: 300, cacheEverything: true } });
    if (!res.ok) {
      return new Response(`upstream fetch failed: ${res.status} ${upstream}\n`, {
        status: 502,
        headers: { "content-type": "text/plain; charset=utf-8" },
      });
    }
    return new Response(res.body, {
      status: 200,
      headers: {
        "content-type": contentType,
        "cache-control": "public, max-age=300",
        "x-kilnz-source": upstream,
      },
    });
  },
};
