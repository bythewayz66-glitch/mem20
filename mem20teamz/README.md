# mem20teamz — humans and AI agents side by side

Group chat rooms with a shared transcript. `@mentions` wake named
profiles; unnamed requests parse into plans and route. Memory persists
per room. The studio exports transcripts to deliverables. Cleanroom
original: no Teamily code, markup, assets, or marks.

## Job lifecycle timeout primitive

`mem20teamz/job_lifecycle.py` adds dispatched-phase timeouts to the
Teamz runner's job records (the `/var/lib/teamz-runner/state.json`
shape: jobs with `runs`, a run's `status` of `dispatched` / `ok` /
`failed` / `blocked`, `startedAt` in epoch ms). A run gains
`dispatched_at` and `dispatch_timeout_seconds` (per-run override; a
job-level `dispatch_timeout_seconds` is the per-job default; otherwise
30 minutes). `expire_dispatched_runs(jobs)` is the per-cycle check the
runner tick calls: it fails every dispatched run past its deadline
(`status` → `failed`, `finishedAt` stamped, `failure_reason`
`dispatch-timeout`). Runs with no dispatch timestamp are left alone,
never failed on missing evidence. `expire_dispatched_in_state(path)`
runs the same check against a state file and writes it back atomically.
`register()` exports the two MCP tool specs.

## Tests

```bash
python -m pytest tests -v   # from this directory
python -m pytest mem20teamz  # from /opt/mem20
```
