# mem20audiovoiceandmusicpipelinez — Audio / Voice / Music Pipeline

Real audio pipeline: mix, normalize, beat-sync, export, and master audio
tracks, with a pipeline report that probes six peer subsystems and an
honest red where an upstream host was never written.

Absorbed into the Creative Corps (`mem20ccorpz`) in Wave 2, Dec 2 2026.
The original at `mem20ccorpz/mem20ccorpz/members/mem20audiovoiceandmusicpipelinez/`
was removed; this directory is the one copy.

## What it does

- **Domain (`domain.py`).** `mix_tracks(tracks, volumes=None)` (per-track
  gain plus a `master_gain`), `normalize(samples, target_db=-3.0)`
  (peak-normalized to −3 dBFS), `sync_to_beat(audio_len_s, bpm,
  offset=0.0)` (beat count / interval / remainder for a length in
  seconds), `export_format(samples, fmt="wav", sample_rate=44100)`
  (format, sample rate, channels, duration, size),
  `mastering_chain(stages, audio)` (the named stages — eq, compress,
  limit — applied in order), `pipeline_report(tracks, samples,
  prompt)` (mix + normalize + export + six peer signals).
- **Peers (`ecosystem.py`, 6).** Asset intake (`AGS pipelinez`),
  production schedule (`mem20studioz`), content binding
  (`mem20loreragz`), model fusion (`mem20livemodelfusionz`),
  pipeline optimization (`AGS pipelinez`), publish events
  (`mem20eventstreamsuperhighwayz`). Each peer is wrapped so an
  upstream failure reports `ok: false` with the real error instead of
  crashing — see the honest reds below.
- **Runtime (`runtime.py`).** The estate template runtime: SQLite WAL
  store, Engine with validation/quota/policy guards, SDK, and an HTTP
  cockpit (`/api/status`, `/api/doctor`, `/api/simulate`,
  `/api/events`, `/api/health`, `/`). Serve default port 8781.

## CLI

```bash
python -m mem20ccorpz.members.mem20audiovoiceandmusicpipelinez status
python -m mem20ccorpz.members.mem20audiovoiceandmusicpipelinez doctor
python -m mem20ccorpz.members.mem20audiovoiceandmusicpipelinez simulate
python -m mem20ccorpz.members.mem20audiovoiceandmusicpipelinez mix '[{"id":"vox","samples":[0.1,0.2]}]'
python -m mem20ccorpz.members.mem20audiovoiceandmusicpipelinez master --audio 0.5,1.0 --stages limit
python -m mem20ccorpz.members.mem20audiovoiceandmusicpipelinez serve --port 8781
```

## Domain functions (`domain.py`)

- `mix_tracks(tracks, volumes=None)`, `normalize(samples,
  target_db=-3.0)`, `sync_to_beat(audio_len_s, bpm, offset=0.0)`,
  `export_format(samples, fmt="wav", sample_rate=44100)`,
  `mastering_chain(stages, audio)` — the audio operations (see above).
- `pipeline_report(tracks, samples, prompt)` — the full report:
  real mix/normalize/export values plus the six peer results.
- `probe()` — report + estate context; `ok` is False while any peer
  is red (see below).
- `estate_context(store_path=None)` — the peer report in the
  standard shape (`engine_status_checked`, `peer_count`, `peers_ok`,
  `checks`).

## MCP tools

`mcp/tools/mem20audiovoiceandmusicpipelinez_tools.py`:
`audiovoiceandmusicpipelinez_status` (the six peer signals),
`audiovoiceandmusicpipelinez_doctor` (health + peer summary),
`audiovoiceandmusicpipelinez_mix` (tracks JSON),
`audiovoiceandmusicpipelinez_master` (audio + stages).

## Tests

`tests/test_mem20audiovoiceandmusicpipelinez_domain.py` — 13 tests
over the domain, the ecosystem peers, and the report/probe, run under
the CI-style invocation (venv python, `PYTHONPATH` incl.
`toolchest/src` + `mem20core` + project root,
`--import-mode=prepend`, `-m "not integration"`).

## Wave 2 fixes (what changed in the move)

- **Honest reds, not fake greens.** Three of the six peers cannot be
  green and the tests now say so instead of asserting green: the
  asset-intake and pipeline-optimization adapters import
  `mem20muse.ags.pipelinez.domain`, a host module that was never written (the
  host's domain lives in `pipes/*/domain.py`, not in a host
  `domain.py`), and the production-schedule adapter imports
  `resource_allocation` / `schedule_projects` / `studio_health` from
  `mem20studioz.domain`, which defines none of them. Writing a new
  host `domain.py` or remapping the adapters would invent wiring the
  hosts never had, so the adapters keep reporting the real
  `ModuleNotFoundError` / `ImportError` and `pipeline_report` /
  `probe` report `ok: false`. The three working peers
  (content_binding, model_fusion, publish_events) are still asserted
  green. This is an upstream host defect, not a member defect.
- The runtime's docstring, `server_version`, argparse `prog`, and
  `/api/health` subsystem said `AGS pipelinez`; they now say the member
  name.
- The `log_message` no-op in `runtime.py` is removed, not justified:
  the stdlib default logs each request to stderr, which is the real
  access log for a live service.
- The tests now import the member's own domain
  (`mem20ccorpz.members.mem20audiovoiceandmusicpipelinez.domain`).
  Before the move they imported the host `mem20muse.ags.pipelinez.domain`, which
  never existed — the member's domain was never tested directly. It
  is now.
