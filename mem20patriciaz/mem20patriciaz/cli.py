"""Command-line interface for mem20patriciaz.

Every subcommand inspects real state: the candidate file, the live repo
tree (git, files, pytest runs), and the registry manifest Patricia keeps.
A check that cannot run exits non-zero with a real error rather than
reporting a pass. Nothing here writes to ``roadmaps/`` except through
``Registry`` — that is the whole point.
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

from mem20judyz.model import find_estate_root

from . import __version__, gates, registry
from .repair import repair_to_gate_a

EXIT_OK = 0
EXIT_FINDINGS = 1
EXIT_ERROR = 2


def _emit(payload: dict, as_json: bool, human: str) -> None:
    if as_json:
        print(json.dumps(payload, indent=2, default=str))
    else:
        print(human)


def _gate_human(result) -> str:
    lines = [f"  {'FAIL' if not c.passed else 'OK  '} {c.name:42s} {c.detail}"
             for c in result.checks]
    return (f"Gate {result.gate}: {'PASS' if result.passed else 'FAIL'} "
            f"(coverage {result.coverage:.0%})\n" + "\n".join(lines))


def cmd_gate_a(args) -> int:
    root = find_estate_root(args.root)
    try:
        result = gates.gate_a(args.candidate, root)
    except ValueError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return EXIT_ERROR
    _emit({"ok": result.passed, **result.as_dict()}, args.json,
          _gate_human(result))
    return EXIT_OK if result.passed else EXIT_FINDINGS


def cmd_gate_b(args) -> int:
    root = find_estate_root(args.root)
    try:
        result = gates.gate_b(args.roadmap, root,
                              deployed_path=args.deployed_path,
                              deployed_sha256=args.deployed_sha256,
                              test_timeout=args.test_timeout)
    except ValueError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return EXIT_ERROR
    _emit({"ok": result.passed, **result.as_dict()}, args.json,
          _gate_human(result))
    return EXIT_OK if result.passed else EXIT_FINDINGS


def cmd_repair(args) -> int:
    root = find_estate_root(args.root)
    try:
        report = repair_to_gate_a(args.candidate, root, args.out)
    except ValueError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return EXIT_ERROR
    lines = []
    for repair in report.repairs:
        lines.append(f"  repaired {repair.kind:16s} "
                     f"{repair.phase or '':20s} {repair.note}")
    for gap in report.gaps:
        lines.append(f"  GAP      {gap}")
    human = (f"repair-to-100%: {'Gate A PASS' if report.passed else 'Gate A still FAIL'} "
             f"after {report.passes} pass(es); {len(report.repairs)} repair(s), "
             f"{len(report.gaps)} gap(s)\n  repaired candidate: {args.out}\n"
             + "\n".join(lines))
    _emit({"ok": report.passed, **report.as_dict()}, args.json, human)
    return EXIT_OK if report.passed else EXIT_FINDINGS


def _registry(args) -> registry.Registry:
    return registry.Registry(find_estate_root(args.root))


def cmd_register(args) -> int:
    try:
        result = _registry(args).register(args.candidate, args.attestation_id,
                                          builder=args.builder)
    except registry.RegistryError as exc:
        print(f"refused: {exc}", file=sys.stderr)
        return EXIT_FINDINGS
    _emit({"ok": True, **result}, args.json,
          f"registered {result['roadmap']} (sha256 {result['sha256'][:12]}) "
          f"via attestation {result['attestation_id']}")
    return EXIT_OK


def cmd_update(args) -> int:
    try:
        result = _registry(args).update(args.roadmap, args.candidate,
                                        args.attestation_id)
    except registry.RegistryError as exc:
        print(f"refused: {exc}", file=sys.stderr)
        return EXIT_FINDINGS
    _emit({"ok": True, **result}, args.json,
          f"updated {result['roadmap']} (sha256 {result['sha256'][:12]})")
    return EXIT_OK


def cmd_freeze(args) -> int:
    try:
        result = _registry(args).freeze(args.roadmap)
    except registry.RegistryError as exc:
        print(f"refused: {exc}", file=sys.stderr)
        return EXIT_FINDINGS
    _emit({"ok": True, **result}, args.json,
          f"{result['roadmap']} is {result['status']}")
    return EXIT_OK


def cmd_unfreeze(args) -> int:
    try:
        result = _registry(args).unfreeze(args.roadmap)
    except registry.RegistryError as exc:
        print(f"refused: {exc}", file=sys.stderr)
        return EXIT_FINDINGS
    _emit({"ok": True, **result}, args.json,
          f"{result['roadmap']} is {result['status']}")
    return EXIT_OK


def cmd_deregister(args) -> int:
    try:
        result = _registry(args).deregister(args.roadmap, reason=args.reason)
    except registry.RegistryError as exc:
        print(f"refused: {exc}", file=sys.stderr)
        return EXIT_FINDINGS
    _emit({"ok": True, **result}, args.json,
          f"deregistered {result['roadmap']}; archived to {result['archived']}")
    return EXIT_OK


def cmd_certify(args) -> int:
    try:
        result = _registry(args).certify(
            args.roadmap, args.attestation_id,
            deployed_path=args.deployed_path,
            deployed_sha256=args.deployed_sha256)
    except registry.RegistryError as exc:
        print(f"refused: {exc}", file=sys.stderr)
        return EXIT_FINDINGS
    _emit({"ok": True, **result}, args.json,
          f"certified {args.roadmap}: {result['certification_id']} "
          f"(Judy {args.attestation_id})")
    return EXIT_OK


def cmd_registry_verify(args) -> int:
    result = _registry(args).verify_integrity()
    lines = []
    for name in result["governed_ok"]:
        lines.append(f"  OK          {name}")
    for name in result["unregistered_legacy"]:
        lines.append(f"  UNREGISTERED {name} (legacy, not Patricia-governed)")
    for entry in result["drifted"]:
        lines.append(f"  DRIFTED     {entry['roadmap']}: registered "
                     f"{str(entry['registered_sha256'])[:12]} != current "
                     f"{str(entry['current_sha256'])[:12]}")
    for name in result["missing"]:
        lines.append(f"  MISSING     {name} (in manifest, file gone)")
    human = ("registry integrity: "
             f"{'OK' if result['ok'] else 'FINDINGS'}\n"
             + ("\n".join(lines) if lines else "  (no roadmaps)"))
    _emit({"ok": result["ok"], **result}, args.json, human)
    return EXIT_OK if result["ok"] else EXIT_FINDINGS


def cmd_revalidate(args) -> int:
    try:
        result = _registry(args).revalidate_deployed(
            args.roadmap, args.deployed_path, args.deployed_sha256)
    except registry.RegistryError as exc:
        print(f"refused: {exc}", file=sys.stderr)
        return EXIT_FINDINGS
    if result["ok"]:
        human = (f"revalidation PASS: deployed checksum matches; "
                 f"fresh Judy attestation {result['judy_attestation_id']}")
    else:
        human = (f"revalidation FAIL: {result['reason']}\n"
                 f"  stage reopened: {result['reopened']}")
    _emit({"ok": result["ok"], **result}, args.json, human)
    return EXIT_OK if result["ok"] else EXIT_FINDINGS


def cmd_status(args) -> int:
    result = _registry(args).status()
    human = (f"Patricia: identity={result['identity']} "
             f"roadmap={result['roadmap']} state={result['state']} "
             f"failures={result['failures']}\n"
             f"  governed roadmaps: {result['governed_roadmaps']}  "
             f"certifications: {result['certifications']}  "
             f"consumed attestations: {result['consumed_attestations']}")
    _emit({"ok": result["ok"], **result}, args.json, human)
    return EXIT_OK if result["ok"] else EXIT_FINDINGS


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="mem20patriciaz",
        description="Patricia / RCR: Gate A, Gate B, repair-to-100%, and the "
                    "sole roadmap-registry authority. She never blocks "
                    "execution — she repairs toward 100% and records it.")
    parser.add_argument("--version", action="store_true",
                        help="Print the version and exit.")
    parser.add_argument("--json", action="store_true",
                        help="Machine-readable output.")
    parser.add_argument("--root", default=None,
                        help="Estate root (default: walk up to roadmaps/).")
    sub = parser.add_subparsers(dest="command")

    def _json_arg(subparser):
        # --json is also accepted after the subcommand (SUPPRESS so a
        # top-level --json is not clobbered by the subparser default).
        subparser.add_argument("--json", action="store_true",
                               default=argparse.SUPPRESS,
                               help="Machine-readable output.")

    p = sub.add_parser("gate-a", help="Run Gate A on a candidate")
    _json_arg(p)
    p.add_argument("candidate", help="Path to the roadmap candidate JSON")
    p.set_defaults(func=cmd_gate_a)

    p = sub.add_parser("gate-b", help="Run Gate B on a roadmap vs live repo")
    _json_arg(p)
    p.add_argument("roadmap", help="Path to the roadmap JSON")
    p.add_argument("--deployed-path", default=None)
    p.add_argument("--deployed-sha256", default=None)
    p.add_argument("--test-timeout", type=int, default=120)
    p.set_defaults(func=cmd_gate_b)

    p = sub.add_parser("repair", help="Repair a candidate toward Gate A")
    _json_arg(p)
    p.add_argument("candidate", help="Path to the roadmap candidate JSON")
    p.add_argument("--out", required=True, help="Where to write the repaired candidate")
    p.set_defaults(func=cmd_repair)

    p = sub.add_parser("register", help="Register a candidate (Patricia only)")
    _json_arg(p)
    p.add_argument("candidate", help="Path to the candidate JSON")
    p.add_argument("--attestation-id", required=True)
    p.add_argument("--builder", default="unknown")
    p.set_defaults(func=cmd_register)

    p = sub.add_parser("update", help="Update a registered roadmap")
    _json_arg(p)
    p.add_argument("roadmap", help="Registered roadmap name")
    p.add_argument("candidate", help="Path to the new candidate JSON")
    p.add_argument("--attestation-id", required=True)
    p.set_defaults(func=cmd_update)

    p = sub.add_parser("freeze", help="Freeze a registered roadmap")
    _json_arg(p)
    p.add_argument("roadmap", help="Registered roadmap name")
    p.set_defaults(func=cmd_freeze)

    p = sub.add_parser("unfreeze", help="Unfreeze a registered roadmap")
    _json_arg(p)
    p.add_argument("roadmap", help="Registered roadmap name")
    p.set_defaults(func=cmd_unfreeze)

    p = sub.add_parser("deregister", help="Deregister a registered roadmap")
    _json_arg(p)
    p.add_argument("roadmap", help="Registered roadmap name")
    p.add_argument("--reason", default="")
    p.set_defaults(func=cmd_deregister)

    p = sub.add_parser("certify", help="Certify a registered roadmap (Gate A + B)")
    _json_arg(p)
    p.add_argument("roadmap", help="Registered roadmap name")
    p.add_argument("--attestation-id", required=True)
    p.add_argument("--deployed-path", default=None)
    p.add_argument("--deployed-sha256", default=None)
    p.set_defaults(func=cmd_certify)

    p = sub.add_parser("registry-verify",
                       help="Verify roadmaps/ against Patricia's manifest")
    _json_arg(p)
    p.set_defaults(func=cmd_registry_verify)

    p = sub.add_parser("revalidate-deployed",
                       help="Judy re-attestation + Patricia revalidation vs "
                            "the exact deployed checksum")
    _json_arg(p)
    p.add_argument("roadmap", help="Registered roadmap name")
    p.add_argument("--deployed-path", required=True)
    p.add_argument("--deployed-sha256", required=True)
    p.set_defaults(func=cmd_revalidate)

    p = sub.add_parser("status", help="Patricia live status (mem20_patricia_status)")
    _json_arg(p)
    p.set_defaults(func=cmd_status)
    return parser


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    if getattr(args, "version", False):
        print(f"mem20patriciaz {__version__}")
        return EXIT_OK
    if not getattr(args, "command", None):
        parser.error("a subcommand is required")
        return EXIT_ERROR
    try:
        return args.func(args)
    except KeyboardInterrupt:
        return EXIT_ERROR
    except Exception as exc:  # noqa: BLE001
        print(f"error: {type(exc).__name__}: {exc}", file=sys.stderr)
        return EXIT_ERROR


if __name__ == "__main__":
    sys.exit(main())
