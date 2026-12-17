# mem20

**A trusted, auditable memory + world-model layer for agents.**

[Product](https://mem20.com/) · [Series](https://mem20.com/series/) · [The Comicbook Artist](https://mem20.com/series/comic/) · [Chronicles](https://mem20.com/series/chronicles/) · [GitHub](https://github.com/bythewayz66-glitch/mem20)

mem20 gives an agent something it does not otherwise have: a memory that survives the
session, records *why* it believes what it believes, and can be audited after the fact.
It ships as an MCP server (JSON-RPC 2.0 over stdio) plus a large estate of independently
packaged subsystems.

- **Version:** 4.0.0 (`VERSION`)
- **License:** Apache-2.0
- **Python:** >= 3.10
- **Transport:** MCP over stdio, with an HTTP health/metrics endpoint on `:8080`

**Core Edition:** [mem20-ce](https://github.com/bythewayz66-glitch/mem20-ce) is the
focused memory-engine-only edition, currently **0.2.0** (Apache-2.0). It is **not on
PyPI** — there is no PyPI release to pip-install, and none is planned until
mem20-ce reaches **4.0**. Until then, install mem20 from a git checkout (below).

---

## What it actually is

Three layers, in dependency order:

| Layer | Path | What it does |
|---|---|---|
| **Memory engine** | `memory_engine/`, `memory.py` | Global memory, ledger, and vector store. The durable substrate. |
| **MCP server** | `mcp/` | Exposes the engine (and the wider estate) as MCP tools over stdio. |
| **Subsystems** | `mem20*/` | 80 top-level `mem20*` directories; 74 carry their own `pyproject.toml`. |

`mcp/` is deliberately **a script directory, not an importable package** — it has no
`__init__.py`, because importing it as `mcp.*` would shadow the upstream `mcp` SDK. That
is why `mcp_server.py` does `from server import main` (script-dir relative) and why the
installed console script `mem20-mcp` routes through `launcher.py`.

**mem20muse** is the unified agent system built on mem20, deployed and approved on
December 16, 2026: Teamz harvest needz, Dreamz dreams with both switches on, and
fleetz builds what Dreamz proposes. It is a separate deployed system, not part of
this checkout, and its agents are not included in the MCP tool count below.

---

## Verified numbers

Figures below were checked on December 17, 2026 against this checkout, not carried
over from earlier documentation. Rows sourced from a generated snapshot file carry
that snapshot's date — they describe the committed snapshot, not a live recount.
Where an older number was wrong, the correction is noted.

| Metric | Verified value | How measured |
|---|---|---|
| MCP tools | **602** | live JSON-RPC `tools/list` (generated in `docs/surface.json`) |
| MCP domains | **147** | `docs/surface.json` → `domains` |
| MCP tool modules | **148** | `ls mcp/tools/*.py \| wc -l` |
| Subsystems (sitemap snapshot, 2026-11-21) | **192** | `.sitemap/sitemap.json` → `totals.subsystems` |
| `mem20*` directories | **80** | `ls -d mem20*/` |
| Source files (sitemap snapshot, 2026-11-21) | **11,149** | `.sitemap/sitemap.json` → `totals.files` |
| Code lines (sitemap snapshot, 2026-11-21) | **598,360** | `.sitemap/sitemap.json` → `totals.code_lines` |
| Total lines (sitemap snapshot, 2026-11-21) | **1,326,618** | `.sitemap/sitemap.json` → `totals.lines` |
| Packaged `mem20*` directories | **74 of 80** | dirs with a `pyproject.toml` at depth 1 |
| `pyproject.toml` files | **343** | `find . -name pyproject.toml` |
| Test files | **921** | `find . -name "test_*.py" -o -name "*_test.py"` |

### Corrections to previously published numbers

These were wrong in the old README and are corrected here:

| Claim | Old value | **Verified** |
|---|---|---|
| Corpus version | v1 | **v2** (and a v3 exists) |
| Corpus entries | 14 | **2,000** (v2) / **122,178** (v3) |
| Degraded tools | 101 | **66** of 641 in the committed toolchest inventory (2026-11-29 snapshot; 575 `ok`) — refresh before quoting as current |
| Unpackaged `mem20*` directories | 142 | **6 of 80** lack a depth-1 `pyproject.toml`: the 3 non-Python SDKs, `mem20_runtime`, `mem20cp-site`, `mem20docsz` |
| Subsystems | 327 | **192** (sitemap snapshot, 2026-11-21) / **80** `mem20*` directories |
| Source files | 8,497 | **11,149** (sitemap snapshot, 2026-11-21) |
| Code lines | 384,249 | **598,360** (sitemap snapshot, 2026-11-21) |

The corpus is the biggest correction. `benchmarks/corpora/mem20-scale-corpus-v2.manifest.json`
declares `records: 2000` (700 grounded, 1,300 simulated, 250 queries). A newer
`benchmarks/corpora/v3/manifest.json` declares `records: 122178` across 600 probes and
96.41 MiB. **There is no v1 corpus with 14 entries in this repo.**

---

## Install

### From a git checkout (recommended)

```bash
git clone https://github.com/bythewayz66-glitch/mem20.git
cd mem20

python3 -m venv .venv
.venv/bin/python -m pip install --upgrade pip
.venv/bin/pip install -r requirements.txt
```

`requirements.txt` carries the core runtime. It now also declares `httpx`, `PyYAML` and
`stripe`, which several subsystems import at module scope — without them a clean clone
cannot even collect its test suite.

### As a package

```bash
pip install -e .
```

This installs the `memory_engine` package, the repo-root modules (`memory`,
`launcher`, `metrics_collector`, `mem20path`, `mem20thestack`, `mem20_absorbed`),
and four console scripts:

| Script | Purpose |
|---|---|
| `mem20-mcp` | Run the MCP server (equivalent to `python mcp/mcp_server.py`) |
| `mem20-metrics` | Query install metrics, or run the collector dashboard |
| `mem20-path` | Link mem20's console scripts into a default-PATH directory |
| `mem20-thestack` | Boot, port-deconflict, and health-test the full mem20 web stack |

### Portable installer (systemd host)

```bash
sudo ./install.sh [--user <user>] [--dir <mem20_dir>] [--venv <venv_path>]
```

Creates a venv, installs `requirements.txt`, generates a systemd unit from
`systemd/mem20.service.template`, and enables + starts the service. Pass `--no-systemd`
to skip the service step.

Blender and Unity are **optional external applications**, not pip packages — see
`requirements-optional.txt`. The server runs without them and reports when a tool needs
one.

---

## Quickstart

### Run the MCP server

```bash
MEM20_STORE_PATH="$HOME/.mem20/store" .venv/bin/python mcp/mcp_server.py
```

Verified on this checkout: the process starts and logs

```
INFO mem20.mcp health endpoint listening on :8080 (/health /ready /metrics)
```

It then serves MCP over stdio. The HTTP endpoint is for liveness and metrics only:

```bash
curl -s localhost:8080/health
curl -s localhost:8080/ready
curl -s localhost:8080/metrics
```

### Point an MCP client at it

```json
{
  "mcpServers": {
    "mem20": {
      "command": "/absolute/path/to/mem20/.venv/bin/python",
      "args": ["/absolute/path/to/mem20/mcp/mcp_server.py"],
      "env": { "MEM20_STORE_PATH": "/home/you/.mem20/store" }
    }
  }
}
```

Or, after `pip install -e .`, use the console script:

```json
{
  "mcpServers": {
    "mem20": { "command": "mem20-mcp" }
  }
}
```

### Use the memory engine directly

Set `MEM20_STORE_PATH` in the environment before importing the package — the
engine resolves its store path at import time. Writes must declare an
`epistemic_status`; unlabeled writes are refused.

```python
from memory_engine import MemoryEngine

engine = MemoryEngine()
engine.remember(
    "deploy-key",
    "the deploy key rotates on the first Monday",
    tags=["ops"],
    epistemic_status="user_stated",
)
print(engine.recall(topic="deploy-key"))
```

---

## Tests

```bash
python3 -m pytest -q
```

`pytest.ini` sets `--import-mode=importlib` and `testpaths = .`, so a bare `pytest`
collects the whole estate. To narrow:

```bash
python3 -m pytest mem20agentz -q
```

The canonical runner is `mem20verify tests`, which additionally honours per-package
virtualenvs and a per-package timeout.

A bare repo-wide run collects the whole estate (921 test files), so narrow to the
package you touched for a quick check; a bare run is not a smoke test.

---

## Repository layout

```
mem20/
├── memory_engine/        # durable memory: ledger, vectors, API
├── memory.py             # root memory engine (imports procedural.py at module scope)
├── procedural.py         # procedural memory companion to memory.py
├── mcp/                  # MCP server — a SCRIPT DIR, not a package
│   ├── mcp_server.py     # entry point (from server import main)
│   ├── server.py         # JSON-RPC dispatch, health endpoint
│   └── tools/            # 148 modules; 602 tools across 147 domains
├── mem20*/               # 80 top-level directories, 74 with a pyproject.toml
├── benchmarks/
│   └── corpora/          # v2 (2,000 records) and v3 (122,178 records)
├── toolchest/            # tool inventory + status registry
├── .sitemap/sitemap.json # generated estate map (192 subsystems, 2026-11-21 snapshot)
├── braid/                # braid bridge
├── gateway/              # API gateway
├── docs/                 # audits, ops notes, GTM material
├── tests/                # root scratch tests
├── requirements.txt
├── pyproject.toml
└── install.sh
```

---

## Tool inventory and status

`toolchest/` maintains a registry of every tool and subsystem with a `runtime_status`:

The committed `toolchest/inventory.json` is a snapshot generated 2026-11-29, before
the current 602-tool surface, so its counts describe that snapshot — refresh it
before quoting them as current:

| Status | Count | Meaning |
|---|---|---|
| `ok` | 575 | Installed and importable in the interpreter that ran `refresh` |
| `degraded` | 66 | Not pip-installed in the interpreter that ran `refresh` |
| **Total** | **641** | 546 MCP + 26 CLI + 69 subsystem entries |

`degraded` is an **install-state** verdict, not a code-quality one: it means the
distribution is not visible to the interpreter that ran `refresh`. Install the
estate into that interpreter so the registry and the environment agree, then
rebuild the registry:

```bash
make install-estate            # pip install -e --no-deps every mem20* project
python3 -m toolchest refresh   # rebuild toolchest/inventory.json
```

`refresh` honours `MEM20_ROOT` and otherwise discovers the checkout from
the toolchest source location — it no longer hardcodes `/opt/mem20` (issue #228).

Query the registry:

```bash
cd toolchest && PYTHONPATH=src python3 -m toolchest stats
cd toolchest && PYTHONPATH=src python3 -m toolchest list --category games-3d
cd toolchest && PYTHONPATH=src python3 -m toolchest show mem20agentz
```

---

## Benchmarks

**Goal: 93 overall on every memory benchmark, with 75 as the first milestone.**
Only real, measured scores are published as scores — simulated or inferred figures
are labelled as such and never presented as measured results. The corpora below are
mem20's own, so their numbers are not comparable to competitor benchmarks run on
different corpora and metrics; keep that caveat attached to any quoted number.

```bash
# v2 — 2,000 records, published 7-mode table
bash benchmarks/run-7modes.sh
python3 benchmarks/score_mode.py
python3 benchmarks/render_latest_md.py --check   # drift gate

# v3 — 122,178 records, 600 probes
python benchmarks/v3/build_corpus_v3.py --per-category 30000 --out benchmarks/corpora/v3
python benchmarks/v3/validate_corpus_v3.py benchmarks/corpora/v3
python benchmarks/v3/load_corpus_v3.py benchmarks/corpora/v3 --mode ledger --store "$HOME/.mem20/v3-store" --rebuild
```

v2 is designed so every non-control probe has its gold record in the corpus and does not
leak its own answer; the `unanswerable` kind is a control that must score 0.000, and
contamination must stay 0.0.

---

## Contributing

See `CONTRIBUTING.md`. The short version:

```bash
python3 -m compileall -q <touched paths>
python3 -m pytest <package> -q
```

Both must be clean before a PR. Do not commit `build/`, `__pycache__/`, `node_modules/`,
model caches, or runtime state.

---

## License

Apache License 2.0 — see `LICENSE`.

Core Edition (focused, memory-engine-only product, currently 0.2.0, not on PyPI
until 4.0): https://github.com/bythewayz66-glitch/mem20-ce
