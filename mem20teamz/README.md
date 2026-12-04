# mem20teamz — humans and AI agents side by side

Group chat rooms with a shared transcript. `@mentions` wake named
profiles; unnamed requests parse into plans and route. Memory persists
per room. The studio exports transcripts to deliverables. Cleanroom
original: no Teamily code, markup, assets, or marks.

## Tests

```bash
python -m pytest tests -v   # from this directory
python -m pytest mem20teamz  # from /opt/mem20
```

## Stage-failure state capturer

A stage that fails repeatedly without capturing why gives the next retry no
more information than the last one. `mem20teamz.stage_failure` wraps one
stage command; on a non-zero exit it captures the immediate context of the
stage runner — redacted environment, live process list, resource usage, and
the matching entry from the Teamz runner state file — tags it with the job
and stage ids, and stores it as JSON under a `.snapshots` directory. It
then exits with the stage's original exit code. A passing stage produces
no snapshot.

```bash
python -m mem20teamz.stage_failure --job-id <job> --stage-id <stage> \
    --snapshots-dir .snapshots -- <stage command...>
```

The job/stage ids may also come from `MEM20TEAMZ_JOB_ID` /
`MEM20TEAMZ_STAGE_ID`. The runner state file defaults to
`/var/lib/teamz-runner/state.json` (`--runner-state` overrides it). The
module also exports `register()`, which returns the MCP tool descriptor
for `capture_stage_failure_snapshot` so an MCP surface can wire the same
capture in without the wrapper.
