#!/usr/bin/env python3
"""Generate the P13 feature registry from PROPOSAL.md.

The proposal is the source of truth for the 255 AI-native features
(families A-L, novelty-tested) plus the 62 parity-equal capabilities
(family M, tracked separately on purpose). This script parses the
feature lines mechanically — the same grep the proposal's count
discipline names — and emits engine/src/scene/p13_registry.hpp, a
static table the `p13_list` / `p13_status` ops read.

Built status comes from p13_built.txt: a feature is "built" only when
it is listed there with its implementing op. Everything else is
"not_built", however close the kernel already is to it.

Usage:  python3 mem20kilnz/tools/gen_p13_registry.py
Exit 0 = registry written; prints the counts. Any disagreement between
the proposal lines and the generated table is a failure, not a warning.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
KILNZ = ROOT / "mem20kilnz"
PROPOSAL = KILNZ / "PROPOSAL.md"
BUILT = KILNZ / "p13_built.txt"
OUT = KILNZ / "engine/src/scene/p13_registry.hpp"

FEATURE_RE = re.compile(r"^- ([A-LM])(\d\d) (.*)$")
CODE_RE = re.compile(r"`([^`]+)`")
NOVEL_RE = re.compile(r"^- [A-L][0-9][0-9] ", re.MULTILINE)
PARITY_RE = re.compile(r"^- M[0-9][0-9] ", re.MULTILINE)


def parse_proposal() -> list[dict]:
    lines = PROPOSAL.read_text(encoding="utf-8").splitlines()
    features: list[dict] = []
    current: dict | None = None
    for line in lines:
        m = FEATURE_RE.match(line)
        if m:
            rest = m.group(3)
            code_m = CODE_RE.search(rest)
            dash = rest.find(" — ")
            if code_m is None or dash < 0:
                raise SystemExit("cannot parse feature line: %r" % line)
            current = {
                "id": m.group(1) + m.group(2),
                "family": m.group(1),
                "novel": m.group(1) != "M",
                # First backtick name is the feature's code; entries with
                # several names (M03, M06, ...) list the rest after it.
                "code": code_m.group(1),
                "title": rest[dash + 3:].strip(),
            }
            features.append(current)
            continue
        # A continuation line of the current entry: indented, not a new
        # bullet, not a heading, not blank. Joined onto the title.
        if current is not None and line.startswith("  ") and line.strip():
            current["title"] += " " + line.strip()
            continue
        if line.strip() == "":
            current = None
    return features


def parse_built() -> dict[str, str]:
    built: dict[str, str] = {}
    for raw in BUILT.read_text(encoding="utf-8").splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split()
        if len(parts) != 2:
            raise SystemExit("p13_built.txt: bad line %r (want '<id> <op>')" % raw)
        built[parts[0]] = parts[1]
    return built


def cpp_str(s: str) -> str:
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def main() -> int:
    proposal_text = PROPOSAL.read_text(encoding="utf-8")
    novel_grep = len(NOVEL_RE.findall(proposal_text))
    parity_grep = len(PARITY_RE.findall(proposal_text))
    features = parse_proposal()
    built = parse_built()

    novel = [f for f in features if f["novel"]]
    parity = [f for f in features if not f["novel"]]
    if len(novel) != novel_grep or len(parity) != parity_grep:
        print("FAIL: parsed %d novel / %d parity, grep says %d / %d"
              % (len(novel), len(parity), novel_grep, parity_grep))
        return 1
    if len(novel) != 255 or len(parity) != 62:
        print("FAIL: expected 255 novel / 62 parity, got %d / %d"
              % (len(novel), len(parity)))
        return 1
    seen: set[str] = set()
    for f in features:
        if f["id"] in seen:
            print("FAIL: duplicate feature id %s" % f["id"])
            return 1
        seen.add(f["id"])
    for fid in built:
        if fid not in seen:
            print("FAIL: p13_built.txt lists %s, which is not a proposal feature" % fid)
            return 1

    rows = []
    for f in features:
        status = "built" if f["id"] in built else "not_built"
        ops = built.get(f["id"], "")
        rows.append("        {%s, %s, %s, %s, %s, %s, %s}," % (
            cpp_str(f["id"]), cpp_str(f["family"]),
            "true" if f["novel"] else "false",
            cpp_str(f["code"]), cpp_str(f["title"]),
            cpp_str(status), cpp_str(ops)))

    out = []
    out.append("// GENERATED — do not edit by hand.")
    out.append("// Regenerate with: python3 mem20kilnz/tools/gen_p13_registry.py")
    out.append("// Source: mem20kilnz/PROPOSAL.md section 6.2 — 255 novel")
    out.append("// AI-native features (families A-L) plus 62 parity-equal")
    out.append("// capabilities (family M, tracked separately on purpose).")
    out.append("// Status comes from mem20kilnz/p13_built.txt: a feature is")
    out.append("// \"built\" only when its implementing op exists, is dispatched,")
    out.append("// advertised, documented, and tested. Everything else is")
    out.append("// \"not_built\", however close the kernel already is to it.")
    out.append("#pragma once")
    out.append("")
    out.append("#include <string>")
    out.append("#include <vector>")
    out.append("")
    out.append("namespace kiln {")
    out.append("")
    out.append("struct P13Feature {")
    out.append("    const char* id;      // \"A01\"")
    out.append("    const char* family;  // \"A\"")
    out.append("    bool novel;          // false for family M (parity-equal)")
    out.append("    const char* code;    // proposal code name, e.g. \"intent.compile\"")
    out.append("    const char* title;   // short description from the proposal")
    out.append("    const char* status;  // \"built\" | \"not_built\"")
    out.append("    const char* ops;     // implementing op names, comma-separated")
    out.append("};")
    out.append("")
    out.append("inline const std::vector<P13Feature>& p13_features() {")
    out.append("    static const std::vector<P13Feature> kFeatures = {")
    out.extend(rows)
    out.append("    };")
    out.append("    return kFeatures;")
    out.append("}")
    out.append("")
    out.append("}  // namespace kiln")
    out.append("")
    OUT.write_text("\n".join(out), encoding="utf-8")
    print("wrote %s: %d novel (built %d) + %d parity (built %d) = %d tracked"
          % (OUT.name, len(novel), sum(1 for f in novel if f["id"] in built),
             len(parity), sum(1 for f in parity if f["id"] in built),
             len(features)))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
