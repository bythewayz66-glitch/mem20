---
name: kilnz
description: Build, repair, rig, animate, budget, LOD and export production 3D
  assets with Kilnz, the agent-first 3D modeler. Use whenever an agent needs a
  real model file (GLB/FBX/OBJ/USD/Alembic/STL/PLY/STEP/IGES) that opens
  correctly in Godot, Unity, Unreal or Blender — props, prop families,
  characters, environments, CAD-style solids — or needs to fix, retopologize,
  budget or re-export a model produced by a generative 3D service.
---

# Kilnz — 3D modelling for agents

Kilnz has no human frontend. You are the modeller. It gives you a protocol,
a budget, a provenance journal and a verdict — use all four, every time.

This skill is discovery-first on purpose: it teaches you how to ask the
installed engine what it can do, instead of listing ops that will rot as
the surface grows. Every command below was verified against the installed
build; the op list itself you must always pull live.

## Install (one command)

    pipx install mem20kilnz        # or: uv tool install mem20kilnz
    kiln doctor                     # must be green before any work

`kiln doctor` prints JSON: `binary_exists` must be true and
`binary_origin` tells you whether the engine is the wheel's bundled
binary or a source build. If doctor is not green, stop and report its
exact output. Never work around a broken engine by hand-writing a model
file and calling it Kilnz output.

## Discover the live surface

    kiln ops                        # every op the engine advertises
    kiln ops --json                 # same, machine-readable, with methods
    kiln budgets                    # the budget and naming table
    kiln describe FILE              # measure a model in plain English

From Python (the full protocol):

    from mem20kilnz.rpc import Kiln
    with Kiln() as k:
        names = k.op_names()        # live op list — never guess beyond it
        k.op({"op": "<name>", ...}) # literal JSON op
        k.command("<dsl line>")     # kiln DSL verb (most ops have one)
        k.describe()                # live scene state

Use only op names the live surface lists, with the parameters it
documents. An invented op that "probably exists" is a failed build.

## The five rules

1. **Discover, never guess.** Run the discovery surface first (above) and
   use only what it actually lists.
2. **Budget before geometry.** State the asset family, triangle budget,
   LOD ceilings and target engine/format before building (`kiln budgets`
   is the table). An asset with no budget is not finished, however good
   it looks.
3. **The gate decides.** Run the validation gate on every asset:
   `kiln gate FILE` (structural validation plus budget/naming), or
   `kiln validate FILE` for structure alone. Report the verdict verbatim
   — pass, or the named failures. Never override, skip or summarise
   away a gate failure.
4. **Exports tell the truth.** Every export carries a report naming what
   the format could not carry (e.g. OBJ carries no lights; FBX drops
   some PBR fields). Read it, relay the losses, and pick a format that
   carries what the target needs. Never claim a feature survived export
   unless the report — or a re-import — proves it.
5. **Provenance or it didn't happen.** Keep the journal/manifest with the
   asset: brief, ops applied, seed, model/weights identity for any
   neural generation, gate verdict, export report. `kiln verify
   MANIFEST` re-checks a manifest against its artifacts; `kiln replay
   MANIFEST` re-runs the journal and verifies the bytes. Same inputs
   must replay to the same asset.

## Standard workflow

1. `kiln doctor` — engine healthy.
2. Discover the live op surface; select ops for this brief only.
3. Set budget + LOD ceilings + target format/engine.
4. Build. For a simple brief, one command does the whole loop:

       kiln build "a red cube" --out outdir
       kiln gate outdir/asset.glb

   `build` writes the GLB, a preview PNG and a manifest, and runs the
   gate itself. For anything precise, drive ops directly: literal JSON
   ops or the kiln DSL. English intent only for simple briefs. Prefer
   deterministic construction; use neural generation only when the
   brief needs it (see below).
5. Materials/textures, rigging, animation as the brief requires.
6. Gate: validate geometry, budget, rig and naming. Fix named failures
   at the root; re-gate. Maximum two fix attempts per failure, then
   escalate with the gate output — do not loop.
7. LODs: build to ceiling, verify each level measured (triangles, no
   degenerate/non-manifold geometry, skin/textures carried).
8. Export to the target format; read the loss report; re-import or open
   in the target engine when available and confirm.
9. Deliver: asset file(s), gate verdict, export loss report, journal.

## Neural generation (honest boundaries)

Neural texture/image generation is real CPU inference behind the
generative pipeline, and it refuses by name when it cannot run:

    from mem20kilnz.rpc import Kiln
    with Kiln() as k:
        print(k.op({"op": "gen_neural_status"}))   # backend, model, weights state

If weights are not fetched, `gen_neural_generate` refuses and names the
missing piece — relay that refusal exactly. Never dress procedural
output up as neural generation, or vice versa. When generation runs,
record model, weights hash, seed and latency from its provenance; same
seed and settings must reproduce byte-identical output.

## Recipes

- **Prop / prop family:** budget per tier → build variants from one
  parametric brief → shared materials → LODs → gate → GLB.
  `kiln batch FILE` runs a JSON list of briefs in one session, each
  with its own manifest.
- **Character:** build/import → rig → rig check inside the gate → skin
  weights cleaned → animation clips → FBX/GLB with loss report read.
- **Repair a generative model** (Meshy/Tripo/Rodin/etc.):
  `kiln probe FILE` measures without modifying; `kiln ingest FILE`
  imports with provenance. Then metrics (degenerate, non-manifold,
  budget) → repair/retopo → UV/texture check → LODs → gate → export.
  Report what was wrong with the source; never silently ship it as-is.
- **CAD-style solid:** use the solid kernel, verify watertight/volume,
  tessellate only at export; STEP/IGES for manufacture, GLB for engines.

## Anti-patterns

- Guessing op names, parameters or format support.
- Reporting "done" from a successful build command without a gate verdict.
- Claiming textures/rig/animation/lights survived an export unchecked.
- Dressing procedural output up as neural generation, or vice versa.
- Exceeding budget and calling it quality.
- Hand-editing the exported file outside Kilnz and keeping the journal.

## When Kilnz refuses

A named refusal (missing weights, over-budget LOD, format cannot carry a
feature) is information, not an obstacle to route around. Relay it
exactly, state the options it leaves, and let the caller decide.
