# mem20ccorpz plan — Waves 0–5 (from the Dec 2 2026 audit)

Source of truth for the corpus: `~/workspace/your_files/mem20ccorpz-creative-audit.md`.

## Wave 0 — scaffolding, no members moved (this wave)
- Host in the studioz/simz pattern (domain + runtime + ecosystem + CLI + web
  cockpit + tests + README). Registry starts empty.
- Fix the test wiring once, in the scaffold conftest (finder activation,
  path correction, sibling src scan). Prove it with a smoke test that imports
  an absorbed member under plain pytest.
- Duplicate-implementation lint (SHA-256, package name normalised out):
  fails when one hash has two homes. This enforces the one-copy rule.
- Register in gateway, toolchest, sitemap (applied by the parent — shared
  files). MCP tools module ships with the scaffold.

## Wave 1 — the two proven members (DONE Dec 2 2026)
`mem20executablegameconceptandscopepipelinez` (only member already green in
CI) + `mem20gamebalancesimulatorz` (only member whose tests pass as-run).
Each move: move code + CLI + README + domain, remove the original, CLI runs,
tests green, MCP + toolchest + sitemap entries, deployed, verified live.
Both landed: the pipe member's `python -m` entry never ran before the move
(no host CAPABILITY.json existed) and its CLI direct-script fallback
imported a host module that never existed — both fixed in the move, each
member now carries its own CAPABILITY.json; the sim member's tests now
import its own domain directly instead of the host re-export; the
`log_message` no-op stub is removed from both runtimes.

## Wave 2 — distinct pipes + studios with MCP tools (DONE Dec 2 2026)
Audio/voice/music, rigging/animation/motion, production planning, asset
remix, dynamic narrative engine, dynamic quest reward composer.
All six landed: the audio member's three red peers are honest upstream
failures (`mem20muse.ags.pipelinez.domain` was never written; `mem20studioz.domain`
lacks the imported names) and its tests now assert the reds; the
rigging and planning members' `except CircuitOpen` NameError crash is
fixed; the asset remix studio's dead `core.py` re-export is deleted and
it gained a real `probe()`/`estate_context()`; the two absorbed members'
candy installer files are removed and the absorbed map now points both
plain names at the Corps homes; the three pipe runtimes' host naming
now says the member name; all six tools modules load from the Corps
home; all six members' tests import their own domain from the Corps
home; the `log_message` no-op stub is removed from all five runtimes
that had one.

## Wave 3 — remaining distinct pipes, studios, sim, lab
2D/3D art, asset intake, gameplay balance, level design, narrative dialogue,
version control, ai-game studio builder, ai-production-studio OS,
game-production control center, ai-level architect, design stress lab.

## Wave 4 — the big standalone systems
Kiln (build the C++ engine first, re-run all 279 tests, triage the 6
failures), RPGz (add README + MCP tools + sitemap mapping). Dreamz only if
Jesse rules it in scope (audit recommendation: peer, not member).

## Wave 5 — content ownership
`docs/series` builder moves under ccorpz; fix the SERIALS staleness (build
all 8 serial files); register + map the series surface. Comics/narrative
content stays in place, referenced.

## Shims — a later wave, not a wave of their own
The 24 shim names are kept (Jesse, Dec 2 2026) and implemented for real
inside the Corps. Each gets a genuine domain implementation; none rides in
as a stub. Sequencing for shim implementation is decided when Wave 1 lands.
