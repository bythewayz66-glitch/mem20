---
name: kilnz-comic-ink
description: Convert Kilnz 3D models/scenes into ink-ready comic panels for
  mem20cpz (TheComics Runtime) — high-contrast ink read, contour emphasis,
  halftone/hatch tone language, hero panel staging, speed-line/impact FX.
  Use when a Kilnz asset must appear in a comic/manga/webtoon page, a
  model-sheet turnaround must read as ink, or a panel render needs
  graphic-novel art direction. AI-only; no human frontend assumed.
---

# Kilnz Comic Ink — 3D-to-ink art direction, Kilnz-native

Converted Dec 17, 2026 on Jesse's order ("<<---converted to kilnz") from
the *idea* of arjun988/blender-skills `comic-book-style` (MIT licensed;
reference only — this skill is clean-room, written against Kilnz's live
op surface, no Blender workflow copied). Blender concepts do not
transfer 1:1: Kilnz has no compositor node tree to lean on and no human
viewport. Everything below is expressed as Kilnz ops + measurable
verdicts, per Kilnz doctrine: protocol, budget, provenance, verdict.

## Honest surface check (verified Dec 17, 2026, features.json)

Kilnz v8: **1,590 ops / 1,320 AI-only**. There are **no** ink, toon,
halftone, hatch, screentone, or cel ops in the live surface today.
This skill therefore has two parts:

1. **What runs today** — art direction composed from existing ops
   (lighting, camera, pose, silhouette, style, stroke, render).
2. **Proposed ops** — named, scoped, *not counted* until built, tested,
   and measured. No padding: a proposed op is a ceiling candidate for
   a future slice (v9 likeness/solver depth is the natural home), never
   a quota. Op count stays 1,590/1,320 until an op actually lands.

Always pull the live surface first (`kiln ops --json`); never invent
an op name from this document's proposal list.

## The five tenets, converted

### 1. High-contrast lighting for ink read
Ink reads value separation, not detail. Stage lighting so the subject
separates from ground in 3–5 value bands before any tone work.
- Existing ops: `lighting_three_point`, `lighting_design_pass`,
  `lighting_contrast_report`, `lighting_shadow_report`,
  `lighting_score`, `light_add`/`light_set`, `env_set`, `fog_set`
  (fog flattens — use sparingly or not at all for ink).
- Verdict: `lighting_contrast_report` must show subject/ground
  separation; if the grayscale thumbnail doesn't read at panel size,
  relight — do not fix it in tone.

### 2. Strong contour / crease support
The ink line is the drawing. Silhouette first, interior creases second,
texture last.
- Existing ops: `verify_silhouette`, `refine_silhouette`,
  `refine_contour_smooth`, `pose` + `pose_stress_test` (hero poses
  must hold silhouette under stress), `stroke_declare` /
  `stroke_geometry_report` (grease-pencil stroke domain, v7 slice 14)
  for authored ink strokes over the model.
- Rule: if `verify_silhouette` fails at panel resolution, the panel
  fails — no halftone rescues a mushy contour.

### 3. Limited screentone / hatch language
One tone language per property, locked in the visual bible
(mem20cpz §18): halftone (Ben-Day) *or* hatch *or* flat spot-blacks —
never all three competing on one page. Tone is applied in the
mem20cpz page pipeline today (lettering/tone layers stay editable);
Kilnz supplies value-banded renders + masks so tone lands on forms,
not across them.
- Existing ops: `render_pathtrace`, `render_compose`, `render_denoise`,
  `material_palette_report`, `texture_contrast_report`,
  `texture_levels_solve`, `intent_style_lock`, `style_capture` /
  `style_match` / `style_fingerprint` (lock the property's ink style
  so every panel matches).
- Proposed ops (not built, not counted): `tone_band_solve`
  (quantize render to N ink value bands with form-following edges),
  `halftone_screen_solve` (dot screen angle/pitch per band, print-safe),
  `hatch_field_synthesize` (directional hatch following surface
  curvature, density by value band).

### 4. Hero poses and panel staging
Camera is panel grammar: splash/inset/diagonal/bleed geometry comes
from the mem20cpz director brief (§18.1); Kilnz stages the 3D to fit
that geometry, including do-not-cover zones for lettering.
- Existing ops: `set_camera`, `camera_frame_subject`,
  `camera_framing_check`, `lookat`, `frame`, `focus`, `pose`,
  `gen_camera_path` (angle exploration), `verify_render_critique`,
  `verify_render_classify`.
- Rule: frame for the panel's final trim size and lettering safe
  zones, not for a beauty render. A gorgeous render cropped wrong is
  a failed panel.

### 5. Speed lines / impacts as FX geometry
Motion FX are authored geometry/strokes, not post blur — they must
survive print resolution and stay editable as a separate layer.
- Existing ops: `stroke_declare`, `stroke_interpolate_synthesize`,
  `stroke_pressure_profile_report`, `stroke_simplify_solve`,
  `seq_mask_attach` (keep FX on its own layer/mask).
- Proposed op (not built, not counted): `fx_speedline_synthesize`
  (radial/parallel speed-line field from a vanishing/action point,
  density falloff, panel-mask clipped).

## Proposed op set (future slice candidates — honest count: 0 landed)

| Proposed op | Purpose | Quality gate before counting |
|---|---|---|
| `ink_contour_extract` | View-dependent contour + crease lines from mesh, line-weight by depth/importance | Reads at panel size; no double-lines on smooth forms |
| `tone_band_solve` | Value-band quantization following form | Bands track lighting, not texture noise |
| `halftone_screen_solve` | Print-safe dot screens per band | No moiré at trim DPI; angle set per property lock |
| `hatch_field_synthesize` | Curvature-following hatch | Hatch direction agrees with form flow |
| `panel_stage_solve` | Fit camera/pose to director-brief panel geometry + lettering zones | `camera_framing_check` passes inside brief geometry |
| `fx_speedline_synthesize` | Speed-line/impact FX layer | Editable layer; clipped to panel mask |
| `ink_read_report` | One verdict: contrast, silhouette, band count, tone-language compliance | Fails panels a human would reject at thumbnail size |

Each lands only with tests, a measured AI-only classification, and a
features.json regeneration — count moves when the op is real, not when
it is named here.

## Pipeline: Kilnz model → mem20cpz panel

1. **Brief in**: director brief panel geometry, beat, lettering
   do-not-cover zones, property style lock (mem20cpz §18).
2. **Stage**: `pose` hero pose → `camera_frame_subject` /
   `panel_stage_solve` (when built) → `camera_framing_check`.
3. **Light for ink**: tenet 1 ops; `lighting_contrast_report` gate.
4. **Contour check**: `verify_silhouette`; authored strokes if needed.
5. **Render textless**: `render_pathtrace` + `render_compose` value
   bands + masks; **never** text in render — mem20cpz textless law.
6. **Tone + FX layers**: property tone language, FX separate layer.
7. **Hand off**: layered panel (art / tone / FX / masks) + manifest
   entry to mem20cpz page pipeline; Jesse page approval gate applies.
   Kilnz never approves its own panel into a page.

## Rules

- Quality over count; no padding ops, no copied Blender tools.
- One tone language per property, style-locked (`intent_style_lock`).
- Textless always; lettering is mem20cpz's editable layer.
- Every panel render carries provenance (model, pose, camera, lights,
  style lock) in the manifest.
- If a needed op doesn't exist live, say so and use the composed
  path above — never fake an ink result with a beauty render.
