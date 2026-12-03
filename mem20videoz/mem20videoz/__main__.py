"""``python -m mem20videoz`` — plan, render, and verify deterministic video."""

from __future__ import annotations

import argparse
import json
import sys

from .brief import BriefError, parse_brief
from .domain import PlanError, validate_plan
from .render import RenderError, render_plan, status as status_fn
from .verify import VerifyError, contact_sheet, verify_plan


def _load_plan(path: str) -> dict:
    with open(path, encoding="utf-8") as fh:
        raw = fh.read()
    try:
        data = json.loads(raw)
    except json.JSONDecodeError:
        return parse_brief(raw)
    if not isinstance(data, dict) or "scenes" not in data:
        raise PlanError(f"{path}: JSON plan needs a 'scenes' list")
    return validate_plan(data)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        prog="mem20-video",
        description="deterministic native video: plan, render, verify")
    sub = parser.add_subparsers(dest="cmd")

    sub.add_parser("status", help="tool availability on this host")

    p_plan = sub.add_parser("plan", help="compile a brief or validate a JSON plan")
    p_plan.add_argument("input", help="brief text file or JSON plan file")
    p_plan.add_argument("--out", default="", help="write the plan JSON here")

    p_render = sub.add_parser("render", help="render a plan to an mp4 clip")
    p_render.add_argument("--plan", required=True, help="JSON plan file")
    p_render.add_argument("--out", required=True, help="output mp4 path")

    p_verify = sub.add_parser("verify", help="check a clip against its plan")
    p_verify.add_argument("--plan", required=True, help="JSON plan file")
    p_verify.add_argument("--clip", required=True, help="rendered mp4 path")
    p_verify.add_argument("--contact-sheet", default="",
                          help="also write a contact-sheet PNG here")

    args = parser.parse_args(argv)
    try:
        if args.cmd == "status":
            print(json.dumps(status_fn(), indent=2))
            return 0
        if args.cmd == "plan":
            plan = _load_plan(args.input)
            text = json.dumps(plan, indent=2)
            if args.out:
                with open(args.out, "w", encoding="utf-8") as fh:
                    fh.write(text + "\n")
            print(text)
            return 0
        if args.cmd == "render":
            plan = _load_plan(args.plan)
            print(json.dumps(render_plan(plan, args.out), indent=2))
            return 0
        if args.cmd == "verify":
            plan = _load_plan(args.plan)
            report = verify_plan(plan, args.clip)
            if args.contact_sheet:
                report["contact_sheet"] = contact_sheet(args.clip, args.contact_sheet)
            print(json.dumps(report, indent=2))
            return 0 if report["ok"] else 1
    except (PlanError, BriefError, RenderError, VerifyError, OSError) as exc:
        print(json.dumps({"ok": False, "error": str(exc)}), file=sys.stderr)
        return 1
    parser.print_help()
    return 1


if __name__ == "__main__":
    sys.exit(main())
