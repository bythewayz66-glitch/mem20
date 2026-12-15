# Installing Kilnz

One command, download and install, working Kilnz:

    pipx install mem20kilnz
    kiln doctor

Or the second front door, same package underneath:

    curl -fsSL https://kilnz.mem20.com/install.sh | sh

> **Status (Dec 14, 2026): kilnz.mem20.com is live** (Jesse's
> go-ahead); it serves an honest source-build installer and the
> machine-readable docs. The package is **not yet published** on PyPI — that
> remains Jesse's separate go-ahead (checklist below), so
> `pipx install mem20kilnz` does not work yet. The curl one-liner
> above does.

## What you get

A prebuilt platform wheel bundles the `kiln` engine binary and its
native libraries (assimp and friends, ONNX Runtime for neural
generation). Your machine needs no compiler, no apt packages, and no
manual engine build. Python >= 3.11 is the only prerequisite; the
Python package itself is standard-library only.

`kiln doctor` reports what you actually have: `binary_exists`,
`binary_origin` (`bundled` for the wheel, `source-or-path` for a
checkout), and the binary's size. If doctor is not green, stop and
report its exact output.

First asset, no second command needed beyond the gate:

    kiln build "a red cube" --out outdir
    kiln gate outdir/asset.glb

## Platform support (honest matrix)

A platform is advertised only once its clean-machine acceptance test
passes in CI (`.github/workflows/kilnz.yml`).

| Platform | Status |
|---|---|
| Linux x86_64, glibc >= 2.35 | Wheel built + clean-venv and clean-container acceptance in CI |
| macOS arm64 | Planned, next |
| Windows x86_64 | Planned |
| Linux aarch64 | Planned |

The wheel tag is `py3-none-manylinux_2_35_x86_64`: one wheel for every
Python >= 3.11, glibc floor 2.35 (the CI runner's glibc — never claimed
lower than measured). Older glibc, other architectures, and other OSes
use the source install until their acceptance passes.

## The curl installer

`install.sh` (in this repo, served from kilnz.mem20.com on publish day)
is a thin, readable POSIX shell script. It detects OS/arch and Python,
prefers pipx, then uv, then a dedicated venv under
`~/.local/share/kilnz`; installs the same PyPI wheel; verifies the
download's SHA-256 when a checksum is available; prints every step it
takes; never uses sudo; is idempotent (re-running upgrades/repairs);
and prints exact uninstall instructions when done.

- Pin a version: `KILNZ_VERSION=x.y.z curl -fsSL ... | sh`
- No-script alternative: `pipx install mem20kilnz` — always offered,
  same wheel.
- Uninstall: whatever the installer printed (`pipx uninstall
  mem20kilnz`, `uv tool uninstall mem20kilnz`, or removing the venv
  prefix and the two `~/.local/bin` links).

## Neural generation weights

The wheel bundles the ONNX Runtime library but not the model weights
(4.1 GB). `gen_neural_status` reports backend/model/weights state;
without weights, `gen_neural_generate` refuses by name — there is no
procedural fallback dressed as neural output. Fetch weights (pinned
revision, SHA-256 verified) with the repo's `tools/fetch_neural.py`.
Generation is real CPU inference: slow, low-resolution, honestly
labelled, deterministic per seed.

## Source install (any platform with a C++ compiler)

    git clone <repo> && cd mem20/mem20kilnz
    # needs: g++ (C++17), make, libassimp-dev, zlib
    make -C engine -j4
    PYTHONPATH=. python3 -m mem20kilnz doctor

`kiln build-engine` does the same build through the CLI and reports the
warning count; a clean build is part of the contract.

## Agent skill

The package ships a discovery-first agent skill at
`mem20kilnz/skills/kilnz/SKILL.md` inside the wheel (repo copy:
`skills/kilnz/SKILL.md`, byte-identical, drift-guarded by test). It
teaches an agent to pull the live op surface (`kiln ops`) rather than
hardcoding op names, so op additions cannot rot it.

## Publish-day checklist (Jesse's go-aheads)

Nothing below happens without Jesse's explicit word on each item:

1. [x] Version bumped to `6.0.0` in `pyproject.toml`,
       `mem20kilnz/__init__.py`, engine `kEngineVersion` (ping/
       initialize `engine_version`) and `features.json` (Dec 14,
       2026, Jesse: "Bump version to 6"); changelog entry finalized.
       Publishing itself still waits on the items below.
2. [ ] Confirm the `mem20kilnz` name on PyPI and the publishing
       account/token route.
3. [ ] Upload the CI-built wheel (and sdist if wanted) to PyPI;
       verify `pipx install mem20kilnz` from a clean machine.
4. [x] DNS + hosting for kilnz.mem20.com (Dec 14, 2026, Jesse's
       go-ahead): Cloudflare Worker `kilnz-site` serves the landing
       page, `site/install.sh` (honest source-build installer until
       the PyPI wheel lands), and the machine-readable docs over
       HTTPS. See `site/README.md`.
5. [ ] Announce only what the clean-machine acceptance proved:
       Linux x86_64 glibc >= 2.35 first.
