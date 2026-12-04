# mem20retrycircuitbreakerz

Retry circuit breaker for Teamz job stages. Dreamz invention
`retry-circuit-breaker` (dream-20261204-035002-cfff01).

## The problem it solves

The stage `design` of job `job-dreamwork-jobstatesnapshotcapturer` failed
three consecutive times while the runner blindly retried it: nothing in the
estate distinguished a transient failure from a persistent one, so the job
looped forever. This subsystem is the missing gate.

## What it does

- Listens for stage-failure events (via MCP tools or the CLI) and keeps a
  **sliding window** of failures per `(job, stage)`.
- After a configurable threshold (default **3 failures in 10 minutes**) it
  **trips**: it appends an `intervention-required` event to the orchestration
  log and **halts further retries** for that `(job, stage)`.
- The breaker stays open until a human **resets** it. A later success clears
  the failure window (the threshold counts *consecutive* failures) but never
  closes an open breaker.
- State is persisted as JSON (`~/.mem20/retrycircuitbreakerz/state.json`,
  atomic write) so trips survive restarts; events are appended as JSON lines
  to `events.jsonl` in the same directory. Paths can be overridden with
  `MEM20_RETRY_BREAKER_STATE_PATH` / `MEM20_RETRY_BREAKER_EVENTS_PATH`.

This is deliberately different from `mem20faultcontainmentcellsz`, whose
breaker guards calls to a *dependency* (fail-fast around a call). This one
guards *retries of a job stage* — a different key, a different trip signal,
and a manual reset instead of a cooldown probe.

## CLI

```sh
mem20-retry-circuit-breaker record-failure --job job-1 --stage design --error "boom"
mem20-retry-circuit-breaker should-retry --job job-1 --stage design   # exit 0 = retry, exit 3 = halted
mem20-retry-circuit-breaker state --job job-1 --stage design
mem20-retry-circuit-breaker reset --job job-1 --stage design --reason "fixed upstream"
mem20-retry-circuit-breaker status
mem20-retry-circuit-breaker events --limit 20
```

## MCP tools

`mcp/tools/mem20retrycircuitbreakerz_tools.py` exposes the mixin
`RetryCircuitBreakerzToolsMixin` with tools
`retrycircuitbreakerz_record_failure`,
`retrycircuitbreakerz_record_success`,
`retrycircuitbreakerz_should_retry`, `retrycircuitbreakerz_state`,
`retrycircuitbreakerz_reset`, and `retrycircuitbreakerz_status`.

Wiring (one line in `mcp/server.py`, `_MIXIN_SPECS`):

```python
["tools.mem20retrycircuitbreakerz_tools", "RetryCircuitBreakerzToolsMixin"],
```

plus the mixin name in the `Mem20MCPServer` base-class list in the same
file. The wiring is intentionally **not** applied in this change: shared
registry edits belong to the release that turns the tools on.

## Tests

```sh
python -m pytest   # from mem20retrycircuitbreakerz/
```

Covers trip/reset behaviour, window sliding, per-key isolation, success
clearing the window, persistence across instances, event emission, and the
CLI exit codes.
