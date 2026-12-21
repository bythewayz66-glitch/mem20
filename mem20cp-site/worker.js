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


// Premium enforcement (Jesse Dec 20 2026): all issues past #1, specials and
// full novels/audiobooks require a product-barcode unlock cookie. Codes are
// validated by SHA-256 hash (env UNLOCK_CODE_HASHES, comma-separated; plus
// built-in owner hash). Cookie is HMAC-signed with env UNLOCK_SECRET.
const PREMIUM = new Set(["/clauds-curser/issue-02-audiobook.mp3", "/clauds-curser/issue-02.cbz", "/clauds-curser/issue-02.pdf", "/clauds-curser/issue-03-audiobook.mp3", "/clauds-curser/issue-03.cbz", "/clauds-curser/issue-03.pdf", "/dreamz/issue-02-audiobook.mp3", "/dreamz/issue-02.cbz", "/dreamz/issue-02.pdf", "/dreamz/issue-03-audiobook.mp3", "/dreamz/issue-03.cbz", "/dreamz/issue-03.pdf", "/dreamz/issue-04-special-audiobook.mp3", "/dreamz/issue-04-special.cbz", "/dreamz/issue-04-special.pdf", "/dreamz/issue-05-audiobook.mp3", "/dreamz/issue-05.cbz", "/dreamz/issue-05.pdf", "/dreamz/issue-06-audiobook.mp3", "/dreamz/issue-06.cbz", "/dreamz/issue-06.pdf", "/dreamz/issue-07-audiobook.mp3", "/dreamz/issue-07.cbz", "/dreamz/issue-07.pdf", "/dreamz/issue-08-audiobook.mp3", "/dreamz/issue-08-special-audiobook.mp3", "/dreamz/issue-08-special.cbz", "/dreamz/issue-08-special.pdf", "/dreamz/issue-08.cbz", "/dreamz/issue-08.pdf", "/gabes-night-out/issue-02-audiobook.mp3", "/gabes-night-out/issue-02.cbz", "/gabes-night-out/issue-02.pdf", "/gabes-night-out/issue-03-audiobook.mp3", "/gabes-night-out/issue-03.cbz", "/gabes-night-out/issue-03.pdf", "/gabes-night-out/issue-04-audiobook.mp3", "/gabes-night-out/issue-04.cbz", "/gabes-night-out/issue-04.pdf", "/gabes-night-out/issue-05-audiobook.mp3", "/gabes-night-out/issue-05.cbz", "/gabes-night-out/issue-05.pdf", "/gabes-watershack/gabes-watershack-episode-01.mp4", "/hermes/issue-02-audiobook.mp3", "/hermes/issue-02.cbz", "/hermes/issue-02.pdf", "/hermes/issue-03-audiobook.mp3", "/hermes/issue-03.cbz", "/hermes/issue-03.pdf", "/hermes/issue-04-audiobook.mp3", "/hermes/issue-04.cbz", "/hermes/issue-04.pdf", "/kimi-and-grok/issue-02-audiobook.mp3", "/kimi-and-grok/issue-02.cbz", "/kimi-and-grok/issue-02.pdf", "/kimi-and-grok/issue-03-audiobook.mp3", "/kimi-and-grok/issue-03.cbz", "/kimi-and-grok/issue-03.pdf", "/kimi-and-grok/issue-04-audiobook.mp3", "/kimi-and-grok/issue-04.cbz", "/kimi-and-grok/issue-04.pdf", "/longcat/issue-02-audiobook.mp3", "/longcat/issue-02.cbz", "/longcat/issue-02.pdf", "/longcat/issue-03-audiobook.mp3", "/longcat/issue-03.cbz", "/longcat/issue-03.pdf", "/longcat/issue-04-audiobook.mp3", "/longcat/issue-04.cbz", "/longcat/issue-04.pdf", "/muse-cartoon/episode-01-animatic.mp4", "/muse-cartoon/episode-01-full-audio.mp3", "/muse-cartoon/episode-01-full.mp4", "/muse-keeps-the-ledger/issue-02-audiobook.mp3", "/muse-keeps-the-ledger/issue-02.cbz", "/muse-keeps-the-ledger/issue-02.pdf", "/muse-keeps-the-ledger/issue-03-audiobook.mp3", "/muse-keeps-the-ledger/issue-03.cbz", "/muse-keeps-the-ledger/issue-03.pdf", "/muse-keeps-the-ledger/issue-04-audiobook.mp3", "/muse-keeps-the-ledger/issue-04.cbz", "/muse-keeps-the-ledger/issue-04.pdf", "/o-pen-code/issue-02-audiobook.mp3", "/o-pen-code/issue-02.cbz", "/o-pen-code/issue-02.pdf", "/o-pen-code/issue-03-audiobook.mp3", "/o-pen-code/issue-03.cbz", "/o-pen-code/issue-03.pdf", "/o-pen-code/issue-04-audiobook.mp3", "/o-pen-code/issue-04.cbz", "/o-pen-code/issue-04.pdf", "/she-looks-back/she-looks-back-audiobook-aria-part1-chapters-01-04.mp3", "/she-looks-back/she-looks-back-audiobook-aria-part2-chapters-05-08.mp3", "/she-looks-back/she-looks-back-audiobook-aria-part3-chapters-09-12.mp3", "/she-looks-back/she-looks-back-audiobook-aria-part4-chapters-13-16.mp3", "/she-looks-back/she-looks-back-audiobook-aria-part5-chapters-17-20.mp3", "/she-looks-back/she-looks-back-audiobook-aria-part6-chapters-21-24.mp3", "/she-looks-back/she-looks-back-novel.pdf", "/slot-23-the-white/issue-02-audiobook.mp3", "/slot-23-the-white/issue-02.cbz", "/slot-23-the-white/issue-02.pdf", "/slot-23-the-white/issue-03-audiobook.mp3", "/slot-23-the-white/issue-03.cbz", "/slot-23-the-white/issue-03.pdf", "/slot-23-the-white/issue-04-audiobook.mp3", "/slot-23-the-white/issue-04.cbz", "/slot-23-the-white/issue-04.pdf", "/slot-23/slot-23-audiobook-part1-chapters-01-05.mp3", "/slot-23/slot-23-audiobook-part10-chapters-46-50.mp3", "/slot-23/slot-23-audiobook-part2-chapters-06-10.mp3", "/slot-23/slot-23-audiobook-part3-chapters-11-15.mp3", "/slot-23/slot-23-audiobook-part4-chapters-16-20.mp3", "/slot-23/slot-23-audiobook-part5-chapters-21-25.mp3", "/slot-23/slot-23-audiobook-part6-chapters-26-30.mp3", "/slot-23/slot-23-audiobook-part7-chapters-31-35.mp3", "/slot-23/slot-23-audiobook-part8-chapters-36-40.mp3", "/slot-23/slot-23-audiobook-part9-chapters-41-45.mp3", "/slot-23/slot-23-novel.pdf", "/spare-keys/spare-keys-audiobook-aria-part1-chapters-01-10.mp3", "/spare-keys/spare-keys-audiobook-aria-part2-chapters-11-20.mp3", "/spare-keys/spare-keys-audiobook-aria-part3-chapters-21-30.mp3", "/spare-keys/spare-keys-audiobook-aria-part4-chapters-31-40.mp3", "/spare-keys/spare-keys-audiobook-aria-part5-chapters-41-50.mp3", "/spare-keys/spare-keys-novel.pdf", "/the-hole-in-the-count/hole-in-the-count-audiobook-part1-chapters-01-05.mp3", "/the-hole-in-the-count/hole-in-the-count-audiobook-part10-chapters-46-50.mp3", "/the-hole-in-the-count/hole-in-the-count-audiobook-part2-chapters-06-10.mp3", "/the-hole-in-the-count/hole-in-the-count-audiobook-part3-chapters-11-15.mp3", "/the-hole-in-the-count/hole-in-the-count-audiobook-part4-chapters-16-20.mp3", "/the-hole-in-the-count/hole-in-the-count-audiobook-part5-chapters-21-25.mp3", "/the-hole-in-the-count/hole-in-the-count-audiobook-part6-chapters-26-30.mp3", "/the-hole-in-the-count/hole-in-the-count-audiobook-part7-chapters-31-35.mp3", "/the-hole-in-the-count/hole-in-the-count-audiobook-part8-chapters-36-40.mp3", "/the-hole-in-the-count/hole-in-the-count-audiobook-part9-chapters-41-45.mp3", "/the-hole-in-the-count/hole-in-the-count-novel.pdf", "/the-private-three/issue-02-audiobook.mp3", "/the-private-three/issue-02.cbz", "/the-private-three/issue-02.pdf", "/the-private-three/issue-03-audiobook.mp3", "/the-private-three/issue-03.cbz", "/the-private-three/issue-03.pdf", "/the-water-shack-war-part-2/the-water-shack-war-part-2-audiobook-aria.mp3", "/the-water-shack-war-part-2/the-water-shack-war-part-2.pdf", "/the-water-shack-war/the-water-shack-war-audiobook-aria.mp3", "/the-water-shack-war/the-water-shack-war.pdf", "/the-z-corps/issue-02-audiobook.mp3", "/the-z-corps/issue-02.cbz", "/the-z-corps/issue-02.pdf", "/the-z-corps/issue-03-audiobook.mp3", "/the-z-corps/issue-03.cbz", "/the-z-corps/issue-03.pdf", "/the-zs/issue-02-audiobook.mp3", "/the-zs/issue-02.cbz", "/the-zs/issue-02.pdf", "/the-zs/issue-03-audiobook.mp3", "/the-zs/issue-03.cbz", "/the-zs/issue-03.pdf", "/the-zs/issue-04-audiobook.mp3", "/the-zs/issue-04.cbz", "/the-zs/issue-04.pdf"]);
const OWNER_HASH = "8266c3e48dca11e2f5e012aa52697c2b02ef09ae069c42d1823f7bcedd8dd245";
async function sha256hex(text) {
  const buf = await crypto.subtle.digest("SHA-256", new TextEncoder().encode(text));
  return [...new Uint8Array(buf)].map(b => b.toString(16).padStart(2, "0")).join("");
}
async function hmacHex(secret, text) {
  const key = await crypto.subtle.importKey("raw", new TextEncoder().encode(secret),
    { name: "HMAC", hash: "SHA-256" }, false, ["sign"]);
  const sig = await crypto.subtle.sign("HMAC", key, new TextEncoder().encode(text));
  return [...new Uint8Array(sig)].map(b => b.toString(16).padStart(2, "0")).join("");
}
// Adults-only 21+ enforcement (Jesse Dec 20 2026): /store/adults-*/ content
// is NOT served until a DOB age check sets the HMAC-signed mcp_age21 cookie.
// This is age attestation at the door; government-ID verification is required
// again at checkout/delivery through a compliant provider before any sale.
const ADULTS = /^\/store\/adults-(only|comics|cartoons)(\/|$)/;
async function ageVerified(request, env) {
  const cookie = request.headers.get("cookie") || "";
  const m = cookie.match(/mcp_age21=([0-9a-f]+)/);
  const secret = env.AGE_SECRET || env.UNLOCK_SECRET;
  if (!m || !secret) return false;
  return m[1] === await hmacHex(secret, "adults-21-verified");
}

async function unlocked(request, env) {
  const cookie = request.headers.get("cookie") || "";
  const m = cookie.match(/mcp_unlock=([0-9a-f]+)/);
  if (!m || !env.UNLOCK_SECRET) return false;
  return m[1] === await hmacHex(env.UNLOCK_SECRET, "premium-owner");
}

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
  async fetch(request, env) {
    const reqUrl = new URL(request.url);
    if (reqUrl.pathname === "/unlock" && request.method === "POST") {
      const form = await request.formData().catch(() => null);
      const code = ((form && form.get("code")) || "").toString().trim().toUpperCase();
      const hashes = new Set([OWNER_HASH,
        ...((env.UNLOCK_CODE_HASHES || "").split(",").map(x => x.trim()).filter(Boolean))]);
      if (code && env.UNLOCK_SECRET && hashes.has(await sha256hex(code))) {
        const token = await hmacHex(env.UNLOCK_SECRET, "premium-owner");
        return new Response(null, { status: 303, headers: {
          location: "/comics/",
          "set-cookie": `mcp_unlock=${token}; Path=/; Max-Age=31536000; HttpOnly; Secure; SameSite=Lax`,
        }});
      }
      return new Response("That barcode did not unlock. Check the code and try again, or buy in the store: /store/\n",
        { status: 403, headers: { "content-type": "text/plain; charset=utf-8" } });
    }
    if (reqUrl.pathname === "/age-verify" && request.method === "POST") {
      const form = await request.formData().catch(() => null);
      const dob = new Date(((form && form.get("dob")) || "").toString());
      const now = new Date();
      let age = now.getUTCFullYear() - dob.getUTCFullYear();
      if (now < new Date(Date.UTC(now.getUTCFullYear(), dob.getUTCMonth(), dob.getUTCDate()))) age--;
      const secret = env.AGE_SECRET || env.UNLOCK_SECRET;
      if (!isNaN(dob) && age >= 21 && age < 130 && secret) {
        const token = await hmacHex(secret, "adults-21-verified");
        return new Response(null, { status: 303, headers: {
          location: "/store/adults-only/",
          "set-cookie": `mcp_age21=${token}; Path=/store/; Max-Age=86400; HttpOnly; Secure; SameSite=Lax`,
        }});
      }
      return new Response("Age verification failed: you must be 21 or older. Back to the store: /store/\n",
        { status: 403, headers: { "content-type": "text/plain; charset=utf-8" } });
    }
    if (request.method !== "GET" && request.method !== "HEAD") {
      return new Response("method not allowed\n", {
        status: 405,
        headers: { "content-type": "text/plain; charset=utf-8", allow: "GET, HEAD" },
      });
    }
    const url = new URL(request.url);
    const rel = resolvePath(url.pathname);
    if (!rel) return notFound();
    if (ADULTS.test(url.pathname) && !(await ageVerified(request, env))) {
      return new Response(null, { status: 303, headers: {
        location: "/store/age-verify/", "x-robots-tag": "noindex, nofollow" } });
    }
    if (PREMIUM.has(url.pathname) && !(await unlocked(request, env))) {
      return new Response(null, { status: 303, headers: { location: "/unlock/" } });
    }
    if (url.pathname === "/catalog.json" && !(await ageVerified(request, env))) {
      const up = await fetch(`${RAW}/catalog.json`, { cf: { cacheTtl: 300, cacheEverything: true } });
      const cat = await up.json();
      if (cat.store) {
        cat.store.products = (cat.store.products || []).filter(p => !/^adults-/.test(p.category || ""));
        cat.store.categories = (cat.store.categories || []).filter(c => !/^adults-/.test(c.slug || ""));
      }
      return new Response(JSON.stringify(cat), { headers: {
        "content-type": "application/json; charset=utf-8", "cache-control": "private, no-store" } });
    }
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
      "cache-control": (PREMIUM.has(url.pathname) || ADULTS.test(url.pathname)) ? "private, no-store" : "public, max-age=300",
      ...(ADULTS.test(url.pathname) ? { "x-robots-tag": "noindex, nofollow" } : {}),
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
