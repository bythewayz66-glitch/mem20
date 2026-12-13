#!/usr/bin/env python3
"""Execute every workflow in usage.json against the built engine.

Jesse, Dec 12, 2026: instructions are machine-readable only, and every
step is actually run and verified — no untested instructions.
Usage: python3 tools/verify_usage.py [kiln-binary]
"""
import json
import sys
from pathlib import Path

KILNZ = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(KILNZ))
from mem20kilnz.rpc import Kiln  # noqa: E402
from mem20kilnz.errors import OpFailed  # noqa: E402


def main():
    binary = sys.argv[1] if len(sys.argv) > 1 else str(KILNZ / "engine/kiln")
    usage = json.loads((KILNZ / "usage.json").read_text(encoding="utf-8"))
    failures = []
    executed = 0
    for wf in usage["workflows"]:
        kiln = Kiln(binary)
        try:
            for i, step in enumerate(wf["steps"]):
                executed += 1
                try:
                    result = kiln.op(step["call"])
                    ok, data, error = True, result.get("data", {}), ""
                except OpFailed as exc:
                    ok, data, error = False, {}, str(exc)
                if ok != step["expect_ok"]:
                    failures.append("%s step %d %s: ok=%s expected %s (%s)"
                                    % (wf["id"], i, step["call"]["op"], ok,
                                       step["expect_ok"], error))
                for key in step.get("expect_data_keys", []):
                    if key not in data:
                        failures.append("%s step %d: missing data key %s"
                                        % (wf["id"], i, key))
                needle = step.get("expect_error_contains")
                if needle and needle not in error:
                    failures.append("%s step %d: error %r lacks %r"
                                    % (wf["id"], i, error, needle))
        finally:
            kiln.close()
    print("usage workflows executed: %d steps, %d failures"
          % (executed, len(failures)))
    for f in failures:
        print("FAIL", f)
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
