# mem20 documentation index

## Agents
- **[Agent Operating Protocol](handoff/AGENT-OPERATING-PROTOCOL.md)** — required reading before any agent edit (claims, layers, PR rules).
- [Handoff template](handoff/HANDOFF_TEMPLATE.md)
- [Claims](handoff/claims/)

## Dreamz
- **[Invention register](https://github.com/bythewayz66-glitch/teamz/blob/main/docs/INVENTIONS.md)** — the definitive list of every Dreamz invention, its source doc, what it does and the build order. Lives in the teamz repo (`teamz/docs/INVENTIONS.md`).
- [Dream engine 4.0](../mem20dreamz/README.md) — the 8-model panel, the invention register (`lineage.py` `class Inventions`), and the promotion gate.
- [Braid final dream](../roadmaps/braid-final-dream.md) — the "one consciousness, three manifestations" target state.
- Protocol Invention Studio — roadmap global_id 109; native in AGS studioz (mem20muse.ags.studioz) since item 8 (Dec 17, 2026), no longer a mem20 tree path.

## Finance
- **[Financial model (reconciled)](finance/README.md)** — canonical home of the model. House numbers
  (blended ACV $14,000 · TAM $1.28B · SAM $282M · SOM $1.68M) are treated as inputs and asserted, not re-derived.
  Regenerate with `python3 docs/finance/compute_model.py`; verify only with `--check`. Stated against the live
  **602 tools / 147 domains** surface (257/26 is retired).

## Hygiene
- [Spec authority paths](hygiene/spec-authority-paths.md) (#14 / #15)
- [Generated state](hygiene/generated-state.md) (#16)
- [core.py duplication](hygiene/core-py-duplication.md) (#17)
- [test/ scratch](hygiene/test-scratch.md) (#18)

## Security
GitHub **secret scanning** and push protection are enabled in repository settings
(Settings → Code security). Agents cannot flip org/repo toggles from code; owners
must confirm under the Security tab (issue #11).
