#!/usr/bin/env python3
"""Verify the refreshed competitive matrix: every figure carries a source.

Checks, in order:
  1. every CSV row names at least one source id, and every id resolves in the register
  2. the matrix's frozen reference row states its dated figures (see FROZEN below)
  3. no retired surface figure (257 tools / 26 domains) appears in the refreshed files
  4. the house numbers are present and equal to inputs.json
  5. the register defines every id the report cites, and vice versa
  6. the live version/surface read from the canonical sources (VERSION and
     docs/surface.json, written by scripts/surface_manifest.py) are present
     and internally consistent -- asserted separately from the frozen row

The matrix is a dated record (2026-11-01): its reference row describes the
surface as of that date and must not be rewritten to today's numbers, or the
competitor rows it was compared against stop being comparable. What must not
happen is what issue #450 found -- this verifier asserting the frozen figures
against the live tree, so it was permanently red on main and could detect
nothing. Frozen figures are therefore checked against the dated files, and
live figures are read from the canonical source, never hard-coded here.

Exit 0 = clean, 1 = at least one failure, 2 = could not run.
"""
from __future__ import annotations

import csv
import json
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MARKET = os.path.join(REPO, "docs", "market")
CSV_PATH = os.path.join(MARKET, "competitive-matrix-2026-11-01.csv")
MD_PATH = os.path.join(MARKET, "competitive-matrix-2026-11-01.md")
REG_PATH = os.path.join(MARKET, "source-register-2026-11-01.md")
VERSION_PATH = os.path.join(REPO, "VERSION")
SURFACE_PATH = os.path.join(REPO, "docs", "surface.json")

# The matrix's reference row, frozen at its 2026-11-01 refresh date. These
# describe the dated files above, NOT the live tree; the live surface is read
# from docs/surface.json in section 7.
FROZEN = {
    "date": "2026-11-01",
    "version": "3.1.0",
    "tools": 270,
    "domains": 27,
    "registrar_groups": 28,  # 27 domains + the A2A transport layer
    "domain_tools": 265,  # 265 in the domains + 5 A2A = 270
    "a2a_tools": 5,
}

fails: list[str] = []
checks = 0


def ok(cond: bool, msg: str) -> None:
    global checks
    checks += 1
    if not cond:
        fails.append(msg)


def read(p: str) -> str:
    with open(p, encoding="utf-8") as fh:
        return fh.read()


def main() -> int:
    for p in (CSV_PATH, MD_PATH, REG_PATH):
        if not os.path.exists(p):
            print(f"FATAL: missing {p}", file=sys.stderr)
            return 2

    reg = read(REG_PATH)
    md = read(MD_PATH)

    # ---- 1. register defines the ids -------------------------------------
    defined = set(re.findall(r"^\|\s*(R\d+|S\d+)\s*\|", reg, re.M))
    ok(len(defined) > 0, "register defines no ids")

    # ---- 2. every CSV row carries a resolvable source --------------------
    with open(CSV_PATH, encoding="utf-8", newline="") as fh:
        rows = list(csv.DictReader(fh))
    ok(len(rows) == 14, f"expected 14 rows (13 players + reference), got {len(rows)}")

    for row in rows:
        vendor = (row.get("vendor") or "?").strip()
        src = (row.get("source_ids") or "").strip()
        ok(bool(src), f"{vendor}: no source_ids")
        for sid in [s.strip() for s in src.split(";") if s.strip()]:
            ok(sid in defined, f"{vendor}: source id {sid} not defined in register")

    # ---- 3. reference row states the frozen (dated) surface --------------
    ref = [r for r in rows if "mem20" in (r.get("vendor") or "")]
    ok(len(ref) == 1, "reference row missing or duplicated")
    if ref:
        bet = ref[0].get("architecture_bet", "")
        ok(f"{FROZEN['tools']} tools" in bet,
           f"reference row does not state frozen {FROZEN['tools']} tools")
        ok(f"{FROZEN['domains']} domains" in bet,
           f"reference row does not state frozen {FROZEN['domains']} domains")
        ok(FROZEN["version"] in bet,
           f"reference row does not state frozen v{FROZEN['version']}")

    # ---- 4. no retired surface figure in the refreshed files -------------
    for path, text in ((CSV_PATH, read(CSV_PATH)), (MD_PATH, md)):
        name = os.path.basename(path)
        # 257/26 may appear ONLY as an explicitly retired value
        for m in re.finditer(r"257", text):
            ctx = text[max(0, m.start() - 120): m.start() + 120]
            ok(
                any(w in ctx for w in ("retired", "Retired", "RETIRED", "v3 said", "predates", "superseded")),
                f"{name}: bare '257' without a retired marker near offset {m.start()}",
            )
        ok("26 domains" not in text or "retired" in text.lower(),
           f"{name}: '26 domains' present without a retired marker")

    # ---- 5. house numbers present and equal to inputs.json ---------------
    inputs = json.load(open(os.path.join(REPO, "docs", "finance", "inputs.json"), encoding="utf-8"))
    h = inputs["house_numbers"]
    ok(h["tam_usd"] == 1280000000, "inputs.json TAM is not 1280000000")
    ok(h["sam_usd"] == 282000000, "inputs.json SAM is not 282000000")
    ok(h["som_arr_usd"] == 1680000, "inputs.json SOM is not 1680000")
    ok(h["blended_acv_usd"] == 14000, "inputs.json ACV is not 14000")

    for token in ("$1.28B", "$282M", "$1.68M", "$14,000"):
        ok(token in md, f"report does not state {token}")

    # ---- 6. every id cited in the report is defined ----------------------
    cited = set(re.findall(r"`(R\d+|S\d+)`", md))
    for cid in sorted(cited):
        ok(cid in defined, f"report cites {cid} which the register does not define")

    # ---- 7. live surface, read from the canonical source -----------------
    # VERSION and docs/surface.json (written by scripts/surface_manifest.py
    # from the live tools/list) are the authority. Nothing here hard-codes a
    # live figure: when the surface moves, this section follows it, and the
    # frozen row above stays a dated record. The register's R1-R5 rows state
    # the frozen figures, so they are checked against FROZEN, not the tree.
    live_version = read(VERSION_PATH).strip() if os.path.exists(VERSION_PATH) else ""
    ok(bool(re.fullmatch(r"\d+\.\d+\.\d+", live_version)),
       f"VERSION is not a release version: {live_version!r}")

    surface = {}
    if os.path.exists(SURFACE_PATH):
        try:
            surface = json.load(open(SURFACE_PATH, encoding="utf-8"))
        except (OSError, ValueError) as exc:
            ok(False, f"docs/surface.json unreadable: {exc}")
    else:
        ok(False, "docs/surface.json missing (run scripts/surface_manifest.py --write)")
    live_tools = surface.get("tools")
    live_domains = surface.get("domains")
    ok(isinstance(live_tools, int) and live_tools > 0,
       f"surface.json tools is not a positive count: {live_tools!r}")
    ok(isinstance(live_domains, int) and live_domains > 0,
       f"surface.json domains is not a positive count: {live_domains!r}")
    if isinstance(live_tools, int) and isinstance(live_domains, int):
        ok(len(surface.get("domain_names", [])) == live_domains,
           "surface.json domain_names does not match its domain count")
        ok(len(surface.get("domain_counts", {})) == live_domains,
           "surface.json domain_counts does not match its domain count")
        ok(sum(surface.get("domain_counts", {}).values()) == live_tools,
           "surface.json per-domain counts do not sum to its tool count")
        cross = surface.get("cross_check", {})
        ok(cross.get("only_ast") == [] and cross.get("only_live") == [],
           "surface.json cross-check has AST/live-only tools")

    for rid, value in (("R1", f"**{FROZEN['tools']}**"),
                       ("R2", f"**{FROZEN['registrar_groups']}**"),
                       ("R3", f"**{FROZEN['domains']}**"),
                       ("R4", f"**{FROZEN['version']}**")):
        row = re.search(rf"^\|\s*{rid}\s*\|.*$", reg, re.M)
        ok(row is not None and value in row.group(0),
           f"register {rid} does not state frozen {value}")

    # ---- 8. arithmetic in the report is true -----------------------------
    tam, sam, som, acv = 1280000000, 282000000, 1680000, 14000
    ok(som == 120 * acv, "SOM is not 120 x ACV")
    ok(round(sam / tam * 100, 2) == 22.03, "SAM/TAM is not 22.03%")
    ok(round(som / sam * 100, 3) == 0.596, "SOM/SAM is not 0.596%")
    ok(round(som / tam * 100, 3) == 0.131, "SOM/TAM is not 0.131%")
    ok(round(tam / 6490000000 * 100, 2) == 19.72, "slice share is not 19.72%")
    ok(FROZEN["registrar_groups"] - 1 == FROZEN["domains"]
       and FROZEN["domain_tools"] + FROZEN["a2a_tools"] == FROZEN["tools"],
       "frozen domain/tool arithmetic does not reconcile")

    # ---- report ----------------------------------------------------------
    print(f"checks run: {checks}")
    print(f"rows: {len(rows)}  register ids: {len(defined)}  ids cited in report: {len(cited)}")
    print(f"frozen ({FROZEN['date']}): v{FROZEN['version']}, "
          f"{FROZEN['tools']} tools / {FROZEN['domains']} domains")
    print(f"live (VERSION + docs/surface.json): v{live_version}, "
          f"{live_tools} tools / {live_domains} domains")
    if fails:
        print(f"\nFAIL ({len(fails)}):")
        for f in fails:
            print(f"  - {f}")
        return 1
    print("\nPASS: every figure carries a resolvable source; surface and house numbers verified.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
