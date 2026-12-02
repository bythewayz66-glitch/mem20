# mem20assetremixstudioz — Asset Remix Studio

Real asset-remix studio: remix assets with transforms, transform
single assets, export in several formats, blend two assets, and
generate remix variants — with real computed values (checksums,
rotations, blended coordinates) and no peers to hide behind.

Absorbed into the Creative Corps (`mem20ccorpz`) in Wave 2, Dec 2 2026.
The original at `mem20studioz/mem20studioz/studios/mem20assetremixstudioz/`
was removed; this directory is the one copy.

## What it does

- **Domain (`domain.py`).** `remix(assets, operations)` (remixed
  assets with a real md5 checksum), `transform_asset(asset,
  transform)` (rotate / scale / flip), `export_formats(asset,
  formats)` (one export record per format), `blend_assets(a, b,
  ratio)` (interpolated metadata), `remix_variants(asset, count)`
  (numbered variants), `probe()` (a domain smoke test with real
  values), `estate_context(store_path=None)` (the smoke report in
  the standard shape).
- **Roadmap (`roadmap.json`).** A real three-phase roadmap (core
  remix engine, studio integration, ecosystem expansion) that moved
  with the member.
- **No runtime, no web cockpit, no peers.** The member ships a thin
  `__main__` that prints `{"ok": true, "module": ...}` and nothing
  else — that is the honest CLI surface; no HTTP server was invented
  for the move.

## CLI

```bash
python -m mem20ccorpz.members.mem20assetremixstudioz
# {"ok": true, "module": "mem20ccorpz.members.mem20assetremixstudioz.domain"}
```

## Domain functions (`domain.py`)

- `remix`, `transform_asset`, `export_formats`, `blend_assets`,
  `remix_variants` — the remix operations (see above).
- `probe()` — one remix, one transform, one blend; `ok` is True
  when the checksum is non-empty, rotation is 90, and the blended
  x is 5.0.
- `estate_context(store_path=None)` — the smoke report in the
  standard shape (`engine_status_checked`, `peer_count` 0,
  `peers_ok`, `checks`).

## MCP tools

`mcp/tools/mem20assetremixstudioz_tools.py`:
`assetremixstudioz_status` (domain probe with real values).

## Tests

`tests/test_mem20assetremixstudioz_domain.py` — 7 tests over the
domain operations plus the probe / estate context, run under the
CI-style invocation (venv python, `PYTHONPATH` incl. `toolchest/src`
+ `mem20core` + project root, `--import-mode=prepend`, `-m "not
integration"`).

## Wave 2 fixes (what changed in the move)

- **`core.py` deleted.** It was an 8-line dead re-export of
  `mem20core.core` — nothing imported it (verified by grep across
  the estate), and a shim does not ride into the Corps.
- **`probe()` and `estate_context()` added** so the member is
  first-class like the other Corps members: a real smoke test of its
  own domain, not a peer report (this member has no peers).
- The tests now import the member's own domain
  (`mem20ccorpz.members.mem20assetremixstudioz.domain`). Before the
  move they imported the host `mem20studioz.domain`, which has no
  `remix` — the member's domain was never tested directly. It is now.
