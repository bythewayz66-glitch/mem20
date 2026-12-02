# mem20dynamicnarrativeenginez — Dynamic Narrative Engine

First-class mem20 subsystem for dynamic narrative engines (story graph, branching choices, state tracking) with **6 peers**, SQLite WAL runtime, CLI, JSON HTTP API, served web cockpit, docs/app monitor, and real MCP tools. Core API preserved.

Absorbed into the Creative Corps (`mem20ccorpz`) in Wave 2, Dec 2 2026.
The original at `candy/absorbed/mem20enginez__mem20dynamicnarrativeenginez/`
was removed; this directory is the one copy. The plain name still
resolves via the absorbed finder + `.mem20-absorbed-map.json`, which
now points at this home.

## Peers (6)
`mem20eventstreamsuperhighwayz`, `mem20communitychallengeenginez`, `mem20rewardforgez`, `mem20mixedinitiativefocusenginez`, `mem20capabilitymarketplacez`, `mem20simz`.

## Python API (runnable)
```python
from mem20ccorpz.members.mem20dynamicnarrativeenginez.domain import create_story, add_node, choose, current_text, narrative_state, narrative_report, probe
s=create_story("a"); add_node(s,"a","hi",[{"label":"go","target":"b"}]); add_node(s,"b","end")
choose(s,0); print(current_text(s))  # end
print(narrative_state(s)["visited"])  # 1
r=narrative_report(); print(r["ok"], len(r["peers"]))  # True 6
print(probe()["ok"])  # True
```

## CLI (runnable)
```bash
cd /opt/mem20
PYTHONPATH=/opt/mem20 /opt/mem20/.venv/bin/python -m mem20ccorpz.members.mem20dynamicnarrativeenginez --help
PYTHONPATH=/opt/mem20 /opt/mem20/.venv/bin/python -m mem20ccorpz.members.mem20dynamicnarrativeenginez status
PYTHONPATH=/opt/mem20 /opt/mem20/.venv/bin/python -m mem20ccorpz.members.mem20dynamicnarrativeenginez doctor
PYTHONPATH=/opt/mem20 /opt/mem20/.venv/bin/python -m mem20ccorpz.members.mem20dynamicnarrativeenginez serve --port 8802
```

## HTTP API & web/docs
`GET/POST /api/status`, `/api/doctor`, `POST /api/simulate`, `GET /api/events|health`. Cockpit `/`. docs/app `docs/app/dynamicnarrativeenginez/index.html` (no Vite edits).

## MCP & registration
`DynamicNarrativeEngineToolsMixin` in `mcp/server.py` (the tools
module now loads the domain from this Corps home). The gateway
`SUBSYSTEMS` list holds hosts only — no per-member gateway entry.

## Tests & conformance
```bash
PYTHONPATH=/opt/mem20 /opt/mem20/.venv/bin/python -m pytest mem20ccorpz/mem20ccorpz/members/mem20dynamicnarrativeenginez/tests -q --noconftest -p no:cacheprovider
PYTHONPATH=/opt/mem20 /opt/mem20/.venv/bin/python scripts/renovation/conformance.py mem20dynamicnarrativeenginez
```
Target **7/7**.

## Wave 2 fixes (what changed in the move)

- The entry files that belonged to the candy-absorb installer
  (`capability.py`, `installer.py`, `pyproject.toml`) were removed:
  they were installer mechanics, not member content, and are
  superseded by the Corps deploy + the member's own `__main__` CLI.
  The entry `README.md`, `CAPABILITY.json`, `ROADMAP.json`,
  `ROADMAP-COVERAGE.json`, `HANDOFF.md`, `RELEASE-MANIFEST.json`,
  and `docs/PLAN.md` moved with the member.
- The `log_message` no-op in `runtime.py` is removed, not justified:
  the stdlib default logs each request to stderr, which is the real
  access log for a live service.
- The tests now import the member's own domain from the Corps home
  (`mem20ccorpz.members.mem20dynamicnarrativeenginez.domain`).
  Before the move they imported the plain name through the absorbed
  finder — the domain was tested, but through the old home. It is
  now tested at its one copy.
