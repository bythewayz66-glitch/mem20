// creative.mem20.com — Cloudflare Worker front door for mem20 Creative Productions.
//
// Serves the mem20CP site straight from the mem20 repo (main branch), so
// pushing the repo updates the site. No build step, no stored copies to drift.
// Same pattern as kilnz.mem20.com (mem20kilnz/site + kilnz-site worker).
//
// Deploy (see README.md in this directory):
//   PUT /accounts/<account>/workers/scripts/mem20cp-site
//   PUT /accounts/<account>/workers/domains  {hostname: creative.mem20.com}

const RAW = "https://raw.githubusercontent.com/bythewayz66-glitch/mem20/main/mem20cp-site";

const ROUTES = {
  "/": [`${RAW}/index.html`, "text/html; charset=utf-8"],
  "/index.html": [`${RAW}/index.html`, "text/html; charset=utf-8"],
  "/the-private-three/issue-01.pdf": [`${RAW}/the-private-three/issue-01.pdf`, "application/pdf"],
  "/the-private-three/issue-01.cbz": [`${RAW}/the-private-three/issue-01.cbz`, "application/vnd.comicbook+zip"],
  "/the-private-three/issue-01-audiobook.mp3": [`${RAW}/the-private-three/issue-01-audiobook.mp3`, "audio/mpeg"],
  "/the-private-three/cover.jpg": [`${RAW}/the-private-three/cover.jpg`, "image/jpeg"],
};

export default {
  async fetch(request) {
    const url = new URL(request.url);
    const route = ROUTES[url.pathname];
    if (!route) {
      return new Response("creative.mem20.com — try /\n", {
        status: 404,
        headers: { "content-type": "text/plain; charset=utf-8" },
      });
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
        "x-mem20cp-source": upstream,
      },
    });
  },
};
