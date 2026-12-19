// creative.mem20.com — Cloudflare Worker front door for mem20 Creative Productions.
//
// Serves the mem20CP site straight from the mem20 repo (main branch), so
// pushing the repo updates the site. The site is dynamic from catalog.json:
// build.py renders every page from the catalog, and this worker serves any
// allowlisted asset generically — publishing a new property, comic, or
// watch/listen item never needs a worker redeploy or a hand-edited route.
//
// Deploy (see README.md in this directory) only when this file changes:
//   PUT /accounts/<account>/workers/scripts/mem20cp-site
//   PUT /accounts/<account>/workers/domains  {hostname: creative.mem20.com}

const RAW = "https://raw.githubusercontent.com/bythewayz66-glitch/mem20/main/mem20cp-site";

// Extension allowlist: anything else (build.py, worker.js, README.md, ...)
// is not public and returns 404.
const TYPES = {
  html: "text/html; charset=utf-8",
  json: "application/json; charset=utf-8",
  xml: "application/xml; charset=utf-8",
  txt: "text/plain; charset=utf-8",
  srt: "text/plain; charset=utf-8",
  css: "text/css; charset=utf-8",
  pdf: "application/pdf",
  cbz: "application/vnd.comicbook+zip",
  mp3: "audio/mpeg",
  mp4: "video/mp4",
  jpg: "image/jpeg",
  jpeg: "image/jpeg",
  png: "image/png",
  webp: "image/webp",
  gif: "image/gif",
  svg: "image/svg+xml",
  ico: "image/x-icon",
};

function notFound() {
  return new Response("creative.mem20.com — try /\n", {
    status: 404,
    headers: { "content-type": "text/plain; charset=utf-8" },
  });
}

// Map a request path to a repo-relative file path, or null if not servable.
function resolvePath(pathname) {
  let path;
  try {
    path = decodeURIComponent(pathname);
  } catch {
    return null;
  }
  if (path.includes("\\") || path.includes("\0")) return null;
  const segments = path.split("/").filter((s) => s !== "" && s !== ".");
  if (segments.some((s) => s === "..")) return null;
  if (segments.length === 0) return "index.html";
  const last = segments[segments.length - 1];
  if (!last.includes(".")) {
    // Directory-style URL (/properties/<slug>/, /teams/<slug>/, ...):
    // serve its index.html. Unknown slugs 404 upstream, not 502.
    segments.push("index.html");
  }
  const ext = segments[segments.length - 1].split(".").pop().toLowerCase();
  if (!(ext in TYPES)) return null;
  return segments.join("/");
}

export default {
  async fetch(request) {
    if (request.method !== "GET" && request.method !== "HEAD") {
      return new Response("method not allowed\n", {
        status: 405,
        headers: { "content-type": "text/plain; charset=utf-8", allow: "GET, HEAD" },
      });
    }
    const url = new URL(request.url);
    const rel = resolvePath(url.pathname);
    if (!rel) return notFound();
    const ext = rel.split(".").pop().toLowerCase();
    const upstream = `${RAW}/${rel.split("/").map(encodeURIComponent).join("/")}`;
    const headers = {};
    const range = request.headers.get("range");
    if (range) headers.range = range;
    const res = await fetch(upstream, {
      method: request.method,
      headers,
      cf: { cacheTtl: 300, cacheEverything: true },
    });
    if (res.status === 404) return notFound();
    if (!res.ok && res.status !== 206) {
      return new Response(`upstream fetch failed: ${res.status}\n`, {
        status: 502,
        headers: { "content-type": "text/plain; charset=utf-8" },
      });
    }
    const out = new Headers({
      "content-type": TYPES[ext],
      "cache-control": "public, max-age=300",
      "x-mem20cp-source": upstream,
      "accept-ranges": "bytes",
    });
    for (const h of ["content-length", "content-range", "etag"]) {
      const v = res.headers.get(h);
      if (v) out.set(h, v);
    }
    return new Response(request.method === "HEAD" ? null : res.body, {
      status: res.status,
      headers: out,
    });
  },
};
