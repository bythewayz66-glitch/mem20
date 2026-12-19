# status.mem20.com + app.mem20.com

Live since 18 Dec 2026 (Jesse's order that night). Before this, both
hostnames were dead for a simple reason: no DNS record, no Cloudflare
Tunnel ingress, and no Worker — they were named in the estate census
as "ready once a runner is listening" / "waiting on a status service",
but nothing was ever wired up.

A Cloudflare Worker (`mem20-status`) now owns both custom domains.
It does not fake a service. At request time it probes the real
public surfaces and renders what they return:

- every public subdomain (HTTP status + latency),
- Kilnz counts from `https://kilnz.mem20.com/features.json`,
- control-plane health from `https://control.mem20.com/api/health`,
- the mem20 tool count from a real MCP `initialize` + `tools/list`
  handshake against `https://mcp.mem20.com/` (session deleted after).

Probe results are cached 120 s at the edge. Figures with no live
public source (agents, domains) are labelled with their census date
in the JSON, never presented as live.

- `/` on status.mem20.com — live status page
- `/` on app.mem20.com — honest landing: no standalone app yet,
  links to what exists, same live summary
- `/api/status.json` (also `/status.json`, `/health`) — JSON,
  200 when every probe passes, 503 when degraded

## Redeploy the Worker

Only needed when `worker.js` itself changes:

    PUT /accounts/<account_id>/workers/scripts/mem20-status
        (multipart: metadata {main_module: "worker.js"} + worker.js)
    PUT /accounts/<account_id>/workers/domains
        {hostname: "status.mem20.com", service: "mem20-status",
         zone_id: <mem20.com zone id>, environment: "production"}
    PUT /accounts/<account_id>/workers/domains
        {hostname: "app.mem20.com", service: "mem20-status",
         zone_id: <mem20.com zone id>, environment: "production"}

The custom-domain calls create the DNS records and certificates.
No new infrastructure and no spending: same Cloudflare account and
Workers plan as kilnz-site / claim-site / mem20cp-site.
