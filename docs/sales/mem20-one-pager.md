# mem20 — Sales One-Pager (verified from the live surface)

**mem20** is an auditable agent-memory system with a fully wired, live toolchest for agent teams.

## The live surface (verified this run)

- **546 MCP tools** across **138 domains** — verified from `/opt/mem20/docs/surface.json` cross-check (`ast_tools: 546`, `ast_domains: 138`).
- **0 unwired tools** — the cross-check reports `only_ast: []` and `only_live: []`, meaning the AST surface and the live server surface are identical with zero drift.
- **Version 4.0.0** — verified directly from `/opt/mem20/VERSION`.

## Why mem20

- **Auditable memory**: every fact carries an epistemic status (observed vs agent-generated) and lives in shared, ACL-checked namespaces, with provenance auditing (`memory_audit_contamination`) and time-based decay.
- **A live toolchest, not a catalog of placeholders**: every tool in the catalog is wired to a real implementation — no dead surface to sell against.
- **Distinct, honest architecture**: `mem20core` and `mem20corez` are separate components and are never merged — what you buy is what is named.
- **No stale numbers**: version and surface counts are cross-checked against the live server, per the repo's own conformance rule.

## What you can do with it

Deploy an auditable agent-memory backbone and arm your agents with a 546-tool, 138-domain toolchest delivered through the mem20 toolchest bridge.
