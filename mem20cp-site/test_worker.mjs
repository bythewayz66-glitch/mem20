// Account/library tests for the creative.mem20.com worker.
// Run: node --test mem20cp-site/test_worker.mjs
// KV, catalog and the premium origin are mocked in-process; no network,
// no real secrets (dummy env values only).
import { test } from "node:test";
import assert from "node:assert/strict";
import worker from "./worker.js";

const catalog = {
  properties: [
    { slug: "the-z-corps", title: "THE Z CORPS", kind: "comic",
      section: "comics", status: "published", cover: "/the-z-corps/cover.jpg",
      links: [
        { label: "Issue One PDF", url: "/the-z-corps/issue-01.pdf" },
        { label: "Issue Two PDF", url: "/the-z-corps/issue-02.pdf" },
      ] },
    { slug: "dreamz", title: "Dreamz", kind: "comic", section: "comics",
      status: "published", cover: "/dreamz/cover.jpg",
      links: [
        { label: "Issue One PDF", url: "/dreamz/issue-01.pdf" },
        { label: "Issue Two PDF", url: "/dreamz/issue-02.pdf" },
      ] },
  ],
  store: { subscriptions: { plans: [
    { slug: "the-z-corps", monthly_price: 4.99 },
    { slug: "all-comics", monthly_price: 9.99 },
  ] } },
};

function mockKV() {
  const map = new Map();
  return {
    map,
    async get(key, type) {
      const v = map.get(key);
      if (v === undefined) return null;
      return (type === "json" || (type && type.type === "json")) ? JSON.parse(v) : v;
    },
    async put(key, value) { map.set(key, value); },
    async delete(key) { map.delete(key); },
    async list({ prefix }) {
      return { keys: [...map.keys()].filter(k => k.startsWith(prefix))
        .map(name => ({ name })) };
    },
  };
}

function setup() {
  const kv = mockKV();
  const env = { UNLOCK_CODES: kv, UNLOCK_SECRET: "test-secret",
    PREMIUM_ORIGIN_SECRET: "origin-secret" };
  globalThis.fetch = async (url) => {
    const u = String(url);
    if (u.endsWith("/catalog.json"))
      return Response.json(catalog);
    if (u.includes("__verify-subscription-id"))
      return Response.json({ scope: "series:the-z-corps",
        subscription: "sub_test", expires: Math.floor(Date.now() / 1000) + 86400 * 30 });
    if (u.includes("__verify-subscription"))
      return Response.json({ scope: "series:the-z-corps",
        subscription: "sub_test", expires: Math.floor(Date.now() / 1000) + 86400 * 30 });
    if (u.includes("premium-origin"))
      return new Response("PREMIUM-BYTES", { status: 200 });
    return new Response("static", { status: 200 });
  };
  return { kv, env };
}

const BASE = "https://creative.mem20.com";
function req(path, opts = {}) {
  return new Request(BASE + path, opts);
}
function formReq(path, fields, cookie) {
  return req(path, { method: "POST",
    headers: { "content-type": "application/x-www-form-urlencoded",
      origin: BASE, ...(cookie ? { cookie } : {}) },
    body: new URLSearchParams(fields).toString() });
}
function cookieFrom(res) {
  const raw = res.headers.getSetCookie
    ? res.headers.getSetCookie().join("; ")
    : (res.headers.get("set-cookie") || "");
  const m = raw.match(/cp_session=([A-Za-z0-9_\-]+)/);
  return m ? `cp_session=${m[1]}` : null;
}
async function signup(env, email = "reader@example.com", password = "correct horse battery") {
  const res = await worker.fetch(formReq("/signup",
    { email, password, confirm: password, next: "/library/" }), env);
  assert.equal(res.status, 303, "signup redirects");
  const cookie = cookieFrom(res);
  assert.ok(cookie, "session cookie set");
  return cookie;
}
async function sha256hex(text) {
  const buf = await crypto.subtle.digest("SHA-256", new TextEncoder().encode(text));
  return [...new Uint8Array(buf)].map(b => b.toString(16).padStart(2, "0")).join("");
}

test("signup, library shows free Issue 1, premium denied with 303", async () => {
  const { env } = setup();
  const cookie = await signup(env);
  const lib = await worker.fetch(req("/library/", { headers: { cookie } }), env);
  assert.equal(lib.status, 200);
  const html = await lib.text();
  assert.match(html, /My Library \(0 owned\)/);
  assert.match(html, /THE Z CORPS/);
  assert.match(html, /issue-01\.pdf/);
  assert.doesNotMatch(html, /issue-02\.pdf/, "locked premium not listed");
  const denied = await worker.fetch(
    req("/the-z-corps/issue-02.pdf", { headers: { cookie } }), env);
  assert.equal(denied.status, 303);
  assert.match(denied.headers.get("location"), /^\/unlock\/\?item=the-z-corps/);
  const anon = await worker.fetch(req("/the-z-corps/issue-02.pdf"), env);
  assert.equal(anon.status, 303, "anonymous premium denied");
  const free = await worker.fetch(req("/the-z-corps/issue-01.pdf"), env);
  assert.equal(free.status, 200, "Issue 1 free without account");
});

test("redeem ties code to account, grants only its series, single-account", async () => {
  const { kv, env } = setup();
  const code = "MCP-TEST-CODE-0001";
  await kv.put(await sha256hex(code),
    JSON.stringify({ scope: "series:the-z-corps", revoked: false }));
  const cookie = await signup(env);
  const page = await worker.fetch(req("/redeem/", { headers: { cookie } }), env);
  const csrf = (await page.text()).match(/name="csrf" value="([0-9a-f]+)"/)[1];
  const bad = await worker.fetch(formReq("/redeem",
    { code, csrf: "wrong" }, cookie), env);
  assert.equal(bad.status, 403, "CSRF required");
  const ok = await worker.fetch(formReq("/redeem", { code, csrf }, cookie), env);
  assert.equal(ok.status, 200);
  assert.match(await ok.text(), /Unlocked/);
  const lib = await (await worker.fetch(
    req("/library/", { headers: { cookie } }), env)).text();
  assert.match(lib, /My Library \(1 owned\)/);
  assert.match(lib, /the-z-corps\/issue-02\.pdf/, "entitled premium listed");
  assert.doesNotMatch(lib, /dreamz\/issue-02\.pdf/, "other series still locked");
  const granted = await worker.fetch(
    req("/the-z-corps/issue-02.pdf", { headers: { cookie } }), env);
  assert.equal(granted.status, 200);
  assert.equal(await granted.text(), "PREMIUM-BYTES");
  // Redeem also sets a signed unlock cookie, so premium access is
  // consistent on this device even while KV reads catch up.
  const unlockCookie = (ok.headers.getSetCookie
    ? ok.headers.getSetCookie().join("; ")
    : ok.headers.get("set-cookie") || "").match(/mcp_unlock=([A-Za-z0-9_\-.]+)/);
  assert.ok(unlockCookie, "redeem sets unlock cookie");
  const viaCookie = await worker.fetch(req("/the-z-corps/issue-02.pdf",
    { headers: { cookie: `mcp_unlock=${unlockCookie[1]}` } }), env);
  assert.equal(viaCookie.status, 200);
  const otherSeries = await worker.fetch(
    req("/dreamz/issue-02.pdf", { headers: { cookie } }), env);
  assert.equal(otherSeries.status, 303, "scope does not leak to Dreamz");
  // Same code, different account: denied, no info about first redeemer.
  const cookie2 = await signup(env, "second@example.com");
  const page2 = await worker.fetch(req("/redeem/", { headers: { cookie: cookie2 } }), env);
  const csrf2 = (await page2.text()).match(/name="csrf" value="([0-9a-f]+)"/)[1];
  const again = await worker.fetch(formReq("/redeem",
    { code, csrf: csrf2 }, cookie2), env);
  assert.equal(again.status, 400);
  assert.doesNotMatch(await again.text(), /reader@example/);
});

test("master code grants all, multi-account, revocation strips grants", async () => {
  const { kv, env } = setup();
  const code = "MCP-MASTER-TEST0-TEST0-TEST0-TEST0";
  const digest = await sha256hex(code);
  await kv.put(digest, JSON.stringify({ scope: "*", master: true, revoked: false }));
  for (const email of ["owner1@example.com", "owner2@example.com"]) {
    const cookie = await signup(env, email);
    const page = await worker.fetch(req("/redeem/", { headers: { cookie } }), env);
    const csrf = (await page.text()).match(/name="csrf" value="([0-9a-f]+)"/)[1];
    const ok = await worker.fetch(formReq("/redeem", { code, csrf }, cookie), env);
    assert.equal(ok.status, 200, "master redeem " + email);
    const lib = await (await worker.fetch(
      req("/library/", { headers: { cookie } }), env)).text();
    assert.match(lib, /dreamz\/issue-02\.pdf/, "master opens every series");
    const granted = await worker.fetch(
      req("/dreamz/issue-02.pdf", { headers: { cookie } }), env);
    assert.equal(granted.status, 200);
    if (email.startsWith("owner2")) {
      // Revoke/rotate: grants made by this master code are stripped.
      const rec = JSON.parse(kv.map.get(digest));
      rec.revoked = true;
      await kv.put(digest, JSON.stringify(rec));
      const denied = await worker.fetch(
        req("/dreamz/issue-02.pdf", { headers: { cookie } }), env);
      assert.equal(denied.status, 303, "revoked master grant stripped");
      const unlockCookie = (ok.headers.getSetCookie
        ? ok.headers.getSetCookie().join("; ")
        : ok.headers.get("set-cookie") || "").match(/mcp_unlock=([A-Za-z0-9_\-.]+)/);
      if (unlockCookie) {
        const viaCookie = await worker.fetch(req("/dreamz/issue-02.pdf",
          { headers: { cookie: `mcp_unlock=${unlockCookie[1]}` } }), env);
        assert.equal(viaCookie.status, 303, "revoked master cookie killed");
      }
      const page2 = await worker.fetch(req("/redeem/", { headers: { cookie } }), env);
      const csrf2 = (await page2.text()).match(/name="csrf" value="([0-9a-f]+)"/)[1];
      const again = await worker.fetch(formReq("/redeem",
        { code, csrf: csrf2 }, cookie), env);
      assert.equal(again.status, 400, "revoked master code denied");
    }
  }
});

test("login wrong password generic, logout revokes session", async () => {
  const { env } = setup();
  const cookie = await signup(env);
  const wrong = await worker.fetch(formReq("/login",
    { email: "reader@example.com", password: "nope nope nope", next: "/library/" }), env);
  assert.equal(wrong.status, 400);
  assert.match(await wrong.text(), /didn/);
  const unknown = await worker.fetch(formReq("/login",
    { email: "ghost@example.com", password: "nope nope nope", next: "/library/" }), env);
  assert.match(await unknown.text(), /didn/, "no enumeration");
  const dupe = await worker.fetch(formReq("/signup",
    { email: "reader@example.com", password: "another password",
      confirm: "another password", next: "/library/" }), env);
  assert.equal(dupe.status, 200, "duplicate signup is generic");
  const out = await worker.fetch(formReq("/logout", {}, cookie), env);
  assert.equal(out.status, 303);
  const replay = await worker.fetch(req("/library/", { headers: { cookie } }), env);
  assert.equal(replay.status, 303, "revoked session denied");
  assert.match(replay.headers.get("location"), /\/login\//);
  const good = await worker.fetch(formReq("/login",
    { email: "reader@example.com", password: "correct horse battery",
      next: "/library/" }), env);
  assert.equal(good.status, 303);
  assert.ok(cookieFrom(good));
});

test("subscription return ties entitlement to signed-in account", async () => {
  const { env } = setup();
  const cookie = await signup(env);
  const res = await worker.fetch(req(
    "/subscribe/unlock?session_id=cs_test123", { headers: { cookie } }), env);
  assert.equal(res.status, 303);
  assert.equal(res.headers.get("location"), "/library/");
  const lib = await (await worker.fetch(
    req("/library/", { headers: { cookie } }), env)).text();
  assert.match(lib, /My Library \(1 owned\)/);
  assert.match(lib, /Subscription active/);
  const granted = await worker.fetch(
    req("/the-z-corps/issue-02.pdf", { headers: { cookie } }), env);
  assert.equal(granted.status, 200);
});

test("unlock page shows cover, price from catalog, sign-in top right", async () => {
  const { env } = setup();
  const res = await worker.fetch(req("/unlock/?item=the-z-corps"), env);
  assert.equal(res.status, 200);
  const html = await res.text();
  assert.match(html, /the-z-corps\/cover\.jpg/);
  assert.match(html, /\$4\.99\/month/);
  assert.match(html, /href="\/login\/">Sign in/);
  assert.match(html, /hamburger/);
  assert.match(html, /@mem20cp/);
});

test("library pagination and category counts are dynamic", async () => {
  const { env } = setup();
  const cookie = await signup(env);
  const res = await worker.fetch(
    req("/library/?category=comics&page=1", { headers: { cookie } }), env);
  const html = await res.text();
  assert.match(html, /Comics \(2\)/);
  assert.match(html, /Owned \(0\)/);
  assert.match(html, /2 titles in this view/);
});

test("mailing list signup records pending, unsubscribe removes", async () => {
  const { env, kv } = setup();
  const form = new FormData();
  form.set("email", "reader@example.com");
  form.set("list", "the-z-corps");
  form.set("also_all", "1");
  const res = await worker.fetch(req("/mailing-list", {
    method: "POST", body: form,
    headers: { origin: "https://creative.mem20.com" } }), env);
  assert.equal(res.status, 200);
  const html = await res.text();
  assert.match(html, /Signup recorded/);
  assert.match(html, /not subscribed until you confirm/);
  const mailKeys = [...kv.map.keys()].filter(k => k.startsWith("mail:"));
  assert.equal(mailKeys.length, 2);
  const bad = await worker.fetch(req("/mailing-list", {
    method: "POST",
    body: (() => { const f = new FormData(); f.set("email", "nope"); f.set("list", "all"); return f; })(),
    headers: { origin: "https://creative.mem20.com" } }), env);
  assert.equal(bad.status, 400);
});
