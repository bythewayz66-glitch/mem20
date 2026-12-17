"""Canonical port map for the James / Port Authority evidence collector.

This is the mem20 adaptation of the ``STATIC`` map in ChatGPT export block 47
(``0047_2026-08-07_Deploy_Context_Retrieval_bash.bash``): the canonical source
for the current port map on the live mem20 host. Port Authority is authoritative
for all assigned ports; anything listening on a port with no registry entry is
flagged, not ignored (deny-by-default).

Every entry below was verified against the LIVE host (jnet1) on 2026-12-04 by
reading ``ss -H -ltnp`` / ``ss -H -lunp`` output and attributing each listener
through ``/proc/<pid>/cmdline`` and ``systemctl list-units``. Nothing here is
guessed: the verification that produced it is recorded in the module docstring
of :mod:`mem20fabricz.mem20fabricz.port_authority` and in the mem20fabricz
README. If a service moves, this map moves with evidence, not by editing a
guess into place.

Two corrections found while verifying (the collector verifies, it does not
guess): ``mem20messenger`` listens on 8000 but its unit is
``mem20-messenger.service`` (not ``mem20messenger.service``);
``mem20corez``/``mem20googlez`` listen on 8006/8002 under
``mem20corez-serve.service`` / ``mem20googlez-serve.service``. The stale
``mem20messenger`` / ``mem20corez`` / ``mem20googlez`` unit names exist but are
inactive; the ``-serve`` units are the live ones. ``mem20cviz.api`` on 8783
runs outside systemd (a user-session process); ``fs-sense`` on 8784 runs
inside ``mem20sensorz.service``.

Layout mirrors block 47: ``CANONICAL`` is the exact ``(protocol, port) ->
service_code`` map (its ``STATIC``), ``REQUIRED`` is the must-be-present set
(its ``required``), ``RUNTIME_MANAGED`` is the process-name rule table (its
``Unity`` / ``containerd`` special cases, generalised). Block 47's Unity
rules are dropped: there is no Unity runtime on the mem20 host.
"""

from __future__ import annotations

import hashlib
import json

# ---------------------------------------------------------------------------
# Canonical map: (protocol, port) -> service_code.
#
# service_code is the human-stable identity of whatever owns the port: a
# systemd unit name where one exists, else the mem20 service name. Entries
# are grouped by class: mem20 estate services, then host/system services.
# ---------------------------------------------------------------------------
CANONICAL = {
    # --- mem20 estate: the governed surface (Jesse's named services) ---
    ("tcp", 8082): "mcp-server",
    ("tcp", 8080): "mcp-server-health",
    ("tcp", 8890): "mem20muse-control",
    ("tcp", 8891): "mem20shopz",
    ("tcp", 8892): "scoreboard",
    ("tcp", 8893): "mem20storez",
    ("tcp", 8894): "mem20docsz",
    ("tcp", 8895): "teamz-ui",
    ("tcp", 8896): "cueliez-web",
    ("tcp", 8897): "teamz-agent",
    ("tcp", 11434): "llama-server",
    # --- mem20 estate: other live services, verified 2026-12-04 ---
    ("tcp", 3000): "mem20owebz-chat",
    ("tcp", 4000): "mem20owebz-gateway",
    ("tcp", 4096): "opencode-webgateway",
    ("tcp", 4100): "mem20agentz-bridge",
    ("tcp", 4210): "mem20agentz-webgateway-bigpickle",
    ("tcp", 6667): "mem20-ircd-ngircd",
    ("tcp", 8000): "mem20messenger",
    ("tcp", 8002): "mem20googlez-serve",
    ("tcp", 8005): "mem20yetiz-serve",
    ("tcp", 8006): "mem20corez-serve",
    ("tcp", 8007): "mem20gamez-serve",
    ("tcp", 8085): "mem20gamez-build-harness",
    ("tcp", 8783): "mem20cviz-api",
    ("tcp", 8784): "fs-sense",
    ("tcp", 9110): "cueliez-training-gui",
    ("tcp", 18778): "mem20agentz-desktop",
    ("tcp", 18779): "mem20agentz-webgateway",
    ("tcp", 18785): "mem20agentz-desktop",
    # --- ad-hoc: registered with its true identity, surfaced in audits ---
    ("tcp", 4200): "ad-hoc-http-server-interstice",
    # --- host / system services ---
    ("tcp", 22): "sshd.service",
    # --- host / system services (UDP) ---
    ("udp", 546): "NetworkManager-dhcpv6",
}

# Registry entries whose listener is real but ad-hoc (no systemd unit, no
# governed service): registered so the audit does not flag them as unknown,
# surfaced separately in audit output so they stay visible instead of
# silently legitimised.
AD_HOC = {
    ("tcp", 4200),
}

# Required listeners: the governed mem20 surface. If any of these is not
# observed, the collection is BLOCKED (block 47's ``required`` set, retargeted
# from jmcp-gateway / freestack-node / ollama to mem20's own gateways).
# Each entry is (protocol, port, service_code).
REQUIRED = {
    ("tcp", 8082, "mcp-server"),
    ("tcp", 8890, "mem20muse-control"),
    ("tcp", 8891, "mem20shopz"),
    ("tcp", 8892, "scoreboard"),
    ("tcp", 8893, "mem20storez"),
    ("tcp", 8894, "mem20docsz"),
    ("tcp", 8895, "teamz-ui"),
    ("tcp", 8896, "cueliez-web"),
    ("tcp", 8897, "teamz-agent"),
    ("tcp", 11434, "llama-server"),
}

# systemd unit for each required service, verified live 2026-12-04. A
# required service whose unit is not ``active`` blocks the collection, the
# way block 47 blocked when jmcp-gateway was not healthy.
REQUIRED_UNITS = {
    "mcp-server": "mcp-server.service",
    "mem20muse-control": "mem20muse-control.service",
    "mem20shopz": "mem20shopz.service",
    "scoreboard": "scoreboard.service",
    "mem20storez": "mem20storez.service",
    "mem20docsz": "mem20docsz.service",
    "teamz-ui": "teamz-ui.service",
    "cueliez-web": "cueliez-web.service",
    "teamz-agent": "teamz-agent.service",
    "llama-server": "llama-server.service",
}

# Runtime-managed processes: their ports are inherently ephemeral (tunnel
# control ports, desktop sync sockets, container runtime sockets), so no
# exact port can be canonical. Any socket owned by one of these processes
# classifies as that runtime, exactly as block 47 classified any socket
# owned by ``containerd`` (or Unity) as runtime-managed. The key is a
# substring matched against the ``users:(...)`` owner text from ``ss``.
# ``containerd`` is kept verbatim from block 47.
RUNTIME_MANAGED = {
    "containerd": "containerd-runtime",
    "tailscaled": "tailscaled-runtime",
    "cloudflared": "cloudflared-runtime",
    "kdeconnectd": "kdeconnectd-runtime",
}


def allocation_policy_sha256() -> str:
    """SHA-256 of the canonical registry as deterministic JSON.

    This is the mem20 equivalent of block 47's ``BASELINE_POLICY_SHA256``
    (imported there from ``app.port_authority`` on the FreeStack server, a
    module that is not in the export). The policy hash is derived from the
    registry data itself, so any registry change changes the hash and every
    census receipt names the exact policy it was audited against.
    """
    canonical = {
        f"{protocol}/{port}": service
        for (protocol, port), service in sorted(CANONICAL.items())
    }
    required = sorted(f"{protocol}/{port}/{service}" for protocol, port, service in REQUIRED)
    runtime_managed = dict(sorted(RUNTIME_MANAGED.items()))
    payload = {
        "canonical": canonical,
        "required": required,
        "runtime_managed": runtime_managed,
    }
    blob = json.dumps(payload, indent=2, sort_keys=True) + "\n"
    return hashlib.sha256(blob.encode("utf-8")).hexdigest()


def registry_report() -> dict:
    """The canonical map as a JSON-able report, with its policy hash."""
    return {
        "schema": "mem20.port-authority.registry.v1",
        "canonical": {
            f"{protocol}/{port}": service
            for (protocol, port), service in sorted(CANONICAL.items())
        },
        "ad_hoc": sorted(f"{protocol}/{port}" for protocol, port in AD_HOC),
        "required": sorted(
            (
                {"protocol": protocol, "port": port, "service": service}
                for protocol, port, service in REQUIRED
            ),
            key=lambda entry: (entry["protocol"], entry["port"]),
        ),
        "required_units": dict(sorted(REQUIRED_UNITS.items())),
        "runtime_managed": dict(sorted(RUNTIME_MANAGED.items())),
        "allocation_policy_sha256": allocation_policy_sha256(),
    }
