# mem20oreo / OREO wiring (issues #30 / #31)

## Status
`mem20oreo` used to be a dangling gitlink (404) and was removed in 71939ee so
the Pages checkout works. Since Dec 8, 2026 the OREO engine is vendored as
real content at `mem20oreo/` in this repo (fork HEAD `51876da`, 128 files),
mirroring how `mem20kilnz/` is vendored. The standalone repo now lives at
<https://github.com/bythewayz66-glitch/oreo> (a fork of
`JaysonAIOnline/oreo`; a true GitHub transfer is still pending JaysonAIOnline
owner sign-in). The `mem20oreo` package is at the vendored root's
`mem20oreo/` directory.

## How it is wired
- `mem20agentz` declares it as the `oreo` extra, pinned to a commit:
  `mem20oreo @ git+https://github.com/bythewayz66-glitch/oreo.git@51876da...`
- From a checkout, `import mem20oreo` also resolves via the vendored copy:
  the root `conftest.py` puts each project root (including `mem20oreo/`)
  on `sys.path`.
- Install from a bare checkout (vendored code, what CI tests):
  `pip install ./mem20oreo ./mem20agentz`. The `oreo` extra remains
  for installs outside this repo and pins the external snapshot.
- No submodule / gitlink is used, so the gitlink guard and Pages stay clean.
- `test_oreo.py`, `test_oreditor.py`, `test_graphstore.py` import `mem20oreo`
  directly - no `importorskip`. A missing OREO install is a real failure.
- `test_react_editor_build_served` needs the React bundle:
  `cd mem20agentz/web && npm ci && npm run build` (output:
  `mem20agentz/mem20agentz/react_editor/`, gitignored, shipped in the
  wheel via package-data).
- CI: the `mem20agentz-oreo` job installs the vendored `mem20oreo` +
  `mem20agentz[dev]`, builds React, and runs `mem20oreo/tests` plus the
  agentz OREO slice.
- Service: `mem20agentz/deploy/oreo-editor.service` +
  `mem20agentz/scripts/install_oreo_editor.sh` (start-limit protected;
  standalone in-memory store when no substrate backend is attached).

## Bumping OREO
Update the commit SHA in `mem20agentz/pyproject.toml` (`oreo` extra) and rerun
`pytest mem20agentz/tests`.

See `docs/audit/2026-10-gitlink-audit.md` for the history.
