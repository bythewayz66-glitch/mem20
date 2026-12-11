#!/usr/bin/env python3
"""P16 agent-only acceptance floor.

Jesse redefined P16 on Dec 11, 2026: the eight MSPaint-floor criteria
from PROPOSAL.md section 5 are judged by an agent working through the
protocol, not by a human at a canvas.  This harness is that judge.  It
drives the real kiln binary through the same JSON-RPC surface an agent
uses, counts every interaction it makes, and reports each criterion
separately with measured evidence.  A criterion that fails is reported
as failing; there is no aggregate score to hide behind.

Run from the repository root:

    python3 mem20kilnz/tools/p16_acceptance.py [--json]

Exit status is 0 only when all eight criteria pass.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import re
import struct
import sys
import tempfile
import time
import zlib
from pathlib import Path
from typing import Any, Callable

ROOT = Path(__file__).resolve().parents[1]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from mem20kilnz.errors import OpFailed  # noqa: E402
from mem20kilnz.rpc import Kiln  # noqa: E402

BANNED_DEFAULT_WORDS = ("modifier", "vertex", "vertices", "uv", "uvs")
JARGON_WORDS = BANNED_DEFAULT_WORDS + (
    "dispatcher", "topology", "manifold", "shader", "mesh", "node",
)


class Agent:
    """One agent session, counting every protocol interaction."""

    def __init__(self, binary: str | None = None):
        self.kiln = Kiln(binary) if binary else Kiln()
        self.interactions: list[str] = []

    def __enter__(self) -> "Agent":
        return self

    def __exit__(self, *exc: Any) -> None:
        self.kiln.close()

    def op(self, op: dict[str, Any]) -> dict[str, Any]:
        self.interactions.append(str(op.get("op", "?")))
        return self.kiln.op(op)

    def try_op(self, op: dict[str, Any]) -> dict[str, Any]:
        self.interactions.append(str(op.get("op", "?")))
        return self.kiln.try_op(op)

    def export(self, path: Path) -> dict[str, Any]:
        self.interactions.append("export")
        return self.kiln.export(str(path))

    def render(self, path: Path, width: int = 160, height: int = 120) -> dict[str, Any]:
        self.interactions.append("render")
        return self.kiln.render(str(path), width=width, height=height)

    def save(self, path: Path) -> dict[str, Any]:
        self.interactions.append("save")
        return self.kiln.save(str(path))

    def open(self, path: Path) -> dict[str, Any]:
        self.interactions.append("open")
        return self.kiln.open(str(path))


def _result(number: int, original: str, translation: str, passed: bool,
            evidence: dict[str, Any]) -> dict[str, Any]:
    return {
        "criterion": number,
        "original": original,
        "agent_translation": translation,
        "passed": bool(passed),
        "evidence": evidence,
    }


def _sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def _strings(value: Any) -> list[str]:
    if isinstance(value, str):
        return [value]
    if isinstance(value, dict):
        out: list[str] = []
        for item in value.values():
            out.extend(_strings(item))
        return out
    if isinstance(value, list):
        out = []
        for item in value:
            out.extend(_strings(item))
        return out
    return []


def _banned_hits(texts: list[str], words: tuple[str, ...]) -> list[str]:
    hits = []
    for text in texts:
        low = text.lower()
        for word in words:
            if re.search(r"\b" + re.escape(word) + r"\b", low):
                hits.append(word)
    return sorted(set(hits))


def _sentence_count(text: str) -> int:
    return len(re.findall(r"[.!?](?:\s|$)", text.strip()))


def _decode_png_rgba(path: Path) -> tuple[int, int, bytearray]:
    raw = path.read_bytes()
    if raw[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG")
    pos = 8
    width = height = bit_depth = color_type = None
    idat = b""
    while pos < len(raw):
        length = struct.unpack(">I", raw[pos:pos + 4])[0]
        kind = raw[pos + 4:pos + 8]
        data = raw[pos + 8:pos + 8 + length]
        if kind == b"IHDR":
            width, height, bit_depth, color_type = struct.unpack(">IIBB", data[:10])
        elif kind == b"IDAT":
            idat += data
        elif kind == b"IEND":
            break
        pos += 12 + length
    if width is None or height is None or bit_depth != 8 or color_type != 6:
        raise ValueError(f"unsupported PNG {(width, height, bit_depth, color_type)}")
    data = zlib.decompress(idat)
    stride = width * 4
    pixels = bytearray()
    previous = bytearray(stride)
    offset = 0
    for _ in range(height):
        filter_type = data[offset]
        offset += 1
        line = bytearray(data[offset:offset + stride])
        offset += stride
        if filter_type == 1:
            for i in range(4, stride):
                line[i] = (line[i] + line[i - 4]) & 255
        elif filter_type == 2:
            for i in range(stride):
                line[i] = (line[i] + previous[i]) & 255
        elif filter_type == 3:
            for i in range(stride):
                left = line[i - 4] if i >= 4 else 0
                line[i] = (line[i] + ((left + previous[i]) >> 1)) & 255
        elif filter_type == 4:
            for i in range(stride):
                left = line[i - 4] if i >= 4 else 0
                up = previous[i]
                upper_left = previous[i - 4] if i >= 4 else 0
                pa = abs(up - upper_left)
                pb = abs(left - upper_left)
                pc = abs(left + up - 2 * upper_left)
                predictor = left if pa <= pb and pa <= pc else up if pb <= pc else upper_left
                line[i] = (line[i] + predictor) & 255
        elif filter_type != 0:
            raise ValueError(f"unknown PNG filter {filter_type}")
        pixels += line
        previous = line
    return width, height, pixels


def criterion_1(binary: str | None, work: Path) -> dict[str, Any]:
    started = time.monotonic()
    with Agent(binary) as agent:
        built = agent.op({"op": "ux_prompt_to_asset", "brief": "a red cube"})
        out = work / "criterion1.glb"
        exported = agent.export(out)
        interactions = list(agent.interactions)
    data = out.read_bytes() if out.exists() else b""
    passed = (
        len(interactions) < 5
        and data[:4] == b"glTF"
        and len(data) > 100
        and built["data"]["result"]["triangles"] == 12
        and exported.get("meshes", 0) >= 1
    )
    return _result(
        1,
        "Blank canvas -> finished exported asset in under 5 interactions.",
        "A blank agent session reaches a finished GLB in fewer than five "
        "counted protocol interactions.",
        passed,
        {
            "interactions": interactions,
            "interaction_count": len(interactions),
            "seconds": round(time.monotonic() - started, 3),
            "glb_bytes": len(data),
            "glb_magic": data[:4].decode("ascii", "replace"),
            "result": built["data"]["result"],
        },
    )


def criterion_2(binary: str | None, work: Path) -> dict[str, Any]:
    del work
    with Agent(binary) as agent:
        built = agent.op({"op": "ux_prompt_to_asset", "brief": "a red cube"})
        summary = agent.op({"op": "ux_progressive"})
        assumptions = agent.op(
            {"op": "ux_assumption_prompt", "brief": "a red cube"})
        failure = agent.op({
            "op": "ux_plain_errors",
            "action": "try",
            "try_op": {"op": "select", "target": "Nope"},
        })
    # The default path is what the agent is shown without asking for
    # depth: messages, summaries, assumption questions and plain errors.
    shown = [
        built["message"],
        built["data"]["result"]["summary"],
        summary["message"],
        *summary["data"]["lines"],
        *[p["question"] for p in assumptions["data"]["prompts"]],
        failure["message"],
        failure["data"]["result"]["plain"],
        failure["data"]["result"]["fix"],
    ]
    hits = _banned_hits(shown, BANNED_DEFAULT_WORDS)
    return _result(
        2,
        "Zero vocabulary required. No \"modifier\", \"vertex\", \"UV\" in "
        "any default path.",
        "The brief and every default-path message shown to the agent avoid "
        "the three named vocabulary words; depth remains available only "
        "when explicitly requested.",
        not hits,
        {"shown": shown, "banned_hits": hits},
    )


def criterion_3(binary: str | None, work: Path) -> dict[str, Any]:
    with Agent(binary) as agent:
        built = agent.op({
            "op": "ux_prompt_to_asset",
            "brief": "a red cube next to a blue sphere",
        })
        image = work / "criterion3.png"
        agent.render(image)
        interactions = list(agent.interactions)
    width, height, pixels = _decode_png_rgba(image)
    colors = {
        tuple(pixels[i:i + 3]) for i in range(0, len(pixels), 4)
    }
    red_pixels = sum(
        1 for i in range(0, len(pixels), 4)
        if pixels[i] > 100 and pixels[i] > pixels[i + 1] + 30
        and pixels[i] > pixels[i + 2] + 30
    )
    blue_pixels = sum(
        1 for i in range(0, len(pixels), 4)
        if pixels[i + 2] > 80 and pixels[i + 2] > pixels[i] + 20
    )
    result = built["data"]["result"]
    passed = (
        interactions == ["ux_prompt_to_asset", "render"]
        and result["summary"]
        and len(colors) > 4
        and red_pixels > 20
        and blue_pixels > 20
    )
    return _result(
        3,
        "One prompt box that accepts a description and returns a visible "
        "result.",
        "One English brief through ux_prompt_to_asset returns one named "
        "result, and the next interaction renders a non-blank preview in "
        "which both described colours are measurably present.",
        passed,
        {
            "interactions": interactions,
            "result": result,
            "nodes_added": built["data"]["nodes_added"],
            "render": {
                "width": width,
                "height": height,
                "distinct_rgb": len(colors),
                "red_dominant_pixels": red_pixels,
                "blue_dominant_pixels": blue_pixels,
            },
        },
    )


def criterion_4(binary: str | None, work: Path) -> dict[str, Any]:
    del work
    samples: list[dict[str, Any]] = []
    with Agent(binary) as agent:
        catalog = agent.op({"op": "ux_plain_errors", "action": "catalog"})
        for pattern in catalog["data"]["patterns"]:
            samples.append({
                "source": "catalog:" + pattern["match"],
                "plain": pattern["plain"],
                "fix": pattern["fix"],
            })
        live_ops = [
            {"op": "select", "target": "Nope"},
            {"op": "decimat"},
            {"op": "ux_progressive", "action": "detail", "target": "Nope"},
        ]
        # Run this first so the duplicate-name failure below is a real
        # dispatcher failure too.
        agent.op({"op": "sketch_create", "name": "Sketch"})
        live_ops.append({"op": "sketch_create", "name": "Sketch"})
        for op in live_ops:
            explained = agent.op({
                "op": "ux_plain_errors", "action": "try", "try_op": op,
            })["data"]["result"]
            samples.append({
                "source": "live:" + op["op"],
                "plain": explained["plain"],
                "fix": explained["fix"],
                "pattern": explained["pattern"],
            })
        unmatched = agent.op({
            "op": "ux_plain_errors",
            "action": "explain",
            "error": "frobnicate exploded in the vertex modifier UV stage",
        })["data"]["result"]
        samples.append({
            "source": "live:unmatched",
            "plain": unmatched["plain"],
            "fix": unmatched["fix"],
            "pattern": unmatched["pattern"],
        })

    failures = []
    for sample in samples:
        problems = []
        if _sentence_count(sample["plain"]) != 1:
            problems.append("plain is not exactly one sentence")
        if _sentence_count(sample["fix"]) != 1:
            problems.append("fix is not exactly one sentence")
        if re.search(r"\bor\b", sample["fix"], re.IGNORECASE):
            problems.append("fix offers alternatives instead of one action")
        hits = _banned_hits(
            [sample["plain"], sample["fix"]], JARGON_WORDS)
        if hits:
            problems.append("jargon in plain/fix: " + ",".join(hits))
        if problems:
            failures.append({**sample, "problems": problems})
    return _result(
        4,
        "Every failure states the problem in a sentence a 12-year-old "
        "understands, then offers the fix as a single click.",
        "Every catalogued plain-error pattern, representative live "
        "dispatcher failures, and an unmatched failure produce exactly one "
        "plain sentence and exactly one next action (the agent equivalent "
        "of one click), with no modelling jargon in either sentence.",
        not failures,
        {"samples": samples, "failures": failures},
    )


def criterion_5(binary: str | None, work: Path) -> dict[str, Any]:
    with Agent(binary) as agent:
        agent.op({"op": "ux_prompt_to_asset", "brief": "a red cube"})
        summary = agent.op({"op": "ux_progressive"})
        before_detail = list(agent.interactions)
        detail = agent.op({
            "op": "ux_progressive", "action": "detail", "target": "Cube",
        })
        out = work / "criterion5.glb"
        agent.export(out)
        interactions = list(agent.interactions)
    depth = detail["data"]["detail"]
    passed = (
        before_detail == ["ux_prompt_to_asset", "ux_progressive"]
        and interactions[2] == "ux_progressive"
        and depth["vertices"] > 0
        and "has_uvs" in depth
        and out.exists()
    )
    return _result(
        5,
        "Full depth always one step away, never more than one menu away, "
        "and never required to finish.",
        "The default summary finishes the asset without depth; one further "
        "ux_progressive detail interaction reaches the full measured "
        "breakdown.",
        passed,
        {
            "interactions": interactions,
            "summary_lines": summary["data"]["lines"],
            "detail_keys": sorted(depth),
            "detail_vertices": depth.get("vertices"),
            "detail_has_uvs": depth.get("has_uvs"),
        },
    )


def criterion_6(binary: str | None, work: Path) -> dict[str, Any]:
    del work
    narrations: list[list[str]] = []
    with Agent(binary) as agent:
        # Eighty-five mutating interactions deliberately crosses the old
        # 80-snapshot undo cap: "total" must mean all the way back.
        for i in range(85):
            agent.op({
                "op": "create", "primitive": "cube",
                "name": f"Cube{i:02d}",
                "translation": [i * 1.1, 0.5, 0],
            })
        objects_before = agent.op({"op": "ux_progressive"})["data"]["objects"]
        for _ in range(85):
            undone = agent.op({"op": "ux_explain_undo"})["data"]
            narrations.append(undone["undid"])
        objects_after = agent.op({"op": "ux_progressive"})["data"]["objects"]
        try:
            agent.op({"op": "ux_explain_undo"})
            exhausted = False
        except OpFailed:
            exhausted = True
    passed = (
        objects_before == 85
        and objects_after == 0
        and exhausted
        and len(narrations) == 85
        and all(narrations)
        and "Cube84" in " ".join(narrations[0])
        and "Cube00" in " ".join(narrations[-1])
    )
    return _result(
        6,
        "Undo is total and free, and says what it undid in plain words.",
        "Eighty-five mutating agent interactions can all be undone, each "
        "through ux_explain_undo with a plain narration, returning to a "
        "blank scene with nothing left to undo.",
        passed,
        {
            "mutations": 85,
            "objects_before_undo": objects_before,
            "objects_after_undo": objects_after,
            "narrations": len(narrations),
            "first_narration": narrations[0] if narrations else [],
            "last_narration": narrations[-1] if narrations else [],
            "undo_exhausted_at_blank": exhausted,
        },
    )


def criterion_7(binary: str | None, work: Path) -> dict[str, Any]:
    prompt_out = work / "criterion7-prompt.glb"
    explicit_out = work / "criterion7-explicit.glb"
    with Agent(binary) as agent:
        agent.op({"op": "ux_prompt_to_asset", "brief": "a red cube"})
        agent.export(prompt_out)
    with Agent(binary) as agent:
        agent.op({
            "op": "create", "primitive": "cube", "name": "Cube",
            "size": [1, 1, 1], "translation": [0.5, 0.5, 0],
            "albedo": [0.82, 0.18, 0.14],
        })
        agent.export(explicit_out)
    prompt_hash = _sha256(prompt_out)
    explicit_hash = _sha256(explicit_out)
    return _result(
        7,
        "The agent path and the human path produce byte-identical assets "
        "from the same spec. No second-class output.",
        "There is no human path; the two agent entry paths that replace it "
        "-- the English prompt path and the explicit protocol path -- "
        "produce byte-identical GLBs from the same red-cube spec.",
        prompt_hash == explicit_hash,
        {
            "prompt_sha256": prompt_hash,
            "explicit_sha256": explicit_hash,
            "prompt_bytes": prompt_out.stat().st_size,
            "explicit_bytes": explicit_out.stat().st_size,
        },
    )


def criterion_8(binary: str | None, work: Path) -> dict[str, Any]:
    session = work / "criterion8-session.json"
    handed_out = work / "criterion8-handed.glb"
    direct_out = work / "criterion8-direct.glb"
    handed_scene = work / "criterion8-handed-scene.json"
    direct_scene = work / "criterion8-direct-scene.json"

    def begin(agent: Agent) -> None:
        agent.op({"op": "ux_prompt_to_asset", "brief": "a red cube"})
        agent.op({
            "op": "ux_canvas_markers", "action": "add", "target": "Cube",
            "message": "Check this cube.", "severity": "warning",
        })
        agent.op({"op": "select", "target": "Cube"})
        agent.op({"op": "translate", "delta": [0.25, 0, 0]})

    def finish(agent: Agent, glb: Path, scene: Path) -> None:
        agent.op({"op": "translate", "delta": [0.75, 0, 0]})
        agent.export(glb)
        agent.save(scene)

    with Agent(binary) as first:
        begin(first)
        first.save(session)
        first_interactions = list(first.interactions)

    with Agent(binary) as second:
        second.open(session)
        markers = second.op(
            {"op": "ux_canvas_markers", "action": "list"})["data"]
        # Undo must still reach the first agent's work after handoff:
        # this undoes the selection step, then redo restores it before
        # the second agent continues the task.
        undo_result = second.op({"op": "ux_explain_undo"})
        undone = undo_result["data"]
        second.op({"op": "redo"})
        finish(second, handed_out, handed_scene)
        second_interactions = list(second.interactions)

    with Agent(binary) as direct:
        begin(direct)
        finish(direct, direct_out, direct_scene)

    handed_hash = _sha256(handed_out)
    direct_hash = _sha256(direct_out)
    handed_state = json.loads(handed_scene.read_text())
    direct_state = json.loads(direct_scene.read_text())
    # The journal legitimately differs (the handed session records the
    # open/undo/redo), so scene equality is judged on the scene itself;
    # journal and undo survival are measured separately above and below.
    handed_scene_only = {k: v for k, v in handed_state.items()
                         if k != "_session"}
    direct_scene_only = {k: v for k, v in direct_state.items()
                         if k != "_session"}
    journal_entries = len(
        handed_state.get("_session", {}).get("journal", []))
    passed = (
        markers["count"] == 1
        and markers["markers"][0]["message"] == "Check this cube."
        and bool(undone["undid"])
        and handed_hash == direct_hash
        and handed_scene_only == direct_scene_only
        and journal_entries > 0
    )
    return _result(
        8,
        "A human and an agent must be able to hand a session to each "
        "other mid-task with no state loss.",
        "One agent hands a mid-task session to a second agent in a fresh "
        "engine process through save/open; scene, markers, selection, "
        "journal and undo survive, and the finished asset and scene match "
        "an uninterrupted session.",
        passed,
        {
            "first_agent_interactions": first_interactions,
            "second_agent_interactions": second_interactions,
            "markers_after_handoff": markers["count"],
            "undo_after_handoff": undone["undid"],
            "undo_message_after_handoff": undo_result["message"],
            "journal_entries_after_handoff": journal_entries,
            "handed_sha256": handed_hash,
            "direct_sha256": direct_hash,
            "scene_equal_to_uninterrupted": handed_scene_only == direct_scene_only,
        },
    )


CRITERIA: list[Callable[[str | None, Path], dict[str, Any]]] = [
    criterion_1,
    criterion_2,
    criterion_3,
    criterion_4,
    criterion_5,
    criterion_6,
    criterion_7,
    criterion_8,
]


def run_acceptance(binary: str | None = None,
                   work: Path | None = None) -> dict[str, Any]:
    """Run all eight criteria; a raised criterion is a failed criterion."""
    owns_work = work is None
    if owns_work:
        tmp = tempfile.TemporaryDirectory(prefix="kilnz-p16-")
        work = Path(tmp.name)
    else:
        tmp = None
        work.mkdir(parents=True, exist_ok=True)
    try:
        results = []
        for number, criterion in enumerate(CRITERIA, start=1):
            try:
                results.append(criterion(binary, work))
            except Exception as exc:  # measured failure, never hidden
                results.append({
                    "criterion": number,
                    "original": "",
                    "agent_translation": "",
                    "passed": False,
                    "evidence": {"error": f"{type(exc).__name__}: {exc}"},
                })
        return {
            "floor": "P16 agent-only acceptance floor",
            "redefined_by": "Jesse, Dec 11, 2026",
            "passed": all(r["passed"] for r in results),
            "criteria": results,
        }
    finally:
        if tmp is not None:
            tmp.cleanup()


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", help="path to the kiln binary")
    parser.add_argument("--json", action="store_true",
                        help="print the full report as JSON")
    args = parser.parse_args(argv)
    report = run_acceptance(binary=args.binary)
    if args.json:
        print(json.dumps(report, indent=2, sort_keys=True))
    else:
        for result in report["criteria"]:
            verdict = "PASS" if result["passed"] else "FAIL"
            print(f"{verdict} criterion {result['criterion']}: "
                  f"{result['original']}")
            print(f"     agent form: {result['agent_translation']}")
            print("     evidence: " + json.dumps(
                result["evidence"], sort_keys=True))
        print("P16 agent-only acceptance floor: "
              + ("PASS (8/8)" if report["passed"] else "FAIL"))
    return 0 if report["passed"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
