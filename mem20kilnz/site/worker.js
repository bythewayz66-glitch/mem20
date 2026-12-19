// kilnz.mem20.com — Cloudflare Worker front door for Kilnz.
//
// Serves the landing page, the install script, and the machine-readable
// docs straight from the mem20 repo (main branch), so pushing the repo
// updates the site. No build step, no stored copies to drift.
//
// /status.json and /health are generated at request time from the same
// features.json this site serves, so the counts can never go stale
// against the op surface.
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

async function statusJson() {
  const res = await fetch(`${RAW}/features.json`, {
    cf: { cacheTtl: 300, cacheEverything: true },
  });
  if (!res.ok) {
    return new Response(
      JSON.stringify({ service: "kilnz", status: "degraded", upstream_status: res.status }) + "\n",
      { status: 502, headers: { "content-type": "application/json", "cache-control": "no-store" } },
    );
  }
  const d = await res.json();
  const body = {
    service: "kilnz",
    status: "ok",
    version: d.version ?? null,
    op_count: d.op_count ?? null,
    ai_only_measured_count: d.ai_only_measured_count ?? null,
    source: `${RAW}/features.json`,
    generated_at: new Date().toISOString(),
  };
  return new Response(JSON.stringify(body, null, 2) + "\n", {
    status: 200,
    headers: { "content-type": "application/json", "cache-control": "public, max-age=60" },
  });
}

export default {
  async fetch(request) {
    const url = new URL(request.url);
    if (url.pathname === "/status.json" || url.pathname === "/health") {
      return statusJson();
    }
    if (url.pathname === "/robots.txt") {
      return new Response("User-agent: *\nAllow: /\nSitemap: https://kilnz.mem20.com/sitemap.xml\n", {
        headers: { "content-type": "text/plain; charset=utf-8" },
      });
    }
    if (url.pathname === "/sitemap.xml") {
      const locs = ["/", "/features.json", "/usage.json", "/docs_index.json", "/status.json"];
      const xml =
        '<?xml version="1.0" encoding="UTF-8"?>\n<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">\n' +
        locs.map((p) => `  <url><loc>https://kilnz.mem20.com${p}</loc></url>`).join("\n") +
        "\n</urlset>\n";
      return new Response(xml, { headers: { "content-type": "application/xml; charset=utf-8" } });
    }
    const route = ROUTES[url.pathname];
    if (!route) {
      return new Response(
        "kilnz.mem20.com — try /, /install.sh, /features.json, /usage.json, /status.json\n",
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
