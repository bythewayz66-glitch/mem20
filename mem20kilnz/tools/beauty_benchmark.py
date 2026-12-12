#!/usr/bin/env python3
"""Beauty benchmark (v4.5 slice 8): beauty as a tracked number.

Runs the fixed brief set (mem20kilnz/beauty_briefs.json) through the
beauty loop — build, critique, apply named fixes, re-critique,
present, compare — and reports before/after beauty_score, components
and defects per brief, plus the fuel_barrel ZCorpse-style prop A/B
(old pipeline: plain build; new pipeline: beauty loop) with
side-by-side sheets.

Meshy comparison is NOT run: no Meshy API access or weights exist in
this repo, and competitor numbers are never fabricated. When access
exists, the same briefs + beauty_critique reference views score the
competitor output blind.

Run from the repository root:

    python3 mem20kilnz/tools/beauty_benchmark.py [--json] [--sheets DIR]
"""

from __future__ import annotations

import argparse
import json
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from mem20kilnz import beauty  # noqa: E402
from mem20kilnz.rpc import Kiln  # noqa: E402


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--json", action="store_true", help="JSON report")
    parser.add_argument("--sheets", default=None,
                        help="directory for before/after/A-B sheets "
                             "(default: a temp dir, path reported)")
    args = parser.parse_args()

    sheets = args.sheets or tempfile.mkdtemp(prefix="kilnz-beauty-")
    Path(sheets).mkdir(parents=True, exist_ok=True)
    briefs = beauty.load_briefs()
    results = []
    with Kiln() as kiln:
        for brief in briefs:
            results.append(beauty.run_brief(kiln, brief, sheet_dir=sheets))

    ab = next((r for r in results if r["brief"] == "fuel_barrel"), None)
    report = {
        "schema": "kilnz-beauty-benchmark/1",
        "briefs": results,
        "mean_score_before": sum(r["before"]["score"] for r in results) / len(results),
        "mean_score_after": sum(r["after"]["score"] for r in results) / len(results),
        "zcorpse_ab": {
            "asset": "fuel_barrel brief built in-repo (single cylinder prop, "
                     "0.6x0.9x0.6, red painted metal) — a ZCorpse-style prop, "
                     "not a shipped ZCorpse asset",
            "old_pipeline": "plain build, no bevel/UV/wear",
            "new_pipeline": "beauty loop: bevel -> uv_box -> beauty_wear -> "
                            "re-critique, studio-rig presentation",
            "score_before": ab["before"]["score"] if ab else None,
            "score_after": ab["after"]["score"] if ab else None,
            "ab_sheet": str(Path(sheets) / "fuel_barrel_ab.png"),
        },
        "meshy_comparison": "not run: no Meshy API access or weights in this "
                            "repo; competitor numbers are never fabricated",
        "sheets_dir": sheets,
    }
    if args.json:
        print(json.dumps(report, indent=2))
    else:
        for r in results:
            print(f"{r['brief']:16s} {r['before']['score']:.3f} -> "
                  f"{r['after']['score']:.3f}  (delta {r['score_delta']:+.3f})  "
                  f"defects {len(r['before']['defects'])} -> "
                  f"{len(r['after']['defects'])}")
        print(f"{'MEAN':16s} {report['mean_score_before']:.3f} -> "
              f"{report['mean_score_after']:.3f}")
        print(f"ZCorpse A/B sheet: {report['zcorpse_ab']['ab_sheet']}")
        print(f"Meshy: {report['meshy_comparison']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
