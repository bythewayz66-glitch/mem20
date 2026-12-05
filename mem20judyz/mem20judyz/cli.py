"""Command-line interface for mem20judyz.

Every subcommand inspects real files: the candidate, the repo tree, and the
stored attestation records. A check that cannot run exits non-zero with a
real error rather than reporting a pass.
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

from . import __version__, attest
from .model import find_estate_root

EXIT_OK = 0
EXIT_FINDINGS = 1
EXIT_ERROR = 2


def find_root(start: str | Path | None = None) -> Path:
    """Estate root for CLI use (see mem20judyz.model.find_estate_root)."""
    return find_estate_root(start)


def _emit(payload: dict, as_json: bool, human: str) -> None:
    if as_json:
        print(json.dumps(payload, indent=2, default=str))
    else:
        print(human)


def cmd_attest(args) -> int:
    root = find_root(args.root)
    try:
        record = attest.attest_candidate(args.candidate, root,
                               store_dir=args.store or None)
    except ValueError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return EXIT_ERROR
    failed = [c for c in record.checks if not c.passed]
    lines = [f"  {'FAIL' if not c.passed else 'OK  '} {c.name:20s} {c.detail}"
             for c in record.checks]
    human = (f"Judy attestation {record.id}: {record.verdict}\n"
             f"  candidate: {args.candidate}\n"
             f"  sha256: {record.candidate_sha256}\n"
             + "\n".join(lines))
    _emit({"ok": record.verdict == "pass", "attestation": record.as_dict()},
          args.json, human)
    return EXIT_OK if record.verdict == "pass" else EXIT_FINDINGS


def cmd_verify(args) -> int:
    root = find_root(args.root)
    store = Path(args.store) if args.store else attest.attestation_store_dir(root)
    result = attest.verify_attestation(store, args.attestation_id, args.candidate)
    human = (f"attestation {args.attestation_id}: "
             f"{'VALID' if result.ok else 'INVALID'}\n  {result.reason}")
    _emit({"ok": result.ok, **result.as_dict()}, args.json, human)
    return EXIT_OK if result.ok else EXIT_FINDINGS


def cmd_status(args) -> int:
    root = find_root(args.root)
    store = Path(args.store) if args.store else attest.attestation_store_dir(root)
    records = []
    if store.is_dir():
        for path in sorted(store.glob("JUDY-*.json")):
            try:
                records.append(attest.load_attestation(store, path.stem))
            except (OSError, ValueError, KeyError):
                continue
    passed = sum(1 for r in records if r.verdict == "pass")
    lines = [f"  {r.id}  {r.verdict:4s}  {r.candidate_sha256[:12]}  "
             f"{r.candidate_path}" for r in records[-10:]]
    human = (f"Judy FSMER attestation store: {store}\n"
             f"  attestations: {len(records)} ({passed} pass, "
             f"{len(records) - passed} fail)\n"
             + ("\n".join(lines) if lines else "  (none)"))
    _emit({"ok": True, "store": str(store), "total": len(records),
           "passed": passed,
           "attestations": [r.as_dict() for r in records]},
          args.json, human)
    return EXIT_OK


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="mem20judyz",
        description="Judy / FSMER attestation: the mandatory pre-Patricia "
                    "compliance gate. Attestations are checksum-bound and "
                    "never reused.")
    parser.add_argument("--version", action="store_true",
                        help="Print the version and exit.")
    parser.add_argument("--json", action="store_true",
                        help="Machine-readable output.")
    parser.add_argument("--root", default=None,
                        help="Estate root (default: walk up to roadmaps/).")
    parser.add_argument("--store", default=None,
                        help="Attestation store dir (default: "
                             "<root>/.governance/judy/attestations).")
    sub = parser.add_subparsers(dest="command")

    def _json_arg(subparser):
        # --json is also accepted after the subcommand (SUPPRESS so a
        # top-level --json is not clobbered by the subparser default).
        subparser.add_argument("--json", action="store_true",
                               default=argparse.SUPPRESS,
                               help="Machine-readable output.")

    p = sub.add_parser("attest", help="Attest a roadmap candidate")
    _json_arg(p)
    p.add_argument("candidate", help="Path to the roadmap candidate JSON")
    p.set_defaults(func=cmd_attest)

    p = sub.add_parser("verify", help="Verify an attestation against a candidate")
    _json_arg(p)
    p.add_argument("attestation_id", help="Attestation ID, e.g. JUDY-... ")
    p.add_argument("candidate", help="Path to the candidate JSON")
    p.set_defaults(func=cmd_verify)

    p = sub.add_parser("status", help="Attestation store status")
    _json_arg(p)
    p.set_defaults(func=cmd_status)
    return parser


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    if getattr(args, "version", False):
        print(f"mem20judyz {__version__}")
        return EXIT_OK
    if not getattr(args, "command", None):
        parser.error("a subcommand is required: attest, verify, status")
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
