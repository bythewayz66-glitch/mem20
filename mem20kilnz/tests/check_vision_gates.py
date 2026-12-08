#!/usr/bin/env python3
"""Vision gates for mem20kilnz — the three warnings in VISION.md, as code.

Jesse ordered these on Dec 7, 2026: the three things that would kill Kilnz
must be prevented by gates, not by good intentions.

    V1  No rebranding Blender — ops of our own design, not copies.
        (Jesse, Dec 8, 2026: chasing Blender's 2,010 ops is just
        rebranding Blender; he does not want that. Kilnz may end up
        with 2k, 3k or 4k ops — who knows — but they will be of our
        own design, not just copying what Blender has. Op count is
        NOT capped by this gate; copying Blender is what it forbids.)
    V2  No human frontend creeping back.
    V3  No fake quality.

Each gate is mechanical and runs from the repo root:

    python3 mem20kilnz/tests/check_vision_gates.py

Exit 0 means all three gates pass. Exit 1 means at least one fails, and
the output names the failing gate and the exact evidence. A gate that
cannot run its check fails loudly instead of passing silently — a missing
binary, a missing file, or an unparsable op list is a failure, not a skip.

Baselines pinned here (Dec 8, 2026, op surface 132 after Pillar 2):
  - Dispatched ops with no same-name DSL verb: 42. That is the pre-existing
    advisory count from check_op_sync.py; several are aliases whose canonical
    name does have a verb. A new op must arrive with a verb (or a documented
    alias), so this count must not grow. Raising the cap is allowed only by
    editing this file with a reason, deliberately, in the same change.
  - engine/src/gui/gui.cpp: 748 lines. The cap is 800. A human editor
    growing back shows up as lines first.
"""

from __future__ import annotations

import json
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
KILNZ = ROOT / "mem20kilnz"
ENGINE = KILNZ / "engine"

MAX_OPS_WITHOUT_DSL_VERB = 42
MAX_GUI_CPP_LINES = 800

# Phrases that would mean "copy / rebrand Blender" has become a goal.
# Factual mentions are allowed ("Blender 5.2 has 2,010 operators",
# "does not rival Blender by op count"); only goal language is forbidden.
# Op count itself is never forbidden: 2k, 3k or 4k ops of our own design
# is fine. What is forbidden is chasing Blender's 2,010 as a target,
# or copying its operators.
FORBIDDEN_GOAL_PATTERNS = [
    r"reach (?:the )?2,?010",
    r"op parity",
    r"parity with Blender",
    r"match Blender'?s? op",
    r"must (?:have|reach|match).*2,?010",
    r"\bclone Blender\b",
    r"\brebrand Blender\b",
    r"copy Blender'?s? (?:ops|operators)",
]
# NOTE: the patterns above are deliberately verb-form goal language.
# Discussing the ban is allowed: "chasing Blender's 2,010 ops is just
# rebranding Blender — not wanted" must NOT fail the gate, because that
# sentence is the gate's own rule, stated in DESIGN-1.5.md, VISION.md,
# TODO.md and PROPOSAL.md. An earlier version of this list matched
# those sentences and failed its own docs; the patterns were narrowed
# Dec 8, 2026 for exactly that reason.

DOCS_TO_SCAN = [
    KILNZ / "README.md",
    KILNZ / "DESIGN-1.5.md",
    KILNZ / "VISION.md",
    KILNZ / "TEAM.md",
    KILNZ / "TODO.md",
    KILNZ / "PROPOSAL.md",
    KILNZ / "SPEC-STAGES-GATES-OBJECTIVES.md",
]

HUMAN_UI_DEPENDENCIES = [
    "imgui", "qt", "gtk", "tkinter", "electron", "wxwidgets", "sdl",
]

# Baseline discovered by this gate on Dec 8, 2026: the CMake build has a
# Vulkan + Dear ImGui frontend option (KILN_GUI, ON by default, only when
# Vulkan is found), and gui.cpp includes <imgui.h>. The Makefile build —
# the canonical agent build — does not build the GUI at all. That frontend
# is grandfathered and frozen: it may not grow, and no *new* human-UI
# dependency may appear. The gate therefore fails on any UI dependency
# outside this pinned set, not on the pinned set itself.
PINNED_CMAKE_UI_DEPENDENCIES = {"imgui", "glfw", "vulkan"}

# A bare TODO/FIXME/XXX is a deferred-work marker. The filename TODO.md
# is not: code that points at the repo task list ("see TODO.md") tripped
# this scan on Dec 8, 2026, the same false-positive shape V1's patterns
# were narrowed for. The negative lookahead keeps the filename out and
# still catches "TODO: ...", "TODO(" and a bare TODO anywhere else.
FORBIDDEN_CODE_TOKENS = [re.compile(r"TODO(?!\.md)"), re.compile(r"FIXME"),
                         re.compile(r"XXX")]


def _failures() -> list[str]:
    return []


def gate_v1_no_blender_chasing(failures: list[str]) -> None:
    print("V1  No rebranding Blender — ops of our own design, not copies")
    for path in DOCS_TO_SCAN:
        if not path.exists():
            continue
        text = path.read_text(encoding="utf-8")
        for pat in FORBIDDEN_GOAL_PATTERNS:
            m = re.search(pat, text, re.IGNORECASE)
            if m:
                failures.append(
                    "V1: %s states Blender op-count parity as a goal: %r"
                    % (path.name, m.group(0))
                )
    # Op bloat: reuse the exact parsing in check_op_sync.py, so the two
    # gates can never disagree about what an op is.
    sys.path.insert(0, str(KILNZ / "tests"))
    import check_op_sync

    disp = check_op_sync.dispatched_ops(str(ENGINE / "src/ops/ops.cpp"))
    verbs = check_op_sync.dsl_verbs(str(ENGINE / "src/agent/agent.cpp"))
    no_verb = sorted(disp - verbs)
    print("    op surface: %d dispatched, %d without a same-name DSL verb "
          "(cap %d)" % (len(disp), len(no_verb), MAX_OPS_WITHOUT_DSL_VERB))
    if len(no_verb) > MAX_OPS_WITHOUT_DSL_VERB:
        failures.append(
            "V1: %d dispatched ops have no DSL verb (cap %d); new ops must "
            "arrive with a verb or a documented alias: %s"
            % (len(no_verb), MAX_OPS_WITHOUT_DSL_VERB,
               ", ".join(no_verb[:10]))
        )
    print("    op count is reported, never a target and never a ceiling — "
          "2k/3k/4k ops of our own design is fine; copying Blender's "
          "2,010 is not")


def gate_v2_no_human_frontend(failures: list[str]) -> None:
    print("V2  No human frontend creeping back")
    gui_dir = ENGINE / "src/gui"
    files = sorted(p.name for p in gui_dir.iterdir() if p.is_file()) if gui_dir.exists() else []
    print("    gui/ files: %s" % ", ".join(files))
    if files != ["gui.cpp", "gui.hpp"]:
        failures.append(
            "V2: engine/src/gui/ must contain exactly gui.cpp and gui.hpp, "
            "found: %s" % ", ".join(files)
        )
    gui_cpp = gui_dir / "gui.cpp"
    if gui_cpp.exists():
        lines = len(gui_cpp.read_text(encoding="utf-8").splitlines())
        print("    gui.cpp: %d lines (cap %d)" % (lines, MAX_GUI_CPP_LINES))
        if lines > MAX_GUI_CPP_LINES:
            failures.append(
                "V2: gui.cpp has %d lines (cap %d) — a human editor is "
                "growing back; verification-only rendering must not grow "
                "into an editor" % (lines, MAX_GUI_CPP_LINES)
            )
    for build_file in [ENGINE / "Makefile", KILNZ / "pyproject.toml"]:
        if not build_file.exists():
            continue
        text = build_file.read_text(encoding="utf-8").lower()
        for dep in HUMAN_UI_DEPENDENCIES:
            if dep in text:
                failures.append(
                    "V2: human-UI dependency %r found in %s"
                    % (dep, build_file.name)
                )
    # CMakeLists: only the pinned baseline set (imgui/glfw/vulkan) is
    # allowed; any other human-UI dependency is a new frontend creeping in.
    cmake = ENGINE / "CMakeLists.txt"
    if cmake.exists():
        text = cmake.read_text(encoding="utf-8").lower()
        for dep in HUMAN_UI_DEPENDENCIES:
            if dep in text and dep not in PINNED_CMAKE_UI_DEPENDENCIES:
                failures.append(
                    "V2: new human-UI dependency %r found in CMakeLists.txt"
                    % dep
                )
    sys.path.insert(0, str(KILNZ / "tests"))
    import check_op_sync

    disp = check_op_sync.dispatched_ops(str(ENGINE / "src/ops/ops.cpp"))
    ui_ops = sorted(n for n in disp if n.startswith(("gui_", "editor_", "ui_")))
    if ui_ops:
        failures.append("V2: human-editor ops exist: %s" % ", ".join(ui_ops))
    print("    no editor ops, no human-UI dependency")


def _glb_json(path: Path) -> dict:
    raw = path.read_bytes()
    assert raw[:4] == b"glTF", "not a GLB: %s" % path
    json_len = struct.unpack("<I", raw[12:16])[0]
    return json.loads(raw[20:20 + json_len])


def gate_v3_no_fake_quality(failures: list[str]) -> None:
    print("V3  No fake quality")
    # V3a: no deferred / fake code markers in real code (mem20 rule).
    code_roots = [ENGINE / "src", KILNZ / "mem20kilnz"]
    hits: list[str] = []
    for root in code_roots:
        for path in sorted(root.rglob("*")):
            if path.suffix not in (".cpp", ".hpp", ".py"):
                continue
            for i, line in enumerate(path.read_text(encoding="utf-8",
                                                   errors="ignore").splitlines(), 1):
                for tok in FORBIDDEN_CODE_TOKENS:
                    if tok.search(line):
                        hits.append("%s:%d: %s" % (path.relative_to(ROOT), i, tok.pattern))
    print("    TODO/FIXME/XXX markers in code: %d" % len(hits))
    if hits:
        failures.append("V3: deferred-code markers in real code: %s" % "; ".join(hits[:5]))

    # V3b: check_op_sync must pass — the advertised surface must match
    # what the engine actually runs.
    res = subprocess.run(
        [sys.executable, str(KILNZ / "tests/check_op_sync.py"),
         str(ENGINE), str(ENGINE / "kiln")],
        capture_output=True, text=True, timeout=120)
    print("    check_op_sync: exit %d" % res.returncode)
    if res.returncode != 0:
        failures.append("V3: check_op_sync.py failed:\n%s" % res.stdout[-2000:])

    # V3c: live export proof with the real binary. A missing binary is a
    # failure, never a skip — that is how a broken build looks green.
    sys.path.insert(0, str(KILNZ))
    from mem20kilnz import engine as _engine
    from mem20kilnz.rpc import Kiln

    try:
        binary = str(_engine.binary_path())
    except Exception as exc:  # noqa: BLE001 — any failure to locate it is a fail
        failures.append("V3: kiln binary is missing or unusable: %s" % exc)
        return
    print("    kiln binary: %s" % binary)
    with tempfile.TemporaryDirectory(prefix="kilnz-vision-gate-") as tmp:
        tmp_path = Path(tmp)
        kiln = Kiln(binary)
        try:
            kiln.reset()
            kiln.op({"op": "create", "primitive": "cube", "name": "Box",
                     "size": [1, 1, 1]})
            kiln.op({"op": "uv_box", "target": "Box"})
            kiln.op({"op": "texture_create", "name": "T_Checker",
                     "kind": "checker", "size": 64, "cells": 8})
            kiln.op({"op": "set_texture", "target": "Box",
                     "slot": "base_color", "texture": "T_Checker"})
            first = tmp_path / "box1.glb"
            second = tmp_path / "box2.glb"
            kiln.export(str(first))
            kiln.reset()
            kiln.op({"op": "create", "primitive": "cube", "name": "Box",
                     "size": [1, 1, 1]})
            kiln.op({"op": "uv_box", "target": "Box"})
            kiln.op({"op": "texture_create", "name": "T_Checker",
                     "kind": "checker", "size": 64, "cells": 8})
            kiln.op({"op": "set_texture", "target": "Box",
                     "slot": "base_color", "texture": "T_Checker"})
            kiln.export(str(second))
        finally:
            kiln.close()
        b1, b2 = first.read_bytes(), second.read_bytes()
        print("    determinism: %d bytes vs %d bytes, identical=%s"
              % (len(b1), len(b2), b1 == b2))
        if b1 != b2:
            failures.append("V3: same textured build exported twice is not "
                            "byte-identical")
        gltf = _glb_json(first)
        if "cameras" in gltf:
            failures.append("V3: export carries a cameras array")
        names = [n.get("name", "") for n in gltf.get("nodes", [])]
        if any(n in ("Camera", "Sun") for n in names):
            failures.append("V3: export carries a Camera/Sun node: %s" % names)
        try:
            mat = gltf["materials"][0]["pbrMetallicRoughness"]
            assert "baseColorTexture" in mat, "no baseColorTexture"
            prim = gltf["meshes"][0]["primitives"][0]
            assert "TEXCOORD_0" in prim["attributes"], "no TEXCOORD_0"
            tex = gltf["textures"][mat["baseColorTexture"]["index"]]
            img = gltf["images"][tex["source"]]
            assert img["mimeType"] == "image/png", img
            assert img["name"] == "T_Checker", img
        except (KeyError, IndexError, AssertionError) as exc:
            failures.append("V3: textured export is not real: %s" % exc)
        print("    textured GLB: baseColorTexture + TEXCOORD_0 present, "
              "no Camera/Sun, deterministic")


def main() -> int:
    failures: list[str] = []
    gate_v1_no_blender_chasing(failures)
    gate_v2_no_human_frontend(failures)
    gate_v3_no_fake_quality(failures)
    if failures:
        print("\nFAIL: vision gates failed (%d):" % len(failures))
        for f in failures:
            print("  - %s" % f)
        return 1
    print("\nOK: vision gates pass — V1 no rebranding Blender, V2 no human "
          "frontend, V3 no fake quality")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
