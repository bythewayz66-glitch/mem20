"""The beauty loop driver (v4.5 slice 8).

Encodes the axolotl method as a repeatable pipeline an agent runs
without a human in the loop:

    brief (reference/observations/palette)
      -> build
      -> beauty_critique        (named defects, measured score)
      -> apply named fixes      (bevel hard edges, uv_box,
                                 beauty_wear, palette finish)
      -> beauty_critique again  (small named iteration, delta)
      -> beauty_present         (fixed-rig sheet)
      -> beauty_compare         (side-by-side verdict)

Every number comes from the engine ops; this module only sequences
them and reports what they measured. Fixes are applied only for
defects the critique actually named, and a fix that fails is
reported with its reason, never silently skipped.
"""

from __future__ import annotations

import json
from pathlib import Path
from typing import Any

from .errors import OpFailed
from .rpc import Kiln

BRIEFS_PATH = Path(__file__).with_name("beauty_briefs.json")


def load_briefs() -> list[dict[str, Any]]:
    """The fixed brief set the beauty benchmark tracks."""
    data = json.loads(BRIEFS_PATH.read_text(encoding="utf-8"))
    return data["briefs"]


def _mesh_nodes(kiln: Kiln) -> list[str]:
    return [n["name"] for n in kiln.call("list", {}).get("nodes", [])
            if n.get("type") == "mesh"]


def build_brief(kiln: Kiln, brief: dict[str, Any]) -> None:
    kiln.reset()
    for op in brief["ops"]:
        kiln.op(op)


def critique(kiln: Kiln, brief: dict[str, Any], iteration: str) -> dict[str, Any]:
    return kiln.op({
        "op": "beauty_critique",
        "iteration": iteration,
        "brief": {
            "observations": brief.get("observations", {}),
            "palette": brief.get("palette", []),
            "symmetry": brief.get("symmetry", ""),
            "reference": brief.get("reference", {}),
        },
    })["data"]


def apply_named_fixes(kiln: Kiln, brief: dict[str, Any],
                      before: dict[str, Any]) -> list[dict[str, Any]]:
    """Apply the fixes the critique named, in dependency order.

    Bevel before UVs (bevel rewrites topology), UVs before wear
    (wear bakes through them). Each step reports applied/failed with
    the engine's own message.
    """
    defect_names = {d["name"].split(":")[0] for d in before.get("defects", [])}
    steps: list[dict[str, Any]] = []
    nodes = _mesh_nodes(kiln)

    if "sharp_edge_fraction_high" in defect_names:
        for name in nodes:
            try:
                kiln.op({"op": "select", "target": name})
                kiln.op({"op": "bevel", "region": "all", "amount": 0.03})
                steps.append({"fix": "bevel", "target": name, "applied": True})
            except OpFailed as exc:
                steps.append({"fix": "bevel", "target": name,
                              "applied": False, "reason": str(exc)})

    if defect_names & {"flat_surface_no_base_texture", "surface_richness_low"}:
        wear = dict(brief.get("wear", {}))
        for name in nodes:
            try:
                kiln.op({"op": "uv_box", "target": name})
                data = kiln.op({"op": "beauty_wear", "target": name,
                                "size": 256, **wear})["data"]
                steps.append({"fix": "beauty_wear", "target": name,
                              "applied": True,
                              "edge_luminance_contrast":
                                  data["edge_vs_face"]["luminance_contrast"],
                              "base_stddev": data["after"]["base_stddev"]})
            except OpFailed as exc:
                steps.append({"fix": "beauty_wear", "target": name,
                              "applied": False, "reason": str(exc)})
    return steps


def run_brief(kiln: Kiln, brief: dict[str, Any],
              sheet_dir: str | None = None) -> dict[str, Any]:
    """Build one brief, critique, fix, re-critique, present, compare."""
    build_brief(kiln, brief)
    before = critique(kiln, brief, "before")
    before_sheet = None
    if sheet_dir:
        before_sheet = str(Path(sheet_dir) / f"{brief['name']}_before.png")
        kiln.op({"op": "beauty_present", "path": before_sheet,
                 "mode": "contact_sheet", "rig": "studio", "cell": 192})
    steps = apply_named_fixes(kiln, brief, before)
    after = critique(kiln, brief, "after")
    after_sheet = None
    verdict = None
    if sheet_dir:
        after_sheet = str(Path(sheet_dir) / f"{brief['name']}_after.png")
        kiln.op({"op": "beauty_present", "path": after_sheet,
                 "mode": "contact_sheet", "rig": "studio", "cell": 192})
        verdict = kiln.op({
            "op": "beauty_compare",
            "a_record": before["record_index"],
            "b_record": after["record_index"],
            "a_path": before_sheet,
            "b_path": after_sheet,
            "sheet": str(Path(sheet_dir) / f"{brief['name']}_ab.png"),
        })["data"]
    return {
        "brief": brief["name"],
        "description": brief.get("description", ""),
        "before": {"score": before["beauty_score"],
                   "components": before["components"],
                   "defects": [d["name"] for d in before["defects"]]},
        "fixes": steps,
        "after": {"score": after["beauty_score"],
                  "components": after["components"],
                  "defects": [d["name"] for d in after["defects"]]},
        "score_delta": after["beauty_score"] - before["beauty_score"],
        "before_sheet": before_sheet,
        "after_sheet": after_sheet,
        "verdict": verdict,
    }
