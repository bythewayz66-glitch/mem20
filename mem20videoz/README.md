# mem20videoz — deterministic native video for mem20

Describe a shot plan; the renderer turns it into frames on CPU and encodes
with ffmpeg. No generative model, no external provider, no API key, no
spending. This is mem20 making its own video, the way the dreamer invented
it: "AI video generation without the AI."

## What it is

The dream `dream-20261201-204008-7b7ac8` ("ai video generation without the
ai") invented six things. This subsystem builds the smallest real version of
each:

| invention | what lives here |
|---|---|
| Shotplan Compiler | `domain.py` — the JSON shot-plan schema, strict validation |
| Prompt-to-Edit Compiler | `brief.py` — a deterministic parser for a narrow brief format; compile the brief, edit the JSON, render |
| Procedural Motion Pack | `domain.py` + `render.py` — linear keyframes (x/y/alpha), fades, drift, camera zoom/pan |
| Procedural Shot Renderer | `render.py` — Pillow frames, ffmpeg encode, deterministic |
| Timeline Render Verifier | `verify.py` — ffprobe the clip against the plan, plus a contact sheet |
| Render Preview Diff | `verify.py:contact_sheet` — sampled frames from two renders, side by side |

## Honest limits

- **Flat / procedural 2D in the Z Corps palette: yes.** Gradient skies,
  silhouettes, glowing signs, drifting dust, title reveals, slow camera
  moves. That is the whole visual language of the cartoon's title cards,
  establishing shots, and interstitials.
- **Photorealistic or generative video: no.** jnet1 is an i5-6300U, 2 cores,
  15 GB RAM, no usable GPU (`nvidia-smi` fails: no NVIDIA driver). A
  generative video model (Wan, HunyuanVideo, and the rest) will not run
  there, and this subsystem does not pretend otherwise. A clip that needs a
  real camera, real faces, or invented footage is out of scope by design.
- **Render time is the limit now, not a provider's daily cap.** A 10-second
  1280x720 clip at 24 fps renders in seconds on jnet1; the render record
  reports the real wall time. A full 22-minute episode is 132 clips — the
  batch runner (next step) works through them in order and records
  finished / missing / blocked separately.
- **Kiln is the 3D path.** When a shot needs a 3D-rendered frame,
  `mem20kilnz` supplies it and the renderer pans/zooms the still. That
  wiring is a later step, not this prototype.

## Usage

```bash
python -m mem20videoz status
python -m mem20videoz plan shots/watershack_dusk.json
python -m mem20videoz render --plan shots/watershack_dusk.json --out /tmp/shack.mp4
python -m mem20videoz verify --plan shots/watershack_dusk.json --clip /tmp/shack.mp4 \
    --contact-sheet /tmp/shack-sheet.png
```

A brief compiles the same way:

```
title: Watershack at dusk
width: 1280
height: 720
fps: 24
scene: shack-dusk
duration: 10
background: #0C0C0C
element: gradient top=#0C0C0C bottom=#2A1E12
element: text text="GABE'S WATERSHACK" x=640 y=660 size=56 fill=#DED6C4 font=bold fade=[0.5, 2.0]
```

`plan` prints the compiled JSON so it can be edited before rendering.

## Determinism

The same plan bytes always produce the same frames: dot positions and
phases come from a seeded generator, motion is pure interpolation, and no
wall-clock time enters the render. The render record carries a
`plan_sha16` hash of the canonical plan; `tests/test_render.py` renders
twice and compares decoded frame bytes.

## Tests

```bash
python -m pytest mem20videoz/ -q
```

## Status

Prototype 0.1.0: plan / render / verify / status work end to end on jnet1
(ffmpeg 9.0.2, Pillow, numpy). Not yet registered in the gateway, MCP
toolbox, or sitemap — those shared registrations are applied separately.
