# mem20kilnz — Long-Term Vision

**Status update (Dec 12, 2026):** not AI-first, AI-only (Jesse).
North star: 1,000 ops Blender does not have (292 at 562 total ops).
Docs are for agents only — machine-readable layer in features.json /
usage.json / docs_index.json. Stripe marketplace moved to v10.
Historical text below stands as written.

**Whose view this is:** Playto's, as Chief of Staff to Jesse — not a
roadmap Jesse dictated, and not a fleet proposal. Jesse asked for my
perspective, so this is my honest read: what Kilnz is for, where it
can actually win, what will kill it if we get it wrong, and the path
I'd take after v1.5.

**Date:** Dec 7, 2026. Written against the verified baseline in
`DESIGN-1.5.md` — package 0.1.0, 126 ops, PR #525 merged, texturing
(Pillar 1 of v1.5) in progress on `kilnz/texturing/texture-ops-v1`.

---

## 1. What Kilnz is actually for

Kilnz is not a cheaper Blender. It is the answer to a different
question: *what does 3D modelling look like when the modeller is an
agent, not a person?*

A person needs a viewport, gizmos, and undo. An agent needs a
protocol, a budget, a journal, and a verdict. Kilnz already has the
shape of the second thing — JSON-RPC, a DSL, an English intent
handler, a provenance journal, a build gate that wires six other
mem20 subsystems — and almost none of the first. That is not a gap
to close. That is the product.

The honest framing, from the mem20 roadmap itself: Blender is
polygon-only and FreeCAD is solid-exact; neither is a superset.
Kilnz's differentiators are the polygon↔exact-solid round trip and
an agent protocol over geometry. v1.5 does not deliver the solid
half yet — that is P7, in progress — but it delivers the half that
pays first: an agent can already turn a brief into an asset that
opens correctly somewhere else. That is the moat. Everything after
v1.5 should protect it, not dilute it.

## 2. Where it can win

**Export fidelity is the moat.** Nobody remembers which tool made a
model. Everybody remembers the model that arrived broken — washed
out, unrigged, untextured, carrying a stray camera. PR #525 fixed
two of exactly those defects, found through ZCorpse, and that is the
pattern: the testbed finds the defect, the fix is verified with a
real export, and the defect never comes back. If Kilnz becomes the
tool whose GLB / FBX / OBJ *just opens correctly* in Blender, Godot,
Unity and Unreal, agents will choose it without being told to. That
is a winnable fight, and it is winnable on CPU, on the hardware we
actually have.

**Agent throughput is the second moat.** Blender's 2,010 operators
are a human achievement. An agent does not want 2,010 operators; it
wants one call — "build the prop family mesh at the standard budget"
— and a shippable asset back, with the ops it used recorded so the
build can be replayed byte-identically. Kilnz's pipeline, catalogue,
`describe`, and `replay` are already pointed at that. The 255
AI-native features in roadmap P13 are the long version of the same
idea, but only on a stable kernel — the roadmap says so explicitly,
and I agree with it. Do not let the 255 jump the critical path.

**ZCorpse is the right testbed, and it should stay that way.**
A game that actually ships is the only honest judge of an asset
pipeline. Every Kilnz defect that mattered so far was found by
trying to put a model in Godot and watching it break. Keep that
loop tight: Kilnz builds it, ZCorpse plays it, the defect comes
back with a reproduction. When Kilnz can dress a whole game — props,
characters, rigs, LODs — without a human touching Blender in
between, that is the demo that sells the whole idea.

## 3. What will kill it

I want to name these plainly, because the optimistic version of
this document is useless without them.

**Chasing Blender's op count — rebranding Blender.** Jesse's
correction, Dec 8, 2026: chasing their 2,010 ops is just us
rebranding Blender, and he does not want that. If we measure Kilnz
against 2,010 operators, we will always be behind, and we will
spend years rebuilding a human tool badly. Kilnz may end up with
2k, 3k or 4k ops — who knows — but they will be of our own design,
not just copying what Blender has. The rival-Blender framing is
about *outcomes for agents*, not parity, and not op count in either
direction: the count is not a target and not a ceiling. Any feature
whose only justification is "Blender has it" should have to argue
its way in — and "Blender has it" is not an argument at all.

**A human frontend creeping back.** The moment there is a "quick"
editor UI, the agent surface becomes second-class: ops get built
for the UI first, documented second, and the drift guard starts
failing. Jesse has now said it twice in effect — AI use only — and
I think he is right. The GUI code that exists should be treated as
verification scaffolding, not a product surface.

**Fake quality.** This is the mem20 founding fight — every rule set
exists to fight lying and fake coding — and Kilnz is where it is
most tempting. A texture slot that stores a path but never writes
the image, a LOD that is just LOD0 renamed, a rig that exports
joints but no weights: all of those pass a demo and fail a game.
The gates in `DESIGN-1.5.md` exist for that reason. Keep them,
and keep them boring: same commands, same outputs, every time.

**The GPU trap.** The host has no GPU. Neural text-to-3D is
hardware-gated for a real reason, and pretending otherwise would
produce the worst kind of fake — a feature that works in a slide
and fails preflight. The honest path is: ship everything CPU-real
first (v1.5, then solid kernel, modifiers, render), and let neural
generation arrive when there is hardware to run it on, as a
provider behind the same preflight, not as a rewrite.

**FBX.** It is a proprietary Autodesk format, and a cleanroom
writer that carries skinning and PBR faithfully is real, large
work — not a weekend op. Assimp may get us most of the way for
export; if it does not, say so early in Pillar 2 and scope it
honestly, rather than shipping an FBX that opens in one app and
breaks in the next. Export fidelity is the moat; a bad FBX damages
it more than a missing FBX.

**The first three warnings are now gates.** Jesse ordered it
Dec 7, 2026, and they run as
`python3 mem20kilnz/tests/check_vision_gates.py`, specified in
`SPEC-STAGES-GATES-OBJECTIVES.md` Part B: **V1** no rebranding
Blender (Jesse, Dec 8, 2026: chasing Blender's 2,010 ops is just
rebranding Blender — Kilnz may end up with 2k, 3k or 4k ops, but
they will be of our own design, not copies; no parity/clone goal
in any doc; ops without a DSL verb ≤ 42; op count is not capped),
**V2** no human frontend creeping back (`gui/` exactly
two files, `gui.cpp` ≤ 800 lines, no new UI dependency — the CMake
ImGui frontend is grandfathered and frozen), **V3** no fake quality
(0 TODO/FIXME/XXX in code, op surface in sync, live textured-cube
export proof, byte-identical twice). Verified Dec 8, 2026: all
three pass. The GPU trap and the FBX warning stay as named risks
in this file — they are not yet gates, because neither is
mechanically checkable today, and pretending otherwise would
itself be fake quality.

## 4. The path I'd take

### v1.5 — Diamond exports (now)

The five pillars in `DESIGN-1.5.md`: textures, FBX/OBJ/GLB parity,
full rigging, lighting, LODs. Sequential, one branch at a time.
Done when one scene exports to all three formats, rigged, lit,
textured, LOD'd, and opens identically in Blender and Godot.
This is the release that makes Kilnz *usable* by other agents
without apology.

### v2.0 — The kernel grows up

In roadmap order, not in enthusiasm order: P7 solid/CAD kernel
(B-Rep, exact booleans, fillets, NURBS, loft/sweep/revolve, sketch
constraints, tessellation bridge) — the polygon↔solid round trip
is the differentiator nobody else has, and it is the bulk of P7
still open. Then P9 modifiers + node system (a real modifier
stack, geometry-node-equivalent op algebra), then P10 retopology /
UV unwrap / sculpt / texturing, then P11 render (a path tracer
worth the name, volumes, SSS, compositing, denoise).

v2.0 is when Kilnz stops being "a good exporter with a DSL" and
starts being a modeller in its own right — one that can hold a
solid exactly and a mesh approximately, and move between them
without losing the model. That is the version where a human
Blender artist would have a reason to be curious, even though
the tool is still not built for them.

### v3.0 — The autonomous asset factory

This is the mem20 vision applied to Kilnz specifically: agents
design, build, upgrade, release, document, advertise and sell
assets, and Jesse only makes master decisions.

Concretely, and only on top of v1.5 + v2.0 being real:

- **Brief-to-catalogue.** A Dreamz-style inbox of asset needs
  (from ZCorpse, from the mem20 shop, from other agents) becomes
  builds, gated, catalogued, and priced — with the prompt and ops
  recorded per asset so any asset can be reproduced, varied, or
  audited. The catalogue in v1.5 is per-asset provenance; v3.0 is
  a store.
- **Self-improving generation.** Every build's fidelity verdict,
  divergence, and game-test result feeds back into the grounded
  context the next build starts from (`kilnz_ground`). The system
  gets better at families it has built before, and can say so with
  numbers, not vibes.
- **Neural generation, when there is hardware.** A provider
  registry behind the same preflight and licence gate (roadmap
  P17), so a text-to-3D model arrives as a *starting mesh in the
  same pipeline* — budgeted, validated, textured, rigged, LOD'd —
  not as a separate magic path that bypasses the gate. The gate is
  what makes the output trustworthy; neural input must go through
  it like everything else.
- **3D-to-video.** The P17 GP-Buffer path: a Kilnz scene driving
  mem20's video engine, so an asset is not a dead file but a shot
  in a cartoon, a live-action plate, or a game trailer. That is
  where Kilnz stops being a tool and starts being part of the
  studio.

### Beyond v3.0 — the part I will not pretend to schedule

If v1.5, v2.0 and v3.0 are real, Kilnz is in a position to do the
things that sound like science fiction today and are just
engineering then: collaborative agent modelling (two agents
building one scene through the same journal, with conflicts as
first-class data), a public asset marketplace where provenance is
the product, and a solid kernel good enough that a Kilnz model can
be manufactured, not just rendered. I am not putting dates on any
of that. The sequence matters more than the calendar: exports,
then kernel, then autonomy. Skip a step and the later steps are
fake.

## 5. What I'd ask Jesse to decide, and what I'd decide myself

**For Jesse, when he wants to:** whether the asset store (v3.0)
is a mem20 shop product with real money, and whether neural
generation ever gets dedicated GPU hardware — those are master
decisions, money and hardware, and they are his. Also whether
Kilnz ever gets a *view-only* human surface (look, don't touch):
I would argue for it eventually, as a shop window, but I would
not build it until the agent surface is done, and I would not let
it become an editor by stealth.

**For me / the Kilnz team, without waiting:** keep the gates
boring, keep ZCorpse as the testbed, keep the op surface in sync,
keep the README honest, and never report a pillar done until its
acceptance runs green on the same commit. That is the job.

## 6. The one-sentence version

Kilnz becomes the 3D modeller agents trust the way a studio trusts
a master modeler: brief in, diamond asset out, proof attached —
and then, when the kernel is solid and the factory runs itself,
the modeller agents trust each other with.
