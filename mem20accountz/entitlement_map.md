# Entitlement → tool-domain map

A hosted customer logs in, and their entitlements decide which of the
546 MCP tools they can see and call. This page is the map, and
`mem20accountz/mapping.py` is the code that enforces it. The table below
is generated from that code, so the two cannot drift apart without a
test failing — see `test_mapping.py`.

## What a domain is

A domain is the unit an entitlement unlocks. It comes from the toolchest
inventory (`toolchest/inventory.json`), the estate's own runtime-checked
registry:

- a tool whose inventory subcategory is not `mcp-other` belongs to that
  subcategory (`memory`, `cognitive`, `dev`, ...);
- a tool in `mcp-other` belongs to the mixin module that registers it
  (`mem20kilnz_tools` → `kilnz`, `lie_tools` → `lie`).

That rule gives **138 domains over 546 tools**, and it matches the live
server exactly — the inventory's tool names were checked against a fresh
`tools/list` when this map was built.

## How the mapping was decided

Every line is grounded in something checkable, in this order:

1. **The product's own catalog description.** Each mapping quotes the
   description it follows — the comments in `mapping.py` carry the quote
   next to the entry. A product that says "Kiln for models" maps to
   Kiln; a product that says "Branch a memory, replay the decision"
   maps to the counterfactual simulator.
2. **The bundle descriptions name their members outright**, so a bundle
   maps to the union of its members' domains. No judgement involved:
   Solo is Vault + Journal + Reading; Developer is MCP Starter + Code
   Memory + Agent Template Pack + Prompt Pack; Team is Namespace +
   Onboarding + Graph; Creator is Kiln Starter + Z Corps Comics + Photo
   Memory.
3. **The tiers are cumulative, because the catalog says so.** Business
   is "Everything in Team, plus the fleet, the intelligence service and
   priority support"; Scale is "Everything in Business, plus the studio
   pipeline, the game vertical and a dedicated review"; Enterprise is
   "Everything in Scale, plus ...". Each tier maps to the union of the
   tier below it and the products its description names.
4. **Enterprise is the whole infrastructure.** "Enterprise — mem20 as
   your memory infrastructure" maps to every domain on the surface. That
   is why the union over all 46 entitlements is the full surface: not
   because the mapping is generous, but because the top tier buys the
   estate. Its domain list is computed from the inventory at load time,
   never copied, so it cannot drift.

Two deliberate restraints, because getting them wrong would be worse
than mapping narrowly:

- **MCP Starter Kit does not unlock the surface.** Its description says
  "the same 546-tool catalog our own agents use" — but the product is
  an access kit (config, guided setup, working examples), not a licence
  to the whole surface. It maps to the catalog itself (`toolchest`) and
  admission to the gateway (`shapeshift`): 5 tools.
- **Service promises map to the tooling that answers them, not to the
  whole estate.** Priority Support is "talk to someone who knows the
  code" — it maps to the assistz help system (2 tools), not to
  everything the support team happens to know. On-Call maps to ops plus
  the braid ledger its incident notes go on. Hosting maps to the core
  service plus the health nervous system that "tells you plainly when
  something is wrong".

## The table

| Entitlement | Product | Domains | Tools | Unlocks |
|---|---|---|---|---|
| `agent-fleet-build` | Agent Fleet Build | 4 | 16 | `agentz`, `crewz`, `mem20realtimeteampresencez`, `procedural` |
| `agent-template-pack` | Agent Template Pack | 2 | 10 | `agentz`, `procedural` |
| `asset-pipeline` | Asset Pipeline | 5 | 22 | `blender`, `design`, `kilnz`, `mem20assetremixstudioz`, `mem20studioz` |
| `business` | Business | 12 | 114 | `agentz`, `cognitive`, `crewz`, `mem20assistz`, `mem20realtimeteampresencez`, `mem20syntheticevaluatorarenaz`, `memory`, `memory_engine`, `ops`, `procedural`, `thought-process`, `toolchest` |
| `cartoon-starter` | Cartoon Episode Starter | 5 | 17 | `blender`, `mem20audiovoiceandmusicpipelinez`, `mem20dynamicnarrativeenginez`, `mem20rigginganimationandmotionpipelinez`, `mem20studioz` |
| `code-memory` | Code Memory | 4 | 82 | `dev`, `memory`, `search`, `version-control` |
| `control-plane-setup` | Control Plane Setup | 4 | 11 | `mem20universalhealthnervoussystemz`, `ops`, `toolchest`, `verify` |
| `enterprise` | Enterprise | 138 | 546 | every domain on the surface |
| `fleet-starter` | Fleet Starter | 4 | 13 | `agentz`, `crewz`, `ops`, `toolchest` |
| `foundation-single` | Foundation | 3 | 64 | `memory`, `memory_engine`, `ops` |
| `game-vertical` | Game Vertical | 4 | 78 | `agentz`, `memory`, `unity`, `world-model` |
| `hosted-personal` | Hosted mem20 | 3 | 63 | `job`, `memory`, `memory_engine` |
| `hosting-monthly` | Managed Hosting | 4 | 66 | `mem20universalhealthnervoussystemz`, `memory`, `memory_engine`, `ops` |
| `intelligence-monthly` | Intelligence Retainer | 5 | 89 | `agentz`, `cognitive`, `mem20syntheticevaluatorarenaz`, `memory`, `thought-process` |
| `journal-memory` | Journal Memory | 1 | 55 | `memory` |
| `kiln-starter` | Kiln 3D Starter | 2 | 11 | `blender`, `kilnz` |
| `life-timeline` | Life Timeline | 3 | 63 | `mem20memorytimemachinez`, `memory`, `temporal` |
| `mcp-starter` | MCP Starter Kit | 2 | 5 | `shapeshift`, `toolchest` |
| `memory-tiering` | Memory Tiering | 3 | 63 | `mem20datalocalityoptimizerz`, `memory`, `memory_engine` |
| `migration` | Migration | 4 | 62 | `mem20sensorymemoryingestz`, `mem20zerodowntimemigrationbrainz`, `memory`, `verify` |
| `oncall-monthly` | On-Call | 2 | 12 | `braid`, `ops` |
| `ops-audit` | Operations Audit | 3 | 7 | `mem20universalhealthnervoussystemz`, `ops`, `toolchest` |
| `pack-creator` | Creator Bundle | 6 | 81 | `blender`, `filesystem`, `integration`, `kilnz`, `mem20sensorymemoryingestz`, `memory` |
| `pack-developer` | Developer Bundle | 9 | 99 | `agentz`, `dev`, `mem20runtimepromptoptimizerz`, `memory`, `procedural`, `search`, `shapeshift`, `toolchest`, `version-control` |
| `pack-solo` | Solo Bundle | 2 | 61 | `memory`, `memory_engine` |
| `pack-team` | Small Team Bundle | 7 | 97 | `braid`, `mem20episodicmemorygraphz`, `mem20realtimeteampresencez`, `mem20schoolz`, `memory`, `memory_engine`, `verify` |
| `personal-search` | Personal Cognitive Search | 3 | 66 | `mem20personalcognitivesearchz`, `memory`, `search` |
| `personal-vault` | Personal Memory Vault | 2 | 61 | `memory`, `memory_engine` |
| `photo-memory` | Photo Memory | 2 | 57 | `mem20sensorymemoryingestz`, `memory` |
| `priority-support-monthly` | Priority Support | 1 | 2 | `mem20assistz` |
| `prompt-pack` | Prompt Pack | 2 | 6 | `agentz`, `mem20runtimepromptoptimizerz` |
| `reading-memory` | Reading Memory | 1 | 55 | `memory` |
| `scale` | Scale | 20 | 158 | `agentz`, `blender`, `cognitive`, `crewz`, `design`, `mem20assistz`, `mem20audiovoiceandmusicpipelinez`, `mem20dynamicnarrativeenginez`, `mem20realtimeteampresencez`, `mem20studioz`, `mem20syntheticevaluatorarenaz`, `mem20universalhealthnervoussystemz`, `memory`, `memory_engine`, `ops`, `procedural`, `thought-process`, `toolchest`, `unity`, `world-model` |
| `skill-transfer` | Skill Transfer | 2 | 13 | `mem20skillmemorytransferz`, `procedural` |
| `standup-memory` | Standup Memory | 2 | 65 | `memory`, `productivity` |
| `studio-monthly` | Studio Retainer | 5 | 23 | `blender`, `design`, `mem20audiovoiceandmusicpipelinez`, `mem20dynamicnarrativeenginez`, `mem20studioz` |
| `team` | Team | 8 | 82 | `agentz`, `crewz`, `mem20realtimeteampresencez`, `memory`, `memory_engine`, `ops`, `procedural`, `toolchest` |
| `team-agent` | Team Agent, monthly | 2 | 8 | `agentz`, `crewz` |
| `team-audit` | Team Memory Audit | 2 | 59 | `memory`, `verify` |
| `team-graph` | Team Knowledge Graph | 3 | 66 | `braid`, `mem20episodicmemorygraphz`, `memory` |
| `team-namespace` | Team Memory Namespace | 3 | 63 | `mem20realtimeteampresencez`, `memory`, `memory_engine` |
| `team-onboarding` | Team Onboarding Pack | 2 | 23 | `mem20schoolz`, `verify` |
| `training` | Team Training | 1 | 19 | `mem20schoolz` |
| `voice-memory` | Voice Memory | 3 | 61 | `mem20audiovoiceandmusicpipelinez`, `mem20sensorymemoryingestz`, `memory` |
| `what-if-sim` | What-If Simulator | 2 | 62 | `mem20counterfactualmemorysimulatorz`, `memory` |
| `zcorps-comics` | Z Corps Comic Bundle | 2 | 13 | `filesystem`, `integration` |

## What this does not do

- It does not decide who *may buy* what — the shop and Stripe do that.
  It decides what a bought entitlement *unlocks* on the hosted surface.
- It does not cover tools that are not on the MCP surface. A tool that
  is not in the inventory is refused to authenticated callers, because an
  unmapped tool cannot be proven entitled.
- It does not change anonymous access. A request with no token sees the
  full surface exactly as before — Teamz agents connect without tokens
  and are untouched by this.
