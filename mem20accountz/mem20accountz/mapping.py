"""Which tool domains each entitlement unlocks.

Every entitlement is a sellable product in the shop or store catalogs
(see ``entitlements.load_catalog``), and every domain is a real domain on
the MCP surface (see ``domains``). The mapping is hand-written because
only a person can say what a product *means* — but every line is grounded
in something checkable:

* the product's own catalog description (quoted in
  ``mem20accountz/entitlement_map.md`` next to each mapping);
* the domain's own name and the tools in it (``domains.domain_tools``);
* the bundle descriptions, which name their members outright, so a bundle
  maps to the union of its members' domains — no judgement involved.

Two rules the catalog itself states, so the mapping states them too:

* **Tiers are cumulative.** Business is "Everything in Team, plus the
  fleet, the intelligence service and priority support"; Scale is
  "Everything in Business, plus the studio pipeline, the game vertical
  and a dedicated review"; Enterprise is "Everything in Scale, plus ..."
  — so each tier maps to the union of the tier below it and the products
  its description names.
* **Enterprise is the whole infrastructure.** "Enterprise — mem20 as your
  memory infrastructure" — it maps to every domain on the surface. That
  is why the union over all 46 entitlements is the full surface: not
  because the mapping is generous, but because the top tier buys the
  estate. The domain list for Enterprise is computed from the live
  inventory at load time, never copied here, so it cannot drift.

``validate_mapping`` is the guardrail: every catalog entitlement must
have an entry, every mapped domain must exist, and the union over all
entitlements must be the whole surface. A new SKU with no mapping entry
fails loudly instead of silently unlocking nothing.
"""

from __future__ import annotations

from . import domains

#: The top tier. Its domains are computed from the inventory, not listed.
ENTERPRISE_ENTITLEMENT = "enterprise"

#: entitlement id -> domains it unlocks. Enterprise is not listed: it
#: unlocks every domain (see ``domains_for_entitlement``).
ENTITLEMENT_DOMAINS: dict[str, tuple[str, ...]] = {
    # --- store: personal -----------------------------------------------
    # personal-vault: "A private mem20 namespace of your own" — the core
    # memory service plus its namespace machinery.
    "personal-vault": ("memory", "memory_engine"),
    # journal-memory: journals and notes "turned into memory you can ask
    # questions of".
    "journal-memory": ("memory",),
    # reading-memory: books, articles and highlights "as memory you can
    # question".
    "reading-memory": ("memory",),
    # photo-memory: "Your photos' text, extracted and searchable" — memory
    # plus the sensory ingest that turns pictures into memory.
    "photo-memory": ("mem20sensorymemoryingestz", "memory"),
    # voice-memory: voice notes "transcribed into memory" — memory plus
    # the audio pipeline and the sensory ingest that hears them.
    "voice-memory": (
        "mem20audiovoiceandmusicpipelinez",
        "mem20sensorymemoryingestz",
        "memory",
    ),
    # life-timeline: "memories on a timeline you can rewind to any date"
    # — memory plus the as-of snapshots (time machine) and temporal slices.
    "life-timeline": ("mem20memorytimemachinez", "memory", "temporal"),
    # --- store: developers ---------------------------------------------
    # mcp-starter: "Connect mem20 to your agent or editor over MCP" —
    # the catalog itself (toolchest) and admission to the gateway
    # (shapeshift). It is an access kit, not a licence to the surface.
    "mcp-starter": ("shapeshift", "toolchest"),
    # code-memory: "Your codebase as memory" — memory plus the code
    # tooling that reads a repo (dev, code search, version control).
    "code-memory": ("dev", "memory", "search", "version-control"),
    # agent-template-pack: "25 ready agent definitions" — the agent
    # domain plus the skill system the definitions carry.
    "agent-template-pack": ("agentz", "procedural"),
    # prompt-pack: "The prompt blocks that make Teamz agents work" — the
    # agent domain plus the prompt-optimiser tooling.
    "prompt-pack": ("agentz", "mem20runtimepromptoptimizerz"),
    # skill-transfer: "Move a working skill from one of your agents to
    # another" — the skill-transfer subsystem, literally, plus skills.
    "skill-transfer": ("mem20skillmemorytransferz", "procedural"),
    # personal-search: "Search across everything mem20 knows about your
    # project" — the cognitive-search subsystem, search, and memory.
    "personal-search": ("mem20personalcognitivesearchz", "memory", "search"),
    # what-if-sim: "Branch a memory, replay the decision" — the
    # counterfactual simulator, literally, plus memory.
    "what-if-sim": ("mem20counterfactualmemorysimulatorz", "memory"),
    # --- store: teams ---------------------------------------------------
    # team-namespace: "One shared memory for your team, with access rules"
    # — memory, namespaces, and the team-presence that watches who is in.
    "team-namespace": ("mem20realtimeteampresencez", "memory", "memory_engine"),
    # standup-memory: "Meeting notes become searchable memory" — memory
    # plus the meeting-notes tooling.
    "standup-memory": ("memory", "productivity"),
    # team-onboarding: "A verified onboarding pack for each new hire" —
    # the schoolz onboarding system plus the verification that proves it.
    "team-onboarding": ("mem20schoolz", "verify"),
    # team-graph: "Your team's facts as a graph you can walk" — memory,
    # the episodic memory graph, and the braid ledger a decision's
    # reasons are followed through.
    "team-graph": ("braid", "mem20episodicmemorygraphz", "memory"),
    # team-audit: "A real review of your team's memory" — memory plus
    # the verification tooling that runs the census.
    "team-audit": ("memory", "verify"),
    # team-agent: "One Teamz agent working for your team" — agents plus
    # the crew governance that checks their work.
    "team-agent": ("agentz", "crewz"),
    # --- store: creative ------------------------------------------------
    # kiln-starter: "Kiln, mem20's own 3D modeler" — Kiln plus Blender,
    # the other 3D tooling on the surface.
    "kiln-starter": ("blender", "kilnz"),
    # zcorps-comics: "The Z Corps comics as digital files" — a file
    # bundle, so the file-access domains that deliver and read it.
    "zcorps-comics": ("filesystem", "integration"),
    # cartoon-starter: "Everything to produce your first Z Corps-style
    # episode" — the studio pipeline, the narrative engine, the audio
    # pipeline, the animation pipeline, and Blender rendering.
    "cartoon-starter": (
        "blender",
        "mem20audiovoiceandmusicpipelinez",
        "mem20dynamicnarrativeenginez",
        "mem20rigginganimationandmotionpipelinez",
        "mem20studioz",
    ),
    # --- store: packages (unions of the members the catalog names) -----
    # pack-solo: Personal Memory Vault + Journal Memory + Reading Memory.
    "pack-solo": ("memory", "memory_engine"),
    # pack-developer: MCP Starter Kit + Code Memory + Agent Template Pack
    # + Prompt Pack.
    "pack-developer": (
        "agentz",
        "dev",
        "mem20runtimepromptoptimizerz",
        "memory",
        "procedural",
        "search",
        "shapeshift",
        "toolchest",
        "version-control",
    ),
    # pack-team: Team Memory Namespace + Team Onboarding Pack + Team
    # Knowledge Graph.
    "pack-team": (
        "braid",
        "mem20episodicmemorygraphz",
        "mem20realtimeteampresencez",
        "mem20schoolz",
        "memory",
        "memory_engine",
        "verify",
    ),
    # pack-creator: Kiln 3D Starter + Z Corps Comic Bundle + Photo Memory.
    "pack-creator": (
        "blender",
        "filesystem",
        "integration",
        "kilnz",
        "mem20sensorymemoryingestz",
        "memory",
    ),
    # --- store: hosted --------------------------------------------------
    # hosted-personal: "We run your mem20 for you: a private hosted
    # instance" — the core memory service plus the background jobs a
    # running instance does.
    "hosted-personal": ("job", "memory", "memory_engine"),
    # --- shop: foundations ---------------------------------------------
    # foundation-single: "One mem20 service brought up, wired and
    # documented" — memory, namespaces, and the ops wiring that connects
    # it to the estate.
    "foundation-single": ("memory", "memory_engine", "ops"),
    # fleet-starter: "A small working fleet with the control plane in
    # front of it" — agents, crew governance, ops, and the registry and
    # wiring the control plane watches.
    "fleet-starter": ("agentz", "crewz", "ops", "toolchest"),
    # hosting-monthly: "We run it, patch it and keep it honest" — the
    # core service, ops, and the health nervous system that "tells you
    # plainly when something is wrong".
    "hosting-monthly": (
        "mem20universalhealthnervoussystemz",
        "memory",
        "memory_engine",
        "ops",
    ),
    # --- shop: operations ----------------------------------------------
    # ops-audit: "A real review of what is running" — ops, the estate
    # inventory, and the health nervous system that reports the truth.
    "ops-audit": ("mem20universalhealthnervoussystemz", "ops", "toolchest"),
    # control-plane-setup: "One screen to see every subsystem and its
    # real status — probes that tell the truth" — ops, the registry,
    # verification, and the health nervous system.
    "control-plane-setup": (
        "mem20universalhealthnervoussystemz",
        "ops",
        "toolchest",
        "verify",
    ),
    # oncall-monthly: "Incidents get a human, a note on the ledger" —
    # ops plus the braid ledger the note goes on.
    "oncall-monthly": ("braid", "ops"),
    # --- shop: intelligence --------------------------------------------
    # memory-tiering: "hot facts fast, cold facts kept" — memory,
    # namespaces, and the data-locality optimiser that places hot and
    # cold facts.
    "memory-tiering": ("mem20datalocalityoptimizerz", "memory", "memory_engine"),
    # agent-fleet-build: "A full agent fleet, built for your
    # organisation" — agents, crew governance, skills, and team presence.
    "agent-fleet-build": (
        "agentz",
        "crewz",
        "mem20realtimeteampresencez",
        "procedural",
    ),
    # intelligence-monthly: "Memory, cognition and agents, as a running
    # service ... measured against the public benchmarks" — memory,
    # cognition, thought-process reasoning, agents, and the evaluation
    # arena the benchmarks run in.
    "intelligence-monthly": (
        "agentz",
        "cognitive",
        "mem20syntheticevaluatorarenaz",
        "memory",
        "thought-process",
    ),
    # --- shop: creative -------------------------------------------------
    # asset-pipeline: "Kiln for models, the Z Corps workflow for comics"
    # — Kiln, Blender, the studio pipeline, design, and asset remix.
    "asset-pipeline": (
        "blender",
        "design",
        "kilnz",
        "mem20assetremixstudioz",
        "mem20studioz",
    ),
    # game-vertical: "the game harness, the agents that play it, and the
    # memory that lets them learn" — Unity, the world model the game
    # runs in, agents, and memory.
    "game-vertical": ("agentz", "memory", "unity", "world-model"),
    # studio-monthly: "comics, episodes and art, produced on the mem20
    # pipeline" — the studio pipeline, the narrative engine, design,
    # Blender, and the audio pipeline.
    "studio-monthly": (
        "blender",
        "design",
        "mem20audiovoiceandmusicpipelinez",
        "mem20dynamicnarrativeenginez",
        "mem20studioz",
    ),
    # --- shop: support --------------------------------------------------
    # migration: "Your memory, moved ... using the ingest and verify
    # tooling" — memory, sensory ingest, verification, and the
    # zero-downtime migration brain, literally.
    "migration": (
        "mem20sensorymemoryingestz",
        "mem20zerodowntimemigrationbrainz",
        "memory",
        "verify",
    ),
    # training: "Your team, trained on the system they actually run" —
    # the schoolz training system, literally.
    "training": ("mem20schoolz",),
    # priority-support-monthly: "talk to someone who knows the code" —
    # a service promise; the tooling it unlocks is the assistz help
    # system that answers.
    "priority-support-monthly": ("mem20assistz",),
    # --- shop: tiers (cumulative, per the catalog's own wording) -------
    # team: "Shared memory, agents that work together, and the control
    # plane to watch it all."
    "team": (
        "agentz",
        "crewz",
        "mem20realtimeteampresencez",
        "memory",
        "memory_engine",
        "ops",
        "procedural",
        "toolchest",
    ),
    # business: "Everything in Team, plus the fleet, the intelligence
    # service and priority support" — team + agent-fleet-build +
    # intelligence-monthly + priority-support-monthly.
    "business": (
        "agentz",
        "cognitive",
        "crewz",
        "mem20assistz",
        "mem20realtimeteampresencez",
        "mem20syntheticevaluatorarenaz",
        "memory",
        "memory_engine",
        "ops",
        "procedural",
        "thought-process",
        "toolchest",
    ),
    # scale: "Everything in Business, plus the studio pipeline, the game
    # vertical and a dedicated review of your estate every quarter" —
    # business + studio-monthly + game-vertical + ops-audit.
    "scale": (
        "agentz",
        "blender",
        "cognitive",
        "crewz",
        "design",
        "mem20assistz",
        "mem20audiovoiceandmusicpipelinez",
        "mem20dynamicnarrativeenginez",
        "mem20realtimeteampresencez",
        "mem20studioz",
        "mem20syntheticevaluatorarenaz",
        "mem20universalhealthnervoussystemz",
        "memory",
        "memory_engine",
        "ops",
        "procedural",
        "thought-process",
        "toolchest",
        "unity",
        "world-model",
    ),
}


def domains_for_entitlement(entitlement_id: str) -> list[str]:
    """The domains one entitlement unlocks, sorted.

    Enterprise unlocks every domain on the surface; anything else uses
    the table above. An unknown entitlement unlocks nothing — a caller
    that wants a loud failure should use ``validate_mapping`` or check
    ``entitlements.is_known`` first.
    """
    if entitlement_id == ENTERPRISE_ENTITLEMENT:
        return domains.all_domains()
    return sorted(ENTITLEMENT_DOMAINS.get(entitlement_id, ()))


def domains_for_entitlements(entitlement_ids: list[str] | set[str]) -> set[str]:
    """The union of domains a set of entitlements unlocks."""
    out: set[str] = set()
    for entitlement_id in entitlement_ids:
        out.update(domains_for_entitlement(entitlement_id))
    return out


def tools_for_entitlements(entitlement_ids: list[str] | set[str]) -> list[str]:
    """The tools a set of entitlements unlocks, sorted by name."""
    out: set[str] = set()
    for domain in domains_for_entitlements(entitlement_ids):
        out.update(domains.domain_tools(domain))
    return sorted(out)


def tool_allowed(tool_name: str, entitlement_ids: list[str] | set[str]) -> bool:
    """Whether a tool is unlocked by a set of entitlements.

    A tool that is not on the surface at all is never allowed: an
    unmapped tool cannot be proven entitled, so it is refused rather
    than passed through.
    """
    domain = domains.tool_domain(tool_name)
    if domain is None:
        return False
    return domain in domains_for_entitlements(entitlement_ids)


def validate_mapping() -> list[str]:
    """Problems with the mapping; empty when it is healthy.

    Checks: every catalog entitlement has an entry (or is Enterprise),
    every mapped domain exists on the surface, and the union over all
    entitlements is the whole surface.
    """
    from .entitlements import load_catalog

    problems: list[str] = []
    catalog_ids = {e.id for e in load_catalog()}
    for entitlement_id in sorted(catalog_ids):
        if (
            entitlement_id != ENTERPRISE_ENTITLEMENT
            and entitlement_id not in ENTITLEMENT_DOMAINS
        ):
            problems.append(f"entitlement {entitlement_id!r} has no domain mapping")
    for entitlement_id, mapped in ENTITLEMENT_DOMAINS.items():
        if entitlement_id not in catalog_ids:
            problems.append(
                f"mapping entry {entitlement_id!r} is not a catalog entitlement"
            )
        for domain in mapped:
            if not domains.is_known_domain(domain):
                problems.append(
                    f"entitlement {entitlement_id!r} maps to unknown domain {domain!r}"
                )
    union = domains_for_entitlements(catalog_ids)
    missing = set(domains.all_domains()) - union
    if missing:
        problems.append(
            f"domains with no entitlement: {', '.join(sorted(missing))}"
        )
    return problems
