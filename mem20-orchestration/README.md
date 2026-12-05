# mem20-orchestration

Blender operator orchestration for the mem20 estate.

A wrong `bpy.ops` name is a runtime `AttributeError` deep inside a live Blender
session, usually minutes after a long build has already started. This tool
validates an entire op sequence against the real captured catalog first, so the
mistake becomes an immediate, specific report.

## The catalog

`mem20_orchestration/data/blender_ops.json` is the genuine `bpy.ops` surface captured from
**Blender 5.2.0 LTS**: 2 498 operators across 77 modules. `Catalog.exists()` is
a fact about Blender, not a guess. Tests assert the module counts sum to the
declared total, so a truncated or corrupted catalog fails the suite rather
than silently validating bad plans.

## Install

```bash
python3 -m pip install -e /opt/mem20/mem20-orchestration
```

## Use

```bash
# what the catalog contains
mem20-orchestration ops
mem20-orchestration modules

# find and inspect operators
mem20-orchestration ops --search cube_add
mem20-orchestration ops --module mesh
mem20-orchestration ops --show bpy.ops.mesh.primitive_cube_add

# validate a sequence before it reaches Blender
mem20-orchestration new-plan \
    bpy.ops.mesh.primitive_cube_add \
    bpy.ops.mesh.primitive_uv_sphere_add \
    --out plan.json
mem20-orchestration validate plan.json
```

Add `--json` to any subcommand for machine-readable output.

## What validation catches

| Input | Result |
|---|---|
| `bpy.ops.mesh.primitive_cube_add` | valid |
| `bpy.ops.mesh.not_a_real_op` | error: unknown operator |
| `bpy.ops.totallyfake.thing` | error: names the non-existent module |
| `mesh.primitive_cube_add` | error: missing `bpy.ops.` prefix |
| `{"params": {}}` | error: step has no op name |
| the same op twice | warning: repeated ops can be non-idempotent |

Findings carry the step index, so a failure points at the exact entry in the
plan rather than "something went wrong".

## Plan format

Either a bare JSON list of op names:

```json
["bpy.ops.mesh.primitive_cube_add", {"op": "bpy.ops.object.select_all"}]
```

or an object with a `steps` list, which is what `new-plan` writes:

```json
{ "blender_version": "5.2.0 LTS", "steps": ["bpy.ops.mesh.primitive_cube_add"] }
```

Steps may be plain strings or objects with an `op`, `name`, or `operator` key.

## Runner-gone event hook

When a runner process dies unexpectedly, its dispatched jobs sit orphaned
until a sweep notices. `mem20_orchestration/runner_events.py` closes that
gap at the source: registration carries a PID and a heartbeat key, and a
watcher checks registered runners for death — dead PID on this host
(`os.kill(pid, 0)`), stale heartbeat for a remote or PID-less runner — then
emits a `runner-gone` event and cleans up that runner's dispatched jobs in
the Teamz runner state file (status `dispatched` → `failed`, with an
`orphaned` error naming the runner). Each gone runner is handled exactly
once: the event is emitted, its jobs are cleaned up, and the record is
deregistered.

```bash
# the fleet manager registers a runner when it spawns one
mem20-orchestration runner-gone register teamz-runner --pid 12345
# ...and heartbeats on each tick (key issued at registration)
mem20-orchestration runner-gone heartbeat teamz-runner --key <key>
# ...and records each dispatch, so cleanup knows the runner's jobs
mem20-orchestration runner-gone assign teamz-runner job-123

# one watcher pass (or `watch` to loop every 30s)
mem20-orchestration runner-gone check \
    --state /var/lib/teamz-runner/state.json
```

Defaults: registry `~/.local/share/mem20-orchestration/runners.json`,
events `~/.local/share/mem20-orchestration/runner-gone-events.jsonl`,
heartbeat timeout 120s. Without `--state` the event is still emitted but
records that cleanup was skipped. `register()` in the same module returns
MCP tool descriptors (`runner_register`, `runner_heartbeat`,
`runner_check_gone`) for a host to wire into its server; the fleet manager
still has to call register/heartbeat — until it does, a runner has no
record here and the watcher cannot see it.

This is the event hook only: it does not sweep for stale jobs on a timer
and does not decide retries. Linux has no per-PID death event a bystander
can subscribe to, so periodic PID liveness checking is the mechanism —
not kqueue/inotify semantics.

## Exit codes

`0` valid · `1` plan invalid · `2` the check could not run

## Limits

- Validation checks operator **existence and shape only**. It does not know
  whether a given op will succeed against the current scene, selection, or
  mode; that still requires Blender.
- The catalog is pinned to Blender 5.2.0 LTS. Ops added or removed in another
  version will validate against the wrong surface. Regenerate the JSON from
  your target Blender before relying on it.
- This does not execute operators. Running them is Blender's job, via the
  Blender MCP tools.

## Verification

```
$ python -m pytest -q
69 passed
```
