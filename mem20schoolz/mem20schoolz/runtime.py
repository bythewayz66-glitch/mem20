"""mem20schoolz runtime — CLI for the school.

Commands:
  status       report store counts (estate_context)
  doctor       probe the school store (probe)
  seed         seed the onboarding course from docs/EMPLOYEE-MANUAL.md
  list-courses list every course in the catalog
  list-exams   list every exam

The store defaults to ~/.mem20/mem20schoolz/state.json; override it with
MEM20_SCHOOLZ_STORE. Every command prints one JSON object and exits 0 on
{"ok": true}, 1 on {"ok": false}.
"""
from __future__ import annotations

import argparse
import json
import sys

from . import domain

_COMMANDS = {
    "status": domain.estate_context,
    "doctor": domain.probe,
    "seed": domain.seed_onboarding_course,
    "list-courses": domain.list_courses,
    "list-exams": domain.list_exams,
}


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="mem20schoolz",
        description=(
            "mem20 school: training and certification tracker and the mem20 "
            "content home for onboarding — courses, lessons, exams, mentorship, "
            "and hash-verified credentials."
        ),
    )
    sub = parser.add_subparsers(dest="command", metavar="COMMAND")
    sub.add_parser("status", help="Report store counts.")
    sub.add_parser("doctor", help="Probe the school store (loads, directory writable).")
    sub.add_parser(
        "seed",
        help="Seed the onboarding course from docs/EMPLOYEE-MANUAL.md (idempotent).",
    )
    sub.add_parser("list-courses", help="List every course in the catalog.")
    sub.add_parser("list-exams", help="List every exam.")
    return parser


def main(argv=None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    if args.command is None:
        parser.print_help()
        return 0
    result = _COMMANDS[args.command]()
    json.dump(result, sys.stdout, indent=2, default=str)
    sys.stdout.write("\n")
    return 0 if result.get("ok") else 1
