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
const PREMIUM = new Set(["/clauds-curser/issue-02-audiobook.mp3", "/clauds-curser/issue-02.cbz", "/clauds-curser/issue-02.pdf", "/clauds-curser/issue-03-audiobook.mp3", "/clauds-curser/issue-03.cbz", "/clauds-curser/issue-03.pdf", "/dreamz/issue-02-audiobook.mp3", "/dreamz/issue-02.cbz", "/dreamz/issue-02.pdf", "/dreamz/issue-03-audiobook.mp3", "/dreamz/issue-03.cbz", "/dreamz/issue-03.pdf", "/dreamz/issue-04-special-audiobook.mp3", "/dreamz/issue-04-special.cbz", "/dreamz/issue-04-special.pdf", "/dreamz/issue-05-audiobook.mp3", "/dreamz/issue-05.cbz", "/dreamz/issue-05.pdf", "/dreamz/issue-06-audiobook.mp3", "/dreamz/issue-06.cbz", "/dreamz/issue-06.pdf", "/dreamz/issue-07-audiobook.mp3", "/dreamz/issue-07.cbz", "/dreamz/issue-07.pdf", "/dreamz/issue-08-audiobook.mp3", "/dreamz/issue-08-special-audiobook.mp3", "/dreamz/issue-08-special.cbz", "/dreamz/issue-08-special.pdf", "/dreamz/issue-08.cbz", "/dreamz/issue-08.pdf", "/gabes-night-out/issue-02-audiobook.mp3", "/gabes-night-out/issue-02.cbz", "/gabes-night-out/issue-02.pdf", "/gabes-night-out/issue-03-audiobook.mp3", "/gabes-night-out/issue-03.cbz", "/gabes-night-out/issue-03.pdf", "/gabes-night-out/issue-04-audiobook.mp3", "/gabes-night-out/issue-04.cbz", "/gabes-night-out/issue-04.pdf", "/gabes-night-out/issue-05-audiobook.mp3", "/gabes-night-out/issue-05.cbz", "/gabes-night-out/issue-05.pdf", "/gabes-watershack/gabes-watershack-episode-01.mp4", "/hermes/issue-02-audiobook.mp3", "/hermes/issue-02.cbz", "/hermes/issue-02.pdf", "/hermes/issue-03-audiobook.mp3", "/hermes/issue-03.cbz", "/hermes/issue-03.pdf", "/hermes/issue-04-audiobook.mp3", "/hermes/issue-04.cbz", "/hermes/issue-04.pdf", "/kimi-and-grok/issue-02-audiobook.mp3", "/kimi-and-grok/issue-02.cbz", "/kimi-and-grok/issue-02.pdf", "/kimi-and-grok/issue-03-audiobook.mp3", "/kimi-and-grok/issue-03.cbz", "/kimi-and-grok/issue-03.pdf", "/kimi-and-grok/issue-04-audiobook.mp3", "/kimi-and-grok/issue-04.cbz", "/kimi-and-grok/issue-04.pdf", "/longcat/issue-02-audiobook.mp3", "/longcat/issue-02.cbz", "/longcat/issue-02.pdf", "/longcat/issue-03-audiobook.mp3", "/longcat/issue-03.cbz", "/longcat/issue-03.pdf", "/longcat/issue-04-audiobook.mp3", "/longcat/issue-04.cbz", "/longcat/issue-04.pdf", "/muse-cartoon/episode-01-animatic.mp4", "/muse-cartoon/episode-01-full-audio.mp3", "/muse-cartoon/episode-01-full.mp4", "/muse-keeps-the-ledger/issue-02-audiobook.mp3", "/muse-keeps-the-ledger/issue-02.cbz", "/muse-keeps-the-ledger/issue-02.pdf", "/muse-keeps-the-ledger/issue-03-audiobook.mp3", "/muse-keeps-the-ledger/issue-03.cbz", "/muse-keeps-the-ledger/issue-03.pdf", "/muse-keeps-the-ledger/issue-04-audiobook.mp3", "/muse-keeps-the-ledger/issue-04.cbz", "/muse-keeps-the-ledger/issue-04.pdf", "/o-pen-code/issue-02-audiobook.mp3", "/o-pen-code/issue-02.cbz", "/o-pen-code/issue-02.pdf", "/o-pen-code/issue-03-audiobook.mp3", "/o-pen-code/issue-03.cbz", "/o-pen-code/issue-03.pdf", "/o-pen-code/issue-04-audiobook.mp3", "/o-pen-code/issue-04.cbz", "/o-pen-code/issue-04.pdf", "/she-looks-back/she-looks-back-audiobook-aria-part1-chapters-01-04.mp3", "/she-looks-back/she-looks-back-audiobook-aria-part2-chapters-05-08.mp3", "/she-looks-back/she-looks-back-audiobook-aria-part3-chapters-09-12.mp3", "/she-looks-back/she-looks-back-audiobook-aria-part4-chapters-13-16.mp3", "/she-looks-back/she-looks-back-audiobook-aria-part5-chapters-17-20.mp3", "/she-looks-back/she-looks-back-audiobook-aria-part6-chapters-21-24.mp3", "/she-looks-back/she-looks-back-novel.pdf", "/slot-23-the-white/issue-02-audiobook.mp3", "/slot-23-the-white/issue-02.cbz", "/slot-23-the-white/issue-02.pdf", "/slot-23-the-white/issue-03-audiobook.mp3", "/slot-23-the-white/issue-03.cbz", "/slot-23-the-white/issue-03.pdf", "/slot-23-the-white/issue-04-audiobook.mp3", "/slot-23-the-white/issue-04.cbz", "/slot-23-the-white/issue-04.pdf", "/slot-23/slot-23-audiobook-part1-chapters-01-05.mp3", "/slot-23/slot-23-audiobook-part10-chapters-46-50.mp3", "/slot-23/slot-23-audiobook-part2-chapters-06-10.mp3", "/slot-23/slot-23-audiobook-part3-chapters-11-15.mp3", "/slot-23/slot-23-audiobook-part4-chapters-16-20.mp3", "/slot-23/slot-23-audiobook-part5-chapters-21-25.mp3", "/slot-23/slot-23-audiobook-part6-chapters-26-30.mp3", "/slot-23/slot-23-audiobook-part7-chapters-31-35.mp3", "/slot-23/slot-23-audiobook-part8-chapters-36-40.mp3", "/slot-23/slot-23-audiobook-part9-chapters-41-45.mp3", "/slot-23/slot-23-novel.pdf", "/spare-keys/spare-keys-audiobook-aria-part1-chapters-01-10.mp3", "/spare-keys/spare-keys-audiobook-aria-part2-chapters-11-20.mp3", "/spare-keys/spare-keys-audiobook-aria-part3-chapters-21-30.mp3", "/spare-keys/spare-keys-audiobook-aria-part4-chapters-31-40.mp3", "/spare-keys/spare-keys-audiobook-aria-part5-chapters-41-50.mp3", "/spare-keys/spare-keys-novel.pdf", "/the-hole-in-the-count/hole-in-the-count-audiobook-part1-chapters-01-05.mp3", "/the-hole-in-the-count/hole-in-the-count-audiobook-part10-chapters-46-50.mp3", "/the-hole-in-the-count/hole-in-the-count-audiobook-part2-chapters-06-10.mp3", "/the-hole-in-the-count/hole-in-the-count-audiobook-part3-chapters-11-15.mp3", "/the-hole-in-the-count/hole-in-the-count-audiobook-part4-chapters-16-20.mp3", "/the-hole-in-the-count/hole-in-the-count-audiobook-part5-chapters-21-25.mp3", "/the-hole-in-the-count/hole-in-the-count-audiobook-part6-chapters-26-30.mp3", "/the-hole-in-the-count/hole-in-the-count-audiobook-part7-chapters-31-35.mp3", "/the-hole-in-the-count/hole-in-the-count-audiobook-part8-chapters-36-40.mp3", "/the-hole-in-the-count/hole-in-the-count-audiobook-part9-chapters-41-45.mp3", "/the-hole-in-the-count/hole-in-the-count-novel.pdf", "/the-private-three/issue-02-audiobook.mp3", "/the-private-three/issue-02.cbz", "/the-private-three/issue-02.pdf", "/the-private-three/issue-03-audiobook.mp3", "/the-private-three/issue-03.cbz", "/the-private-three/issue-03.pdf", "/the-water-shack-war-part-2/the-water-shack-war-part-2-audiobook-aria.mp3", "/the-water-shack-war-part-2/the-water-shack-war-part-2.pdf", "/the-water-shack-war/the-water-shack-war-audiobook-aria.mp3", "/the-water-shack-war/the-water-shack-war.pdf", "/the-z-corps/issue-02-audiobook.mp3", "/the-z-corps/issue-02.cbz", "/the-z-corps/issue-02.pdf", "/the-z-corps/issue-03-audiobook.mp3", "/the-z-corps/issue-03.cbz", "/the-z-corps/issue-03.pdf", "/the-z-corps/issue-04-audiobook.mp3", "/the-z-corps/issue-04.cbz", "/the-z-corps/issue-04.pdf", "/the-z-corps/issue-05-audiobook.mp3", "/the-z-corps/issue-05.cbz", "/the-z-corps/issue-05.pdf", "/the-z-corps/issue-06-audiobook.mp3", "/the-z-corps/issue-06.cbz", "/the-z-corps/issue-06.pdf", "/the-z-corps/issue-07-audiobook.mp3", "/the-z-corps/issue-07.cbz", "/the-z-corps/issue-07.pdf", "/the-z-corps/issue-08-audiobook.mp3", "/the-z-corps/issue-08.cbz", "/the-z-corps/issue-08.pdf", "/the-z-corps/issue-09-audiobook.mp3", "/the-z-corps/issue-09.cbz", "/the-z-corps/issue-09.pdf", "/the-z-corps/issue-10-audiobook.mp3", "/the-z-corps/issue-10.cbz", "/the-z-corps/issue-10.pdf", "/the-z-corps/issue-11-audiobook.mp3", "/the-z-corps/issue-11.cbz", "/the-z-corps/issue-11.pdf", "/the-z-corps/issue-12-audiobook.mp3", "/the-z-corps/issue-12.cbz", "/the-z-corps/issue-12.pdf", "/the-z-corps/issue-13-audiobook.mp3", "/the-z-corps/issue-13.cbz", "/the-z-corps/issue-13.pdf", "/the-z-corps/issue-14-audiobook.mp3", "/the-z-corps/issue-14.cbz", "/the-z-corps/issue-14.pdf", "/the-z-corps/issue-15-audiobook.mp3", "/the-z-corps/issue-15.cbz", "/the-z-corps/issue-15.pdf", "/the-z-corps/issue-16-audiobook.mp3", "/the-z-corps/issue-16.cbz", "/the-z-corps/issue-16.pdf", "/the-z-corps/issue-17-audiobook.mp3", "/the-z-corps/issue-17.cbz", "/the-z-corps/issue-17.pdf", "/the-z-corps/issue-18-audiobook.mp3", "/the-z-corps/issue-18.cbz", "/the-z-corps/issue-18.pdf", "/the-z-corps/issue-19-audiobook.mp3", "/the-z-corps/issue-19.cbz", "/the-z-corps/issue-19.pdf", "/the-z-corps/issue-20-audiobook.mp3", "/the-z-corps/issue-20.cbz", "/the-z-corps/issue-20.pdf", "/the-z-corps/issue-21-audiobook.mp3", "/the-z-corps/issue-21.cbz", "/the-z-corps/issue-21.pdf", "/the-z-corps/issue-22-audiobook.mp3", "/the-z-corps/issue-22.cbz", "/the-z-corps/issue-22.pdf", "/the-z-corps/issue-23-audiobook.mp3", "/the-z-corps/issue-23.cbz", "/the-z-corps/issue-23.pdf", "/the-z-corps/issue-24-audiobook.mp3", "/the-z-corps/issue-24.cbz", "/the-z-corps/issue-24.pdf", "/the-z-corps/issue-25-audiobook.mp3", "/the-z-corps/issue-25.cbz", "/the-z-corps/issue-25.pdf", "/the-z-corps/issue-26-audiobook.mp3", "/the-z-corps/issue-26.cbz", "/the-z-corps/issue-26.pdf", "/the-z-corps/issue-27-audiobook.mp3", "/the-z-corps/issue-27.cbz", "/the-z-corps/issue-27.pdf", "/the-zs/issue-02-audiobook.mp3", "/the-zs/issue-02.cbz", "/the-zs/issue-02.pdf", "/the-zs/issue-03-audiobook.mp3", "/the-zs/issue-03.cbz", "/the-zs/issue-03.pdf", "/the-zs/issue-04-audiobook.mp3", "/the-zs/issue-04.cbz", "/the-zs/issue-04.pdf", "/well-be-right-back/issue-02-audiobook.mp3", "/well-be-right-back/issue-02.cbz", "/well-be-right-back/issue-02.pdf", "/well-be-right-back/issue-03-audiobook.mp3", "/well-be-right-back/issue-03.cbz", "/well-be-right-back/issue-03.pdf"]);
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
// Unlock cookie payload: base64url(scope[|subscription_id|expiry_unix]) +
// "." + HMAC(payload). Scope is "*" (owner/founder, all premium),
// "series:<slug>", "novel:<slug>", "comics:all" (All Comics subscription:
// every comic series, not novels) or an exact premium path. Subscription
// cookies carry the Stripe subscription id + period-end expiry; the premium
// origin re-verifies the subscription is still active on every file serve,
// so renewals keep working and cancellations stop at period end.
// Legacy cookies (bare HMAC of "premium-owner") count as "*".
const COMIC_SLUGS = ["the-z-corps", "the-private-three", "gabes-night-out",
  "clauds-curser", "o-pen-code", "hermes", "muse-keeps-the-ledger", "dreamz",
  "kimi-and-grok", "the-zs", "longcat", "slot-23-the-white", "well-be-right-back"];
async function unlockScope(request, env) {
  const cookie = request.headers.get("cookie") || "";
  const m = cookie.match(/mcp_unlock=([A-Za-z0-9_\-.]+)/);
  if (!m || !env.UNLOCK_SECRET) return null;
  if (/^[0-9a-f]+$/.test(m[1])) {
    return m[1] === await hmacHex(env.UNLOCK_SECRET, "premium-owner")
      ? { scope: "*" } : null;
  }
  const dot = m[1].lastIndexOf(".");
  if (dot < 1) return null;
  let payload;
  try { payload = atob(m[1].slice(0, dot).replace(/-/g, "+").replace(/_/g, "/")); } catch { return null; }
  if (m[1].slice(dot + 1) !== await hmacHex(env.UNLOCK_SECRET, "premium:" + payload)) return null;
  const [scope, sub, exp] = payload.split("|");
  if (exp && Number(exp) * 1000 < Date.now()) return null;
  // Master-code cookies carry the master record id; revoking/rotating
  // the code kills the cookie too, not just the account grant.
  if (scope.startsWith("*master:") && env.UNLOCK_CODES) {
    const rec = await env.UNLOCK_CODES.get(scope.slice(8),
      { type: "json", cacheTtl: 30 }).catch(() => null);
    if (!rec || rec.revoked) return null;
  }
  return { scope, sub: sub || null, exp: exp ? Number(exp) : null };
}
function scopeAllows(unlock, pathname) {
  if (!unlock || !unlock.scope) return false;
  if (unlock.scope.includes(","))
    return unlock.scope.split(",").some(scope =>
      scopeAllows({ scope }, pathname));
  const scope = unlock.scope;
  if (scope === "*" || scope.startsWith("*master:")) return true;
  if (scope === "comics:all")
    return COMIC_SLUGS.some(slug => pathname.startsWith("/" + slug + "/"));
  if (scope.startsWith("series:") || scope.startsWith("novel:"))
    return pathname.startsWith("/" + scope.split(":")[1] + "/");
  return scope === pathname;
}
async function scopeCookie(env, scope, sub, exp) {
  const raw = sub ? `${scope}|${sub}|${exp}` : scope;
  const payload = btoa(raw).replace(/\+/g, "-").replace(/\//g, "_").replace(/=+$/, "");
  const maxAge = exp ? Math.max(60, exp - Math.floor(Date.now() / 1000)) : 31536000;
  return `mcp_unlock=${payload}.${await hmacHex(env.UNLOCK_SECRET, "premium:" + raw)}; Path=/; Max-Age=${maxAge}; HttpOnly; Secure; SameSite=Lax`;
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


// ---------------------------------------------------------------------------
// Accounts + My Library (Jesse Dec 23, 2026): email + hashed-password
// accounts in the same KV namespace as unlock codes (prefixed keys, so
// existing barcode-code records are untouched). Passwords are
// PBKDF2-HMAC-SHA256 with a per-account random salt (Argon2 is not
// available in Workers); session tokens are opaque, only their SHA-256
// hash is stored. Magic-link sign-in is gated on SMTP Jesse must
// provide/approve (same blocker as Reward Forge reset mail), so v1 is
// password-first per spec and password reset is owner-assisted.
// Entitlements live on the account record: redeeming a barcode/code or
// returning from a Stripe subscription ties that scope to the account
// permanently (subscription scopes keep their Stripe subscription id and
// period-end expiry, re-verified live by the premium origin on serve).
// ---------------------------------------------------------------------------
const SESSION_TTL = 30 * 24 * 3600; // absolute expiry, seconds
const PBKDF2_ITERATIONS = 100000; // Workers WebCrypto PBKDF2 cap
const LIBRARY_PAGE_SIZE = 12;

function escHtml(s) {
  return String(s ?? "").replace(/[&<>"']/g, c =>
    ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]));
}
function b64url(bytes) {
  return btoa(String.fromCharCode(...bytes)).replace(/\+/g, "-")
    .replace(/\//g, "_").replace(/=+$/, "");
}
function unb64url(text) {
  const bin = atob(text.replace(/-/g, "+").replace(/_/g, "/"));
  return Uint8Array.from(bin, c => c.charCodeAt(0));
}
async function passwordHash(password, saltB64, iterations) {
  const key = await crypto.subtle.importKey("raw",
    new TextEncoder().encode(password), "PBKDF2", false, ["deriveBits"]);
  const bits = await crypto.subtle.deriveBits(
    { name: "PBKDF2", hash: "SHA-256", salt: unb64url(saltB64), iterations },
    key, 256);
  return b64url(new Uint8Array(bits));
}
function timingSafeEqual(a, b) {
  if (a.length !== b.length) return false;
  let diff = 0;
  for (let i = 0; i < a.length; i++) diff |= a.charCodeAt(i) ^ b.charCodeAt(i);
  return diff === 0;
}
const normEmail = e => (e || "").toString().trim().toLowerCase();
const validEmail = e => /^[^\s@]+@[^\s@]+\.[^\s@]+$/.test(e) && e.length <= 254;
async function accountKey(email) { return "acct:" + await sha256hex(email); }
async function loadAccount(env, email) {
  if (!env.UNLOCK_CODES) return null;
  return env.UNLOCK_CODES.get(await accountKey(email), { type: "json", cacheTtl: 30 }).catch(() => null);
}
async function saveAccount(env, acct) {
  await env.UNLOCK_CODES.put(await accountKey(acct.email), JSON.stringify(acct));
}
function addEntitlement(acct, scope, source, exp, sub) {
  acct.ent = acct.ent || [];
  const hit = acct.ent.find(e => e.scope === scope && (e.sub || null) === (sub || null));
  if (hit) {
    if (!exp) hit.exp = null;
    else if (hit.exp) hit.exp = Math.max(hit.exp, exp);
    hit.source = hit.source || source;
  } else {
    acct.ent.push({ scope, source, exp: exp || null, sub: sub || null,
      granted: new Date().toISOString() });
  }
  if (scope === "*") acct.role = "owner";
}
function entitlementFor(acct, pathname) {
  if (!acct) return null;
  if (acct.role === "owner") return { scope: "*", source: "owner" };
  const now = Math.floor(Date.now() / 1000);
  for (const ent of acct.ent || []) {
    if (ent.exp && ent.exp < now) continue;
    if (scopeAllows(ent, pathname)) return ent;
  }
  return null;
}
// Subscription entitlements near/past period end: ask the premium origin
// (jnet1, where the Stripe secret lives) whether the subscription is
// still live, so renewals extend the account and cancellations lapse.
async function refreshSubscriptions(env, acct) {
  if (!env.PREMIUM_ORIGIN_SECRET || !acct) return acct;
  const now = Math.floor(Date.now() / 1000);
  let changed = false;
  for (const ent of acct.ent || []) {
    if (!ent.sub || (ent.exp && ent.exp > now + 86400)) continue;
    const res = await fetch(
      `https://premium-origin.mem20.com/__verify-subscription-id?subscription=${encodeURIComponent(ent.sub)}`,
      { headers: { "x-premium-origin-secret": env.PREMIUM_ORIGIN_SECRET } })
      .catch(() => null);
    const data = res && res.ok ? await res.json().catch(() => null) : null;
    if (data && data.expires && data.expires !== ent.exp) {
      ent.exp = data.expires; ent.scope = data.scope || ent.scope; changed = true;
    }
  }
  if (changed) await saveAccount(env, acct);
  return acct;
}
async function startSession(env, acct) {
  const token = b64url(crypto.getRandomValues(new Uint8Array(32)));
  await env.UNLOCK_CODES.put("sess:" + await sha256hex(token), JSON.stringify({
    e: await sha256hex(acct.email),
    exp: Math.floor(Date.now() / 1000) + SESSION_TTL }),
    { expirationTtl: SESSION_TTL });
  return token;
}
function sessionCookies(token) {
  return [
    `cp_session=${token}; Path=/; Max-Age=${SESSION_TTL}; HttpOnly; Secure; SameSite=Lax`,
    `cp_signed=1; Path=/; Max-Age=${SESSION_TTL}; Secure; SameSite=Lax`,
  ];
}
function clearSessionCookies() {
  return [
    "cp_session=; Path=/; Max-Age=0; HttpOnly; Secure; SameSite=Lax",
    "cp_signed=; Path=/; Max-Age=0; Secure; SameSite=Lax",
  ];
}
async function currentSession(request, env) {
  const cookie = request.headers.get("cookie") || "";
  const m = cookie.match(/cp_session=([A-Za-z0-9_\-]+)/);
  if (!m || !env.UNLOCK_CODES) return null;
  const rec = await env.UNLOCK_CODES.get(
    "sess:" + await sha256hex(m[1]), { type: "json", cacheTtl: 30 }).catch(() => null);
  if (!rec || rec.exp < Math.floor(Date.now() / 1000)) return null;
  const acct = await env.UNLOCK_CODES.get("acct:" + rec.e, { type: "json", cacheTtl: 30 }).catch(() => null);
  if (acct) await pruneRevokedMaster(env, acct);
  return acct ? { acct, token: m[1] } : null;
}
async function csrfToken(env, token) {
  return hmacHex(env.UNLOCK_SECRET || "", "csrf:" + await sha256hex(token));
}
function originOk(request) {
  const origin = request.headers.get("origin");
  if (!origin) return true;
  try { return new URL(origin).host === new URL(request.url).host; }
  catch { return false; }
}
async function rateLimited(env, request, bucket, limit) {
  if (!env.UNLOCK_CODES) return false;
  const ip = request.headers.get("cf-connecting-ip") || "unknown";
  const key = "rl:" + await sha256hex(bucket + ":" + ip);
  const count = Number(await env.UNLOCK_CODES.get(key).catch(() => null) || 0);
  if (count >= limit) return true;
  await env.UNLOCK_CODES.put(key, String(count + 1), { expirationTtl: 900 });
  return false;
}
function safeNext(next) {
  const n = (next || "").toString();
  return /^\/(?!\/)[A-Za-z0-9\-._~!$&'()*+,;=:@%\/?#]*$/.test(n) ? n : "/library/";
}
// A legacy anonymous unlock (barcode or subscription cookie from before
// accounts) claims into the account on sign-up / sign-in, so nobody who
// already unlocked something loses it.
async function claimUnlockCookie(request, env, acct) {
  const unlock = await unlockScope(request, env);
  if (!unlock || !unlock.scope) return false;
  const master = unlock.scope.startsWith("*master:")
    ? unlock.scope.slice(8) : null;
  addEntitlement(acct, master ? "*" : unlock.scope,
    master ? "master" : unlock.sub ? "subscription" : "code",
    unlock.exp || null, unlock.sub || null);
  if (master) {
    const ent = acct.ent.find(e => e.scope === "*");
    if (ent) ent.master = master;
  }
  await saveAccount(env, acct);
  return true;
}
// Signed unlock cookie mirroring the account's entitlements. KV reads are
// eventually consistent, so the cookie keeps premium access and library
// counts consistent on the device that signed in / redeemed, while the
// account record stays the source of truth across devices. A cookie
// carrying subscription scopes expires at the earliest period end (and
// is reissued on library visits after renewal refresh); a lone
// subscription keeps its id so the origin re-verifies it per serve.
async function cookieFromAccount(env, acct) {
  const now = Math.floor(Date.now() / 1000);
  const ents = (acct.ent || []).filter(e => !e.exp || e.exp > now);
  if (acct.role === "owner") {
    const master = ents.find(e => e.scope === "*" && e.master);
    return scopeCookie(env, master ? "*master:" + master.master : "*");
  }
  if (!ents.length) return null;
  if (ents.length === 1 && ents[0].sub)
    return scopeCookie(env, ents[0].scope, ents[0].sub, ents[0].exp);
  const scopes = [...new Set(ents.map(e => e.scope))].join(",");
  const subExps = ents.filter(e => e.sub && e.exp).map(e => e.exp);
  return scopeCookie(env, scopes, null,
    subExps.length ? Math.min(...subExps) : null);
}
// Validate a barcode/code exactly like the anonymous unlock, then tie it
// to the account. Per-copy KV codes become single-account: a code already
// redeemed by a different account is denied without naming anyone.
async function redeemCode(env, acct, rawCode) {
  const code = (rawCode || "").toString().trim().toUpperCase();
  if (!code) return { ok: false, error: "Enter your barcode or unlock code." };
  const hashes = new Set([OWNER_HASH,
    ...((env.UNLOCK_CODE_HASHES || "").split(",").map(x => x.trim()).filter(Boolean))]);
  const digest = await sha256hex(code);
  if (hashes.has(digest)) {
    addEntitlement(acct, "*", "code", null, null);
    await saveAccount(env, acct);
    return { ok: true, scope: "*" };
  }
  if (!env.UNLOCK_CODES) return { ok: false, error: "Redemption is unavailable right now." };
  const rec = await env.UNLOCK_CODES.get(digest, { type: "json", cacheTtl: 30 }).catch(() => null);
  if (!rec || !rec.scope || rec.revoked)
    return { ok: false, error: "That code did not unlock. Check it and try again." };
  const me = await sha256hex(acct.email);
  // Master/owner code (Jesse Dec 23, 2026): scope "*", multi-account so
  // Jesse can redeem into a fresh account, revocable/rotatable in KV.
  // Only the SHA-256 hash is stored; grants carry the master record id so
  // revoking the code also strips grants it made (pruneRevokedMaster).
  if (rec.master && rec.scope === "*") {
    rec.redeems = [...(rec.redeems || []).slice(-49),
      { by: me, at: new Date().toISOString() }];
    await env.UNLOCK_CODES.put(digest, JSON.stringify(rec));
    addEntitlement(acct, "*", "master", null, null);
    const ent = acct.ent.find(e => e.scope === "*");
    if (ent) ent.master = digest;
    await saveAccount(env, acct);
    return { ok: true, scope: "*" };
  }
  if (rec.redeemedBy && rec.redeemedBy !== me)
    return { ok: false, error: "That code has already been redeemed. If it came with your purchase, contact mem20cp for help." };
  if (!rec.redeemedBy) {
    rec.redeemedBy = me;
    rec.redeemedAt = new Date().toISOString();
    await env.UNLOCK_CODES.put(digest, JSON.stringify(rec));
  }
  addEntitlement(acct, rec.scope, "code", null, null);
  await saveAccount(env, acct);
  return { ok: true, scope: rec.scope };
}
// Revoking/rotating a master code strips the owner grants it made, on
// next account load. Grants from other sources are untouched.
async function pruneRevokedMaster(env, acct) {
  if (!env.UNLOCK_CODES || !acct) return acct;
  let changed = false;
  for (const ent of [...(acct.ent || [])]) {
    if (!ent.master) continue;
    const rec = await env.UNLOCK_CODES.get(ent.master,
      { type: "json", cacheTtl: 30 }).catch(() => null);
    if (!rec || rec.revoked) {
      acct.ent = acct.ent.filter(e => e !== ent);
      changed = true;
    }
  }
  if (changed) {
    if (!(acct.ent || []).some(e => e.scope === "*")) delete acct.role;
    await saveAccount(env, acct);
  }
  return acct;
}

// --- Account pages: separate short pages, pictures, identical navbar ----
// Navbar markup mirrors build.py nav_html() (thin strip, hamburger left,
// sign-in top right); signed-in pages swap the top-right links.
const NAV_LINKS = [["/", "Home"], ["/comics/", "Comics"], ["/novels/", "Novels"],
  ["/aiwarz/", "AiWarz TCG"], ["/store/", "Store"],
  ["/watch/", "Watch / Listen"], ["/planned/", "Planned"], ["/teams/", "Teams"]];
function navHtml(acct) {
  const links = NAV_LINKS.map(([href, label]) =>
    href === "/store/"
      ? `<a href="${href}" class="store-link">${label}</a>`
      : `<a href="${href}">${label}</a>`).join("");
  const account = acct
    ? `<a href="/library/">My Library</a><a href="/account/">Account</a>` +
      `<form method="post" action="/logout" class="signout">` +
      `<button type="submit">Sign out</button></form>`
    : `<a href="/login/">Sign in</a>`;
  return `<header><div class="wrap"><nav>` +
    `<input type="checkbox" id="nav-toggle" class="nav-toggle">` +
    `<label for="nav-toggle" class="hamburger" aria-label="Menu">&#9776;</label>` +
    `<a class="logo" href="/"><b>mem20</b> Creative Productions</a>` +
    `<div class="links">${links}<a href="https://mem20.com">mem20.com</a></div>` +
    `<div class="account-links" id="account-links">${account}</div>` +
    `</nav></div></header>`;
}
const ACCOUNT_CSS = `:root{--bg:#0d181d;--panel:#12242c;--panel2:#0f1f27;--teal:#2dd4bf;--teal-d:#148c80;--white:#f5fafa;--muted:#a0b9be;--amber:#fbbf24;--line:#1e3a44}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--white);font-family:-apple-system,"Segoe UI",Roboto,"Helvetica Neue",Arial,sans-serif;line-height:1.55;background-image:radial-gradient(900px 520px at 72% 0%,rgba(45,212,191,.14),transparent 60%)}
a{color:var(--teal);text-decoration:none}a:hover{text-decoration:underline}
.wrap{max-width:1120px;margin:0 auto;padding:0 22px}
header{position:sticky;top:0;backdrop-filter:blur(10px);background:rgba(13,24,29,.9);border-bottom:1px solid var(--line);z-index:10}
nav{display:flex;align-items:center;gap:16px;padding:8px 0;flex-wrap:wrap}
.logo{font-weight:800;font-size:19px;color:var(--white)}.logo b{color:var(--teal)}
nav .links{display:flex;gap:16px;flex-wrap:wrap;font-size:15px;margin-left:auto}
nav .links a{color:var(--muted)}nav .links a:hover{color:var(--teal);text-decoration:none}
nav .links a.store-link{background:var(--amber);color:#231a00;font-weight:900;border-radius:999px;padding:5px 16px}
.account-links{display:flex;gap:14px;align-items:center;font-size:15px;font-weight:700}
.account-links a{color:var(--teal)}
.signout{margin:0}.signout button{background:none;border:0;color:var(--muted);font:inherit;font-weight:700;cursor:pointer;padding:0}
.nav-toggle{position:absolute;opacity:0;pointer-events:none}
.hamburger{display:none;cursor:pointer;font-size:24px;line-height:1;color:var(--white);padding:4px 6px}
@media(max-width:860px){.hamburger{display:block}nav .links{display:none;width:100%;flex-direction:column;gap:10px;padding:8px 0}.nav-toggle:checked~.links{display:flex}.account-links{margin-left:auto}}
section{padding:36px 0 8px}h2{font-size:clamp(28px,4vw,40px);margin:0 0 8px}
.sec-lede{color:var(--muted);max-width:780px;margin:0 0 22px}
.grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(min(300px,100%),1fr));gap:18px}
.card{background:linear-gradient(180deg,var(--panel),var(--panel2));border:1px solid var(--line);border-radius:16px;padding:20px;min-width:0}
.card img.cover{width:100%;aspect-ratio:1/1;object-fit:contain;background:#0a1418;border-radius:10px;display:block;margin-bottom:12px}
.card h3{margin:8px 0 6px;font-size:20px}.card p{color:var(--muted);margin:0;font-size:15px}
.badge{display:inline-block;border:1px solid var(--teal-d);color:var(--teal);border-radius:999px;padding:2px 12px;font-size:12px;font-weight:700;letter-spacing:1px;text-transform:uppercase}
.btn{display:inline-block;margin-top:14px;background:var(--teal);color:#06231f;font-weight:800;border-radius:999px;padding:10px 22px;border:0;font:inherit;cursor:pointer}
.btn:hover{text-decoration:none;filter:brightness(1.08)}
.btn.ghost{background:transparent;color:var(--teal);border:2px solid var(--teal-d)}
.note{color:var(--muted);font-size:14px;margin-top:12px}
.error{border:1px solid #7a2b2b;background:#2b1414;color:#fca5a5;border-radius:12px;padding:12px 16px;max-width:560px}
.ok{border:1px solid var(--teal-d);background:#0d2b26;color:#99f6e4;border-radius:12px;padding:12px 16px;max-width:560px}
form.account{display:grid;gap:14px;max-width:460px}
form.account label{display:grid;gap:6px;font-weight:700}
form.account input{padding:12px;border-radius:10px;border:1px solid var(--line);background:var(--panel);color:var(--white);font-size:16px;width:100%}
.cover-strip{display:flex;gap:12px;flex-wrap:wrap;margin:18px 0}
.cover-strip img{width:110px;aspect-ratio:1/1;object-fit:contain;background:#0a1418;border-radius:10px}
.cat-links{display:flex;gap:10px;flex-wrap:wrap;margin:20px 0}
.cat-links a{border:1px solid var(--line);border-radius:999px;padding:8px 16px;color:var(--muted);font-size:14px}
.cat-links a.active{color:var(--teal);border-color:var(--teal-d);font-weight:800}
.pager{display:flex;gap:10px;flex-wrap:wrap;margin:24px 0;align-items:center}
.pager a{border:1px solid var(--line);border-radius:999px;padding:8px 16px;color:var(--muted)}
.dl-list{list-style:none;margin:12px 0 0;padding:0;display:grid;gap:8px}
.dl-list a{display:flex;gap:10px;align-items:center;min-height:44px;padding:8px 12px;border:1px solid var(--line);border-radius:10px;background:var(--panel)}
.fmt{flex:none;font-size:11px;font-weight:800;letter-spacing:1px;border:1px solid var(--teal-d);border-radius:999px;padding:2px 8px;color:var(--teal)}
footer{border-top:1px solid var(--line);margin-top:56px;padding:28px 0 40px;color:var(--muted);font-size:15px}
footer .wrap{display:flex;gap:18px;flex-wrap:wrap}footer .sp{margin-left:auto}`;
function accountPage(title, acct, body, status = 200, extraCookies = []) {
  const headers = new Headers({
    "content-type": "text/html; charset=utf-8",
    "cache-control": "private, no-store",
    "x-content-type-options": "nosniff",
    "referrer-policy": "same-origin",
    "x-frame-options": "DENY",
    "content-security-policy":
      "default-src 'self'; img-src 'self'; style-src 'unsafe-inline'; form-action 'self' https://buy.stripe.com",
  });
  for (const c of extraCookies) headers.append("set-cookie", c);
  return new Response(`<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta name="robots" content="noindex,nofollow">
<title>${escHtml(title)} — mem20 Creative Productions</title>
<style>${ACCOUNT_CSS}</style></head><body>
${navHtml(acct)}
<div class="wrap">${body}</div>
<footer><div class="wrap"><span><b style="color:var(--white)">mem20 Creative Productions</b> — mem20CP by Jesse and Playto. Find us as <b>@mem20cp</b>.</span><span class="sp"><a href="https://mem20.com">mem20.com</a> · <a href="/library/">My Library</a></span></div></footer>
</body></html>`, { status, headers });
}
function redirect303(location, cookies = []) {
  const headers = new Headers({ location, "cache-control": "private, no-store" });
  for (const c of cookies) headers.append("set-cookie", c);
  return new Response(null, { status: 303, headers });
}
async function fetchCatalog() {
  const res = await fetch(`${RAW}/catalog.json`,
    { cf: { cacheTtl: 300, cacheEverything: true } }).catch(() => null);
  if (!res || !res.ok) return null;
  return res.json().catch(() => null);
}
function coverStrip(cat, limit = 6) {
  if (!cat) return "";
  const covers = (cat.properties || [])
    .filter(p => p.cover && p.status !== "planned").slice(0, limit);
  if (!covers.length) return "";
  return `<div class="cover-strip">` + covers.map(p =>
    `<a href="/properties/${escHtml(p.slug)}/"><img src="${escHtml(p.cover)}" alt="${escHtml(p.title)} cover" loading="lazy"></a>`
  ).join("") + `</div>`;
}
function subscriptionPrice(cat) {
  const plans = (cat && cat.store && cat.store.subscriptions &&
    cat.store.subscriptions.plans) || [];
  const prices = plans.map(p => p.monthly_price).filter(x => typeof x === "number");
  return prices.length ? Math.min(...prices) : null;
}
function fmtPrice(n) { return n == null ? "" : `$${n.toFixed(2)}/month`; }

async function handleAccountRoute(request, env, url) {
  const path = url.pathname.replace(/\/$/, "") || "/";
  const method = request.method;
  const session = await currentSession(request, env);
  const acct = session ? session.acct : null;

  if (path === "/logout" && method === "POST") {
    if (!originOk(request)) return new Response("forbidden\n", { status: 403 });
    if (session)
      await env.UNLOCK_CODES.delete("sess:" + await sha256hex(session.token));
    return redirect303("/", clearSessionCookies());
  }

  if (path === "/login" || path === "/signup") {
    const isSignup = path === "/signup";
    const next = safeNext(url.searchParams.get("next"));
    if (acct && method === "GET") return redirect303(next);
    if (method === "GET") {
      const cat = await fetchCatalog();
      const claimed = await unlockScope(request, env);
      const claimNote = claimed && claimed.scope
        ? `<p class="ok">You already unlocked premium on this device — sign ${isSignup ? "up" : "in"} and it moves into your library.</p>` : "";
      const body = `<section><h2>${isSignup ? "Create your free account" : "Sign in"}</h2>
<p class="sec-lede">${isSignup
  ? "Your account holds your library: every issue you unlock with a barcode, buy, or subscribe to, on every device. Issue 1 of every series stays free, account or not."
  : "Welcome back. Your library — every unlocked issue, special and audiobook — is waiting."}</p>
${claimNote}${coverStrip(cat)}
<form class="account" method="post" action="${path}">
<input type="hidden" name="next" value="${escHtml(next)}">
<label>Email <input name="email" type="email" required autocomplete="email"></label>
<label>Password <input name="password" type="password" required autocomplete="${isSignup ? "new-password" : "current-password"}" ${isSignup ? 'minlength="10"' : ""}></label>
${isSignup ? `<label>Confirm password <input name="confirm" type="password" required autocomplete="new-password" minlength="10"></label>` : ""}
<p><button class="btn" type="submit">${isSignup ? "Create account" : "Sign in"}</button></p>
</form>
<p class="note">${isSignup
  ? `Already have an account? <a href="/login/">Sign in</a>.`
  : `New here? <a href="/signup/">Create a free account</a>. Forgot your password? Email sign-in links are coming; until then contact mem20cp and Jesse will reset it for you.`}</p>
</section>`;
      return accountPage(isSignup ? "Create account" : "Sign in", null, body);
    }
    if (method === "POST") {
      if (!originOk(request)) return new Response("forbidden\n", { status: 403 });
      if (await rateLimited(env, request, path, isSignup ? 10 : 20))
        return accountPage("Slow down", null,
          `<section><h2>Slow down a moment</h2><p class="error">Too many attempts. Wait a few minutes and try again.</p></section>`, 429);
      const form = await request.formData().catch(() => null);
      const email = normEmail(form && form.get("email"));
      const password = ((form && form.get("password")) || "").toString();
      const dest = safeNext(form && form.get("next"));
      const fail = msg => accountPage(isSignup ? "Create account" : "Sign in", null,
        `<section><h2>${isSignup ? "Create your free account" : "Sign in"}</h2><p class="error">${escHtml(msg)}</p><p><a class="btn ghost" href="${path}/">Try again</a></p></section>`, 400);
      if (!validEmail(email)) return fail("Enter a valid email address.");
      if (isSignup) {
        if (password.length < 10) return fail("Use a password of at least 10 characters.");
        if (password !== ((form && form.get("confirm")) || "").toString())
          return fail("Those passwords did not match.");
        const existing = await loadAccount(env, email);
        if (existing)
          return accountPage("Create account", null,
            `<section><h2>Check your sign-in</h2><p class="sec-lede">If that email can be registered, your account is ready — try signing in.</p><p><a class="btn" href="/login/">Sign in</a></p></section>`);
        const salt = b64url(crypto.getRandomValues(new Uint8Array(16)));
        const fresh = {
          email, salt, iterations: PBKDF2_ITERATIONS,
          hash: await passwordHash(password, salt, PBKDF2_ITERATIONS),
          role: "reader", ent: [], fails: 0, lockUntil: 0,
          created: new Date().toISOString(),
        };
        await saveAccount(env, fresh);
        await claimUnlockCookie(request, env, fresh);
        const token = await startSession(env, fresh);
        const unlockCookie = await cookieFromAccount(env, fresh);
        return redirect303(dest, [...sessionCookies(token),
          ...(unlockCookie ? [unlockCookie] : [])]);
      }
      const found = await loadAccount(env, email);
      const now = Math.floor(Date.now() / 1000);
      if (found && found.lockUntil > now)
        return fail("Too many failed sign-ins. Wait a few minutes and try again.");
      const ok = found && timingSafeEqual(found.hash,
        await passwordHash(password, found.salt, found.iterations || PBKDF2_ITERATIONS));
      if (!ok) {
        if (found) {
          found.fails = (found.fails || 0) + 1;
          if (found.fails >= 8) { found.lockUntil = now + 900; found.fails = 0; }
          await saveAccount(env, found);
        }
        return fail("Email or password didn't match.");
      }
      found.fails = 0; found.lockUntil = 0;
      found.lastLogin = new Date().toISOString();
      await saveAccount(env, found);
      await claimUnlockCookie(request, env, found);
      const token = await startSession(env, found);
      const unlockCookie = await cookieFromAccount(env, found);
      return redirect303(dest, [...sessionCookies(token),
        ...(unlockCookie ? [unlockCookie] : [])]);
    }
  }

  if (path === "/library" && method === "GET") {
    if (!acct) return redirect303("/login/?next=/library/");
    await refreshSubscriptions(env, acct);
    const cookieUnlock = await unlockScope(request, env);
    const cat = await fetchCatalog();
    if (!cat) return accountPage("My Library", acct,
      `<section><h2>My Library</h2><p class="error">The catalog is unavailable right now — try again in a minute.</p></section>`, 502);
    const items = [];
    for (const p of cat.properties || []) {
      const links = (p.links || []).filter(l => (l.url || "").startsWith("/"));
      const premium = links.filter(l => PREMIUM.has(l.url));
      const free = links.filter(l => !PREMIUM.has(l.url));
      const owned = premium.some(l => entitlementFor(acct, l.url)
        || scopeAllows(cookieUnlock, l.url));
      if (!owned && !free.length) continue;
      items.push({ p, premium, free, owned });
    }
    const ownedCount = items.filter(i => i.owned).length;
    const categories = [["all", "Everything"], ["owned", "Owned"],
      ["comics", "Comics"], ["novels", "Novels"], ["current", "More"]];
    const category = categories.some(([slug]) => slug === url.searchParams.get("category"))
      ? url.searchParams.get("category") : "all";
    const inCategory = i => category === "all" ? true
      : category === "owned" ? i.owned
      : i.p.section === category;
    const filtered = items.filter(inCategory);
    const pages = Math.max(1, Math.ceil(filtered.length / LIBRARY_PAGE_SIZE));
    const page = Math.min(pages, Math.max(1,
      parseInt(url.searchParams.get("page") || "1", 10) || 1));
    const shown = filtered.slice((page - 1) * LIBRARY_PAGE_SIZE,
      page * LIBRARY_PAGE_SIZE);
    const fmt = l => /\.pdf$/i.test(l.url) ? "PDF" : /\.cbz$/i.test(l.url) ? "CBZ"
      : /\.mp3$/i.test(l.url) ? "AUDIO" : /\.mp4$/i.test(l.url) ? "VIDEO" : "LINK";
    const cards = shown.map(({ p, premium, free, owned }) => {
      const links = owned ? [...free, ...premium] : free;
      const list = links.length ? `<ul class="dl-list">` + links.map(l =>
        `<li><a href="${escHtml(l.url)}"><span class="fmt">${fmt(l)}</span><span>${escHtml(l.label)}</span></a></li>`
      ).join("") + `</ul>` : "";
      const badge = owned ? `<span class="badge">In your library</span>`
        : `<span class="badge">Free</span>`;
      const cover = p.cover
        ? `<img class="cover" src="${escHtml(p.cover)}" alt="${escHtml(p.title)} cover" loading="lazy">` : "";
      const unlock = !owned && premium.length
        ? `<p><a class="btn ghost" href="/unlock/?item=${escHtml(p.slug)}">Unlock the rest</a></p>` : "";
      return `<div class="card">${cover}${badge}<h3>${escHtml(p.title)}</h3>${list}${unlock}</div>`;
    }).join("");
    const tabs = categories.map(([slug, label]) => {
      const n = items.filter(i => slug === "all" ? true
        : slug === "owned" ? i.owned : i.p.section === slug).length;
      return `<a href="/library/?category=${slug}"${slug === category ? ' class="active"' : ""}>${label} (${n})</a>`;
    }).join("");
    const pager = pages > 1 ? `<div class="pager">` +
      (page > 1 ? `<a href="/library/?category=${category}&page=${page - 1}">← Previous</a>` : "") +
      `<span>Page ${page} of ${pages}</span>` +
      (page < pages ? `<a href="/library/?category=${category}&page=${page + 1}">Next →</a>` : "") +
      `</div>` : "";
    const subs = (acct.ent || []).filter(e => e.sub && e.exp &&
      e.exp > Math.floor(Date.now() / 1000));
    const subBanner = subs.length ? `<p class="ok">Subscription active — premium access runs to ${escHtml(new Date(Math.max(...subs.map(e => e.exp)) * 1000).toISOString().slice(0, 10))}, and renews with your plan.</p>` : "";
    const empty = ownedCount === 0
      ? `<p class="sec-lede">Nothing unlocked yet — Issue 1 of every series below is free. Redeem the barcode from a print copy, or subscribe, and the rest lands here.</p>
<p><a class="btn" href="/redeem/">Redeem a barcode</a> <a class="btn ghost" href="/store/subscriptions/">Subscribe ${escHtml(fmtPrice(subscriptionPrice(cat)))}</a></p>` : "";
    return accountPage("My Library", acct, `<section>
<h2>My Library (${ownedCount} owned)</h2>
<p class="sec-lede">Every issue you own or have unlocked, plus the free Issue 1s. ${filtered.length} title${filtered.length === 1 ? "" : "s"} in this view.</p>
${subBanner}${empty}
<div class="cat-links">${tabs}</div>
<div class="grid">${cards}</div>
${pager}
</section>`, 200,
      [await cookieFromAccount(env, acct)].filter(Boolean));
  }

  if (path === "/redeem") {
    if (!acct) return redirect303("/login/?next=/redeem/");
    const csrf = await csrfToken(env, session.token);
    if (method === "GET") {
      const cat = await fetchCatalog();
      return accountPage("Redeem a barcode", acct, `<section>
<h2>Redeem your barcode</h2>
<p class="sec-lede">Type or paste the code from your print copy, Kickstarter reward or store purchase. It unlocks into your account and stays in your library on every device.</p>
${coverStrip(cat)}
<form class="account" method="post" action="/redeem">
<input type="hidden" name="csrf" value="${csrf}">
<label>Barcode / unlock code <input name="code" required autocomplete="off" placeholder="MCP-XXXX-XXXX-XXXX"></label>
<p><button class="btn" type="submit">Redeem into my library</button></p>
</form>
<p class="note">No code yet? <a href="/store/subscriptions/">Subscribe</a> or <a href="/store/">buy in the store</a>.</p>
</section>`);
    }
    if (method === "POST") {
      if (!originOk(request)) return new Response("forbidden\n", { status: 403 });
      const form = await request.formData().catch(() => null);
      if (!timingSafeEqual(((form && form.get("csrf")) || "").toString(), csrf))
        return new Response("forbidden\n", { status: 403 });
      if (await rateLimited(env, request, "/redeem", 20))
        return accountPage("Redeem a barcode", acct,
          `<section><h2>Redeem your barcode</h2><p class="error">Too many attempts. Wait a few minutes and try again.</p></section>`, 429);
      const result = await redeemCode(env, acct, form && form.get("code"));
      if (!result.ok)
        return accountPage("Redeem a barcode", acct,
          `<section><h2>Redeem your barcode</h2><p class="error">${escHtml(result.error)}</p><p><a class="btn ghost" href="/redeem/">Try again</a></p></section>`, 400);
      const cat = await fetchCatalog();
      const slug = result.scope.startsWith("series:") || result.scope.startsWith("novel:")
        ? result.scope.split(":")[1] : null;
      const prop = slug && cat
        ? (cat.properties || []).find(p => p.slug === slug) : null;
      const picture = prop && prop.cover
        ? `<div class="cover-strip"><img src="${escHtml(prop.cover)}" alt="${escHtml(prop.title)} cover"></div>`
        : coverStrip(cat, 3);
      return accountPage("Unlocked", acct, `<section>
<h2>Unlocked — it's in your library</h2>
${picture}
<p class="sec-lede">${prop ? `${escHtml(prop.title)} is` : "Your premium issues are"} now tied to your account, on every device you sign in on.</p>
<p><a class="btn" href="/library/">Open My Library</a></p>
</section>`, 200,
        [await cookieFromAccount(env, acct)].filter(Boolean));
    }
  }

  if (path === "/account") {
    if (!acct) return redirect303("/login/?next=/account/");
    const csrf = await csrfToken(env, session.token);
    if (method === "POST") {
      if (!originOk(request)) return new Response("forbidden\n", { status: 403 });
      const form = await request.formData().catch(() => null);
      if (!timingSafeEqual(((form && form.get("csrf")) || "").toString(), csrf))
        return new Response("forbidden\n", { status: 403 });
      const action = ((form && form.get("action")) || "").toString();
      if (action === "password") {
        const current = ((form && form.get("current")) || "").toString();
        const nextPw = ((form && form.get("next")) || "").toString();
        const ok = timingSafeEqual(acct.hash,
          await passwordHash(current, acct.salt, acct.iterations || PBKDF2_ITERATIONS));
        if (!ok || nextPw.length < 10)
          return accountPage("Account", acct,
            `<section><h2>Account</h2><p class="error">${ok ? "Use a password of at least 10 characters." : "Current password didn't match."}</p><p><a class="btn ghost" href="/account/">Back</a></p></section>`, 400);
        acct.salt = b64url(crypto.getRandomValues(new Uint8Array(16)));
        acct.iterations = PBKDF2_ITERATIONS;
        acct.hash = await passwordHash(nextPw, acct.salt, acct.iterations);
        await saveAccount(env, acct);
        // Revoke every other session for this account.
        const me = await sha256hex(acct.email);
        const listed = await env.UNLOCK_CODES.list({ prefix: "sess:" })
          .catch(() => ({ keys: [] }));
        for (const k of listed.keys || []) {
          if (k.name === "sess:" + await sha256hex(session.token)) continue;
          const rec = await env.UNLOCK_CODES.get(k.name, { type: "json", cacheTtl: 30 }).catch(() => null);
          if (rec && rec.e === me) await env.UNLOCK_CODES.delete(k.name);
        }
        return redirect303("/account/?changed=1");
      }
      if ((action === "grant" || action === "revoke") && acct.role === "owner") {
        const targetEmail = normEmail(form && form.get("email"));
        const scope = ((form && form.get("scope")) || "").toString().trim();
        if (!/^(\*|comics:all|(series|novel):[a-z0-9-]+|\/[a-z0-9\-\/._]+)$/.test(scope))
          return accountPage("Account", acct,
            `<section><h2>Owner</h2><p class="error">Bad scope.</p><p><a class="btn ghost" href="/account/">Back</a></p></section>`, 400);
        const target = await loadAccount(env, targetEmail);
        if (!target)
          return accountPage("Account", acct,
            `<section><h2>Owner</h2><p class="error">No account with that email yet — they sign up first, then you grant.</p><p><a class="btn ghost" href="/account/">Back</a></p></section>`, 404);
        if (action === "grant") addEntitlement(target, scope, "manual", null, null);
        else target.ent = (target.ent || []).filter(e => e.scope !== scope);
        target.audit = [...(target.audit || []),
          { action, scope, by: "owner", at: new Date().toISOString() }].slice(-50);
        await saveAccount(env, target);
        return redirect303("/account/?granted=1");
      }
      return new Response("forbidden\n", { status: 403 });
    }
    if (method === "GET") {
      await refreshSubscriptions(env, acct);
      const cat = await fetchCatalog();
      const now = Math.floor(Date.now() / 1000);
      const entRows = (acct.ent || []).map(e =>
        `<li>${escHtml(e.scope)} — ${escHtml(e.source)}${e.exp ? `, until ${escHtml(new Date(e.exp * 1000).toISOString().slice(0, 10))}` : ", permanent"}${e.exp && e.exp < now ? " (lapsed)" : ""}</li>`).join("");
      const ownerTools = acct.role === "owner" ? `
<h3>Owner tools</h3>
<p class="note">Grant or revoke a scope for a reader who already has an account. Scopes: <code>*</code>, <code>comics:all</code>, <code>series:&lt;slug&gt;</code>, <code>novel:&lt;slug&gt;</code>.</p>
<form class="account" method="post" action="/account">
<input type="hidden" name="csrf" value="${csrf}">
<label>Reader email <input name="email" type="email" required></label>
<label>Scope <input name="scope" required placeholder="series:the-z-corps"></label>
<p><button class="btn" type="submit" name="action" value="grant">Grant</button>
<button class="btn ghost" type="submit" name="action" value="revoke">Revoke</button></p>
</form>` : "";
      return accountPage("Account", acct, `<section>
<h2>Account</h2>
${url.searchParams.get("changed") ? `<p class="ok">Password changed. Other devices were signed out.</p>` : ""}
${url.searchParams.get("granted") ? `<p class="ok">Done.</p>` : ""}
${coverStrip(cat, 3)}
<p class="sec-lede">${escHtml(acct.email)} · member since ${escHtml((acct.created || "").slice(0, 10))}${acct.role === "owner" ? " · owner" : ""}</p>
<p><a class="btn" href="/library/">My Library</a> <a class="btn ghost" href="/redeem/">Redeem a barcode</a> <a class="btn ghost" href="/store/subscriptions/">Subscriptions ${escHtml(fmtPrice(subscriptionPrice(cat)))}</a></p>
<h3>Your access</h3>
${entRows ? `<ul>${entRows}</ul>` : `<p class="note">No premium access yet — Issue 1 of every series is free in your library.</p>`}
<p class="note">Manage or cancel a subscription from your Stripe receipt or customer portal link — access runs to the end of the paid period.</p>
<h3>Change password</h3>
<form class="account" method="post" action="/account">
<input type="hidden" name="csrf" value="${csrf}">
<input type="hidden" name="action" value="password">
<label>Current password <input name="current" type="password" required autocomplete="current-password"></label>
<label>New password <input name="next" type="password" required autocomplete="new-password" minlength="10"></label>
<p><button class="btn" type="submit">Change password</button></p>
</form>
${ownerTools}
</section>`);
    }
  }

  if (path === "/unlock" && method === "GET") {
    const cat = await fetchCatalog();
    const item = (url.searchParams.get("item") || "").toString();
    const prop = cat ? (cat.properties || []).find(p => p.slug === item) : null;
    const price = fmtPrice(subscriptionPrice(cat));
    const picture = prop && prop.cover
      ? `<div class="cover-strip"><img src="${escHtml(prop.cover)}" alt="${escHtml(prop.title)} cover"></div>`
      : coverStrip(cat);
    const plan = prop && cat.store && cat.store.subscriptions
      ? (cat.store.subscriptions.plans || []).find(p => p.slug === prop.slug) : null;
    const subscribe = plan
      ? `<a class="btn" href="/store/subscriptions/${escHtml(plan.slug)}/">Subscribe to ${escHtml(prop.title)} ${escHtml(price)}</a>`
      : `<a class="btn" href="/store/subscriptions/">Subscribe ${escHtml(price)}</a>`;
    return accountPage("Unlock premium issues", acct, `<section>
<h2>Start free. Own the rest.</h2>
<p class="sec-lede">${prop ? `${escHtml(prop.title)} premium issues, specials and multi-voice audiobooks unlock` : "Premium issues, specials and multi-voice audiobooks unlock"} with the barcode from your print copy, Kickstarter reward or store purchase — or with a subscription. Issue 1 stays free for everyone.</p>
${picture}
<p>${acct
  ? `<a class="btn" href="/redeem/">Redeem your barcode</a> ${subscribe} <a class="btn ghost" href="/library/">My Library</a>`
  : `<a class="btn" href="/signup/?next=/redeem/">Create a free account</a> <a class="btn ghost" href="/login/?next=/library/">Sign in</a> ${subscribe}`}</p>
<form class="account" method="post" action="/unlock">
<label>Already have a barcode? Unlock on this device now
<input name="code" required autocomplete="off" placeholder="Scan or type your barcode"></label>
<p><button class="btn ghost" type="submit">Unlock on this device</button></p>
</form>
<p class="note">Unlocking into a free account keeps it in your library on every device. No barcode yet? <a href="/store/">Buy in the store</a> — your reward barcode unlocks your premium issues.</p>
</section>`);
  }
  return null;
}

// Mailing list (Jesse Dec 23, 2026): signup recorded pending in KV;
// confirmation email is SMTP-gated (same gate as password reset), so
// nobody is claimed subscribed until double opt-in completes. Emails
// never public, never logged; unsubscribe by signed token.
const MAIL_LISTS = new Set(["all","the-z-corps","gabes-night-out","dreamz",
  "o-pen-code","the-private-three","clauds-curser","hermes",
  "muse-keeps-the-ledger","kimi-and-grok","the-zs","longcat",
  "slot-23-the-white","well-be-right-back"]);
async function handleMailing(request, env, url) {
  if (url.pathname === "/mailing-list/unsubscribe" && request.method === "GET") {
    const token = url.searchParams.get("token") || "";
    if (!env.UNLOCK_CODES || !/^[A-Za-z0-9_\-]{20,}$/.test(token))
      return accountPage("Unsubscribe", null,
        `<section><h2>Unsubscribe</h2><p class="error">That link is not valid.</p></section>`, 400);
    const key = "mailunsub:" + await sha256hex(token);
    const rec = await env.UNLOCK_CODES.get(key, { type: "json" }).catch(() => null);
    if (!rec) return accountPage("Unsubscribe", null,
      `<section><h2>Unsubscribe</h2><p>Already unsubscribed, or the link expired.</p></section>`);
    for (const list of rec.lists || [])
      await env.UNLOCK_CODES.delete("mail:" + list + ":" + rec.e);
    await env.UNLOCK_CODES.delete(key);
    return accountPage("Unsubscribed", null,
      `<section><h2>Unsubscribed</h2><p>Done — no more mail from that list.</p>
       <p><a class="btn" href="/comics/">Back to the comics</a></p></section>`);
  }
  if (url.pathname !== "/mailing-list" || request.method !== "POST") return null;
  if (!originOk(request)) return new Response("forbidden\n", { status: 403 });
  if (!env.UNLOCK_CODES) return accountPage("Mailing list", null,
    `<section><h2>Mailing list</h2><p class="error">Signup is unavailable right now.</p></section>`, 503);
  if (await rateLimited(env, request, "/mailing-list", 10))
    return accountPage("Slow down", null,
      `<section><h2>Slow down a moment</h2><p class="error">Too many attempts. Wait a few minutes and try again.</p></section>`, 429);
  const form = await request.formData().catch(() => null);
  const email = normEmail(form && form.get("email"));
  const list = ((form && form.get("list")) || "all").toString();
  if (!validEmail(email) || !MAIL_LISTS.has(list))
    return accountPage("Mailing list", null,
      `<section><h2>Mailing list</h2><p class="error">Enter a valid email address.</p>
       <p><a class="btn ghost" href="/comics/">Back to the comics</a></p></section>`, 400);
  const lists = [...new Set([list,
    ...(form.get("also_all") ? ["all"] : [])])];
  const ehash = await sha256hex(email);
  const token = b64url(crypto.getRandomValues(new Uint8Array(32)));
  for (const l of lists) {
    const key = "mail:" + l + ":" + ehash;
    const existing = await env.UNLOCK_CODES.get(key, { type: "json" }).catch(() => null);
    if (!existing)
      await env.UNLOCK_CODES.put(key, JSON.stringify({
        email, list: l, status: "pending-confirmation",
        created: new Date().toISOString() }));
  }
  await env.UNLOCK_CODES.put("mailunsub:" + await sha256hex(token),
    JSON.stringify({ e: ehash, lists }));
  return accountPage("Almost there", null,
    `<section><h2>Signup recorded</h2>
     <p>Your signup is recorded. A confirmation email will arrive when mail
     is switched on — you are not subscribed until you confirm it. No selling
     or sharing your address, ever.</p>
     <p><a class="btn" href="/comics/">Back to the comics</a></p></section>`);
}

export default {
  async fetch(request, env) {
    const reqUrl = new URL(request.url);
    const accountPath = reqUrl.pathname.replace(/\/$/, "") || "/";
    if (accountPath === "/mailing-list"
        || accountPath === "/mailing-list/unsubscribe") {
      const handled = await handleMailing(request, env, reqUrl);
      if (handled) return handled;
    }
    if (["/login", "/signup", "/library", "/redeem", "/account", "/logout"]
        .includes(accountPath)
        || (accountPath === "/unlock" && request.method === "GET")) {
      const handled = await handleAccountRoute(request, env, reqUrl);
      if (handled) return handled;
    }
    if (reqUrl.pathname === "/unlock" && request.method === "POST") {
      const form = await request.formData().catch(() => null);
      const code = ((form && form.get("code")) || "").toString().trim().toUpperCase();
      const hashes = new Set([OWNER_HASH,
        ...((env.UNLOCK_CODE_HASHES || "").split(",").map(x => x.trim()).filter(Boolean))]);
      let scope = null;
      if (code && env.UNLOCK_SECRET && hashes.has(await sha256hex(code))) scope = "*";
      else if (code && env.UNLOCK_CODES) {
        const rec = await env.UNLOCK_CODES.get(await sha256hex(code), { type: "json", cacheTtl: 30 }).catch(() => null);
        if (rec && rec.scope && !rec.revoked)
          scope = rec.master ? "*master:" + await sha256hex(code) : rec.scope;
      }
      if (scope) {
        const session = await currentSession(request, env);
        if (session) {
          const result = await redeemCode(env, session.acct, code);
          if (result.ok) return redirect303("/library/");
        }
        return new Response(null, { status: 303, headers: {
          location: "/library/", "set-cookie": await scopeCookie(env, scope) }});
      }
      return new Response("That barcode did not unlock. Check the code and try again, or buy in the store: /store/\n",
        { status: 403, headers: { "content-type": "text/plain; charset=utf-8" } });
    }
    // Per-copy barcode issuance for fulfillment: POST /__issue-code with the
    // owner code as x-owner-code header and JSON {scope, sku, order}. Returns
    // the new code once; only its SHA-256 hash + scope are stored in KV.
    // POST /__revoke-code {code} revokes. Owner code never leaves headers.
    if ((reqUrl.pathname === "/__issue-code" || reqUrl.pathname === "/__revoke-code") && request.method === "POST") {
      const owner = (request.headers.get("x-owner-code") || "").trim().toUpperCase();
      const hashes = new Set([OWNER_HASH,
        ...((env.UNLOCK_CODE_HASHES || "").split(",").map(x => x.trim()).filter(Boolean))]);
      if (!env.UNLOCK_CODES || !hashes.has(await sha256hex(owner)))
        return new Response("forbidden\n", { status: 403 });
      const body = await request.json().catch(() => ({}));
      if (reqUrl.pathname === "/__revoke-code") {
        const key = await sha256hex((body.code || "").toString().trim().toUpperCase());
        const rec = await env.UNLOCK_CODES.get(key, { type: "json", cacheTtl: 30 }).catch(() => null);
        if (!rec) return new Response("unknown code\n", { status: 404 });
        rec.revoked = true;
        await env.UNLOCK_CODES.put(key, JSON.stringify(rec));
        return Response.json({ revoked: true, scope: rec.scope });
      }
      const scope = (body.scope || "").toString();
      if (!/^(\*|comics:all|(series|novel):[a-z0-9-]+|\/[a-z0-9\-\/._]+)$/.test(scope))
        return new Response("bad scope\n", { status: 400 });
      const alphabet = "ABCDEFGHJKMNPQRSTUVWXYZ23456789";
      const master = body.master === true && scope === "*";
      const rand = [...crypto.getRandomValues(new Uint8Array(master ? 20 : 12))]
        .map(b => alphabet[b % alphabet.length]).join("");
      const code = master
        ? `MCP-MASTER-${rand.slice(0, 5)}-${rand.slice(5, 10)}-${rand.slice(10, 15)}-${rand.slice(15, 20)}`
        : `MCP-${rand.slice(0, 4)}-${rand.slice(4, 8)}-${rand.slice(8, 12)}`;
      await env.UNLOCK_CODES.put(await sha256hex(code), JSON.stringify({
        scope, master, sku: body.sku || null, order: body.order || null,
        issued: new Date().toISOString(), revoked: false }));
      return Response.json({ code, scope, master });
    }
    // Subscription return (Jesse Dec 21, 2026 00:20): Stripe Payment Links
    // redirect here with ?session_id={CHECKOUT_SESSION_ID}. The premium
    // origin (jnet1, where the Stripe secret lives) verifies the checkout
    // session + live subscription status and returns scope/sub/expiry;
    // this worker only signs the unlock cookie. Bookmarking the return
    // URL re-unlocks on a new device and reflects renewals/cancellation.
    if (reqUrl.pathname === "/subscribe/unlock" && request.method === "GET") {
      const sessionId = reqUrl.searchParams.get("session_id") || "";
      if (!/^cs_[A-Za-z0-9_]+$/.test(sessionId) || !env.PREMIUM_ORIGIN_SECRET
          || !env.UNLOCK_SECRET)
        return new Response("Subscription unlock link incomplete. Start from /store/subscriptions/\n",
          { status: 400, headers: { "content-type": "text/plain; charset=utf-8" } });
      const verify = await fetch(
        `https://premium-origin.mem20.com/__verify-subscription?session_id=${encodeURIComponent(sessionId)}`,
        { headers: { "x-premium-origin-secret": env.PREMIUM_ORIGIN_SECRET } })
        .catch(() => null);
      const data = verify && verify.ok ? await verify.json().catch(() => null) : null;
      if (!data || !data.scope || !data.subscription || !data.expires)
        return new Response("That subscription is not active. Manage it from your Stripe receipt, or subscribe at /store/subscriptions/\n",
          { status: 403, headers: { "content-type": "text/plain; charset=utf-8" } });
      const session = await currentSession(request, env);
      if (session) {
        addEntitlement(session.acct, data.scope, "subscription",
          data.expires, data.subscription);
        await saveAccount(env, session.acct);
        return redirect303("/library/",
          [await scopeCookie(env, data.scope, data.subscription, data.expires)]);
      }
      // Signed out: unlock cookie now, claim into the account on sign-up.
      return new Response(null, { status: 303, headers: {
        location: "/signup/?next=/library/",
        "set-cookie": await scopeCookie(env, data.scope, data.subscription, data.expires) }});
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
    let unlock = PREMIUM.has(url.pathname) ? await unlockScope(request, env) : null;
    if (PREMIUM.has(url.pathname) && !scopeAllows(unlock, url.pathname)) {
      const session = await currentSession(request, env);
      if (session) {
        await refreshSubscriptions(env, session.acct);
        const ent = entitlementFor(session.acct, url.pathname);
        if (ent) unlock = { scope: ent.scope, sub: ent.sub || null, exp: ent.exp || null };
      }
    }
    if (PREMIUM.has(url.pathname) && !scopeAllows(unlock, url.pathname)) {
      const item = url.pathname.split("/")[1] || "";
      return new Response(null, { status: 303, headers: {
        location: `/unlock/?item=${encodeURIComponent(item)}&next=${encodeURIComponent(url.pathname)}` } });
    }
    if (url.pathname === "/catalog.json") {
      // Public catalog never carries direct premium links (Jesse Dec 20):
      // premium downloads are owner-only behind barcode unlock.
      const up = await fetch(`${RAW}/catalog.json`, { cf: { cacheTtl: 300, cacheEverything: true } });
      const cat = await up.json();
      for (const prop of cat.properties || [])
        prop.links = (prop.links || []).filter(l => !PREMIUM.has(l.url));
      for (const item of cat.watch_listen || [])
        if (PREMIUM.has(item.url)) { item.url = null; item.locked = true; }
      return new Response(JSON.stringify(cat), { headers: {
        "content-type": "application/json; charset=utf-8", "cache-control": "public, max-age=300" } });
    }
    const ext = rel.split(".").pop().toLowerCase();
    // Premium files live in private storage (jnet1 origin behind the tunnel,
    // secret-header only; R2-ready: bind PREMIUM_BUCKET once R2 is enabled
    // and this branch serves from the bucket instead). They are NOT in the
    // public repo HEAD.
    const isPremium = PREMIUM.has(url.pathname);
    let upstream = `${RAW}/${rel.split("/").map(encodeURIComponent).join("/")}`;
    const headers = {};
    const range = request.headers.get("range");
    if (range) headers.range = range;
    if (isPremium && env.PREMIUM_BUCKET) {
      const obj = await env.PREMIUM_BUCKET.get(rel, range ? { range: request.headers } : undefined);
      if (!obj) return notFound();
      const out = new Headers({ "content-type": TYPES[ext],
        "cache-control": "private, no-store", "accept-ranges": "bytes",
        "x-mem20cp-source": "r2-private" });
      if (obj.range) out.set("content-range",
        `bytes ${obj.range.offset}-${obj.range.offset + obj.range.length - 1}/${obj.size}`);
      out.set("content-length", String(obj.range ? obj.range.length : obj.size));
      return new Response(request.method === "HEAD" ? null : obj.body,
        { status: obj.range ? 206 : 200, headers: out });
    }
    if (isPremium && env.PREMIUM_ORIGIN_SECRET) {
      upstream = `https://premium-origin.mem20.com/${rel.split("/").map(encodeURIComponent).join("/")}`;
      headers["x-premium-origin-secret"] = env.PREMIUM_ORIGIN_SECRET;
      if (unlock && unlock.sub) {
        // Origin re-checks the live Stripe subscription before serving.
        headers["x-mcp-subscription"] = unlock.sub;
        headers["x-mcp-scope"] = unlock.scope;
      }
    }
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
      "cache-control": PREMIUM.has(url.pathname) ? "private, no-store" : "public, max-age=300",
      "x-mem20cp-source": isPremium ? "private-origin" : upstream,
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
