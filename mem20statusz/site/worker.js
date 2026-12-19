// status.mem20.com + app.mem20.com — Cloudflare Worker (mem20-status).
//
// Both hostnames had no DNS record, no tunnel ingress, and no Worker
// until 18 Dec 2026, which is why they were dead. This Worker does not
// fake a service: at request time it probes the real public surfaces
// and renders what they actually return. Counts come from the live
// sources (Kilnz features.json, MCP tools/list, control /api/health),
// cached 120s at the edge so probes never hammer the origin services.
//
// app.mem20.com is an honest landing: there is no standalone mem20
// app yet, so it says so and links the surfaces that do exist, with
// the same live status summary.
//
// Deploy (see README.md in this directory):
//   PUT /accounts/<account>/workers/scripts/mem20-status
//   PUT /accounts/<account>/workers/domains  {hostname: status.mem20.com}
//   PUT /accounts/<account>/workers/domains  {hostname: app.mem20.com}

const CACHE_KEY = "https://status.mem20.com/__probe_cache_v1";
const CACHE_TTL_S = 120;

const SURFACES = [
  ["mem20.com", "https://mem20.com/"],
  ["creative.mem20.com", "https://creative.mem20.com/"],
  ["claim.mem20.com", "https://claim.mem20.com/"],
  ["kilnz.mem20.com", "https://kilnz.mem20.com/"],
  ["control.mem20.com", "https://control.mem20.com/api/health"],
  ["shop.mem20.com", "https://shop.mem20.com/"],
  ["store.mem20.com", "https://store.mem20.com/"],
  ["docs.mem20.com", "https://docs.mem20.com/"],
  ["rewardforge.mem20.com", "https://rewardforge.mem20.com/"],
  ["cueliez.mem20.com", "https://cueliez.mem20.com/"],
  ["teamz.mem20.com", "https://teamz.mem20.com/"],
];

async function timedFetch(url, init = {}, ms = 8000) {
  const ctl = new AbortController();
  const t = setTimeout(() => ctl.abort(), ms);
  const started = Date.now();
  try {
    const res = await fetch(url, { ...init, signal: ctl.signal, redirect: "follow" });
    return { res, ms: Date.now() - started };
  } finally {
    clearTimeout(t);
  }
}

async function probeSurface([name, url]) {
  try {
    const { res, ms } = await timedFetch(url, { headers: { "user-agent": "mem20-status-probe/1.0" } });
    try { await res.body?.cancel(); } catch {}
    return { name, url, http_status: res.status, ok: res.status >= 200 && res.status < 400, latency_ms: ms };
  } catch (e) {
    return { name, url, http_status: null, ok: false, error: String(e && e.name ? e.name : e) };
  }
}

async function probeKilnz() {
  try {
    const { res } = await timedFetch("https://kilnz.mem20.com/features.json");
    if (!res.ok) return { ok: false, http_status: res.status };
    const d = await res.json();
    return {
      ok: true,
      version: d.version ?? null,
      op_count: d.op_count ?? null,
      ai_only_measured_count: d.ai_only_measured_count ?? null,
      source: "https://kilnz.mem20.com/features.json",
    };
  } catch (e) {
    return { ok: false, error: String(e && e.name ? e.name : e) };
  }
}

async function probeControl() {
  try {
    const { res } = await timedFetch("https://control.mem20.com/api/health");
    if (!res.ok) return { ok: false, http_status: res.status };
    const d = await res.json();
    return { ok: d.status === "ok", service: d.service ?? null, version: d.version ?? null, uptime_s: d.uptime_s ?? null };
  } catch (e) {
    return { ok: false, error: String(e && e.name ? e.name : e) };
  }
}

// Real MCP handshake against mcp.mem20.com; the tool count is the
// length of the live tools/list result, never a hardcoded number.
async function probeMcp() {
  const headers = {
    "content-type": "application/json",
    accept: "application/json, text/event-stream",
    "user-agent": "mem20-status-probe/1.0",
  };
  const parseSse = (text) => {
    for (const line of text.split("\n")) {
      if (line.startsWith("data:")) {
        try { return JSON.parse(line.slice(5).trim()); } catch {}
      }
    }
    try { return JSON.parse(text); } catch { return null; }
  };
  let sessionId = null;
  try {
    const init = await timedFetch("https://mcp.mem20.com/", {
      method: "POST",
      headers,
      body: JSON.stringify({
        jsonrpc: "2.0", id: 1, method: "initialize",
        params: { protocolVersion: "2025-03-26", capabilities: {}, clientInfo: { name: "mem20-status", version: "1.0" } },
      }),
    });
    sessionId = init.res.headers.get("mcp-session-id");
    const initBody = parseSse(await init.res.text());
    if (!init.res.ok || !sessionId) return { ok: false, http_status: init.res.status };
    const sh = { ...headers, "mcp-session-id": sessionId };
    await timedFetch("https://mcp.mem20.com/", {
      method: "POST", headers: sh,
      body: JSON.stringify({ jsonrpc: "2.0", method: "notifications/initialized" }),
    });
    const list = await timedFetch("https://mcp.mem20.com/", {
      method: "POST", headers: sh,
      body: JSON.stringify({ jsonrpc: "2.0", id: 2, method: "tools/list", params: {} }),
    }, 20000);
    const listBody = parseSse(await list.res.text());
    const tools = listBody && listBody.result && listBody.result.tools;
    return {
      ok: Array.isArray(tools),
      server: (initBody && initBody.result && initBody.result.serverInfo) || null,
      tool_count: Array.isArray(tools) ? tools.length : null,
      source: "live MCP initialize + tools/list on https://mcp.mem20.com/",
    };
  } catch (e) {
    return { ok: false, error: String(e && e.name ? e.name : e) };
  } finally {
    if (sessionId) {
      try {
        await fetch("https://mcp.mem20.com/", {
          method: "DELETE",
          headers: { "mcp-session-id": sessionId },
        });
      } catch {}
    }
  }
}

async function collectStatus(ctx) {
  const cache = caches.default;
  const cached = await cache.match(CACHE_KEY);
  if (cached) return cached.json();

  const [surfaces, kilnz, control, mcp] = await Promise.all([
    Promise.all(SURFACES.map(probeSurface)),
    probeKilnz(),
    probeControl(),
    probeMcp(),
  ]);
  const allOk = surfaces.every((s) => s.ok) && kilnz.ok && control.ok && mcp.ok;
  const status = {
    service: "mem20-status",
    status: allOk ? "ok" : "degraded",
    generated_at: new Date().toISOString(),
    cache_ttl_s: CACHE_TTL_S,
    counts: {
      mem20_tools_live: mcp.tool_count ?? null,
      kilnz_ops_live: kilnz.op_count ?? null,
      kilnz_ai_only_ops_live: kilnz.ai_only_measured_count ?? null,
      // No live public source exists for these two yet; dated, not faked as live.
      mem20_domains_census_2026_12_18: 146,
      agents_census_2026_12_18: 369,
    },
    kilnz,
    control,
    mcp,
    surfaces,
  };
  const toCache = new Response(JSON.stringify(status), {
    headers: { "content-type": "application/json", "cache-control": `public, max-age=${CACHE_TTL_S}` },
  });
  ctx.waitUntil(cache.put(CACHE_KEY, toCache));
  return status;
}

const esc = (s) => String(s ?? "").replace(/[&<>"']/g, (c) => ({
  "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;",
}[c]));

function page(title, heading, intro, st) {
  const rows = st.surfaces.map((s) =>
    `<tr><td><a href="${esc(s.url)}">${esc(s.name)}</a></td>` +
    `<td>${s.ok ? "up" : "DOWN"}</td><td>${esc(s.http_status ?? s.error ?? "")}</td>` +
    `<td>${s.latency_ms != null ? esc(s.latency_ms) + " ms" : ""}</td></tr>`).join("\n");
  const fmt = (n) => (typeof n === "number" ? n.toLocaleString("en-US") : "unavailable");
  return `<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>${esc(title)}</title>
<meta name="description" content="Live status for mem20 public surfaces, probed at request time.">
<style>
body{font-family:ui-monospace,SFMono-Regular,Menlo,monospace;background:#101014;color:#e8e6df;max-width:46rem;margin:0 auto;padding:3rem 1.25rem 4rem;line-height:1.55}
h1{font-size:2.2rem;margin:0 0 .25rem}.tag{color:#b8b3a4;margin-top:0}
.counts{display:flex;gap:2rem;flex-wrap:wrap;margin:2rem 0}
.counts div b{display:block;font-size:1.8rem;color:#ffb454}
.counts div span{color:#b8b3a4;font-size:.85rem}
table{border-collapse:collapse;width:100%}td,th{border-bottom:1px solid #2c2c36;padding:.4rem .5rem;text-align:left}
a{color:#ffb454}.note{color:#b8b3a4;font-size:.9rem}
</style></head><body>
<h1>${esc(heading)}</h1>
<p class="tag">${esc(intro)}</p>
<div class="counts">
<div><b>${fmt(st.counts.mem20_tools_live)}</b><span>mem20 tools (live MCP tools/list)</span></div>
<div><b>${fmt(st.counts.kilnz_ops_live)}</b><span>Kilnz ops (live features.json)</span></div>
<div><b>${fmt(st.counts.kilnz_ai_only_ops_live)}</b><span>Kilnz AI-only ops (live)</span></div>
<div><b>${esc(st.status)}</b><span>overall, probed ${esc(st.generated_at)}</span></div>
</div>
<table><tr><th>surface</th><th>state</th><th>http</th><th>latency</th></tr>
${rows}
<tr><td><a href="https://mcp.mem20.com">mcp.mem20.com</a></td><td>${st.mcp.ok ? "up" : "DOWN"}</td><td>${st.mcp.ok ? "MCP initialize + tools/list ok" : esc(st.mcp.error ?? st.mcp.http_status ?? "")}</td><td></td></tr>
</table>
<p class="note">Every row above was probed live when this page was
generated (cached at most ${CACHE_TTL_S} seconds). Machine-readable:
<a href="/api/status.json">/api/status.json</a>. Agent and domain
totals from the 18 Dec 2026 estate census (369 agents, 146 domains)
have no live public source yet and are labelled as census figures in
the JSON, not presented as live.</p>
<p><a href="https://mem20.com">mem20</a> · <a href="https://kilnz.mem20.com">Kilnz</a> · <a href="https://docs.mem20.com">docs</a></p>
</body></html>`;
}

export default {
  async fetch(request, env, ctx) {
    const url = new URL(request.url);
    if (url.pathname === "/robots.txt") {
      return new Response("User-agent: *\nAllow: /\n", { headers: { "content-type": "text/plain; charset=utf-8" } });
    }
    const st = await collectStatus(ctx);
    if (url.pathname === "/api/status.json" || url.pathname === "/status.json" || url.pathname === "/health") {
      return new Response(JSON.stringify(st, null, 2) + "\n", {
        status: st.status === "ok" ? 200 : 503,
        headers: { "content-type": "application/json", "cache-control": "public, max-age=60" },
      });
    }
    const isApp = url.hostname.startsWith("app.");
    const html = isApp
      ? page(
          "mem20 app",
          "mem20 app",
          "There is no standalone mem20 app yet — this page will not pretend otherwise. " +
            "What exists today is live below: connect over MCP, read the docs, or open the control plane.",
          st,
        )
      : page("mem20 status", "mem20 status", "Live status, probed at request time — not a static badge.", st);
    return new Response(html, {
      status: 200,
      headers: { "content-type": "text/html; charset=utf-8", "cache-control": "public, max-age=60" },
    });
  },
};
