"""CLI for mem20retrycircuitbreakerz.

Usage examples::

    mem20-retry-circuit-breaker record-failure --job job-1 --stage design --error "boom"
    mem20-retry-circuit-breaker should-retry --job job-1 --stage design
    mem20-retry-circuit-breaker state --job job-1 --stage design
    mem20-retry-circuit-breaker reset --job job-1 --stage design --reason "fixed upstream"
    mem20-retry-circuit-breaker status
    mem20-retry-circuit-breaker events --limit 20

State and event paths default to ``~/.mem20/retrycircuitbreakerz/`` and can
be overridden with ``MEM20_RETRY_BREAKER_STATE_PATH`` /
``MEM20_RETRY_BREAKER_EVENTS_PATH``, or ``--state-path`` / ``--events-path``.

``should-retry`` exits 0 when a retry is allowed and 3 when the breaker is
open (retries halted), so a runner can gate on the exit code directly.
"""

from __future__ import annotations

import argparse
import json
import sys

from .breaker import DEFAULT_THRESHOLD, DEFAULT_WINDOW_SECONDS, RetryCircuitBreaker

EXIT_RETRY_HALTED = 3


def _breaker(args: argparse.Namespace) -> RetryCircuitBreaker:
    return RetryCircuitBreaker(
        threshold=args.threshold,
        window_seconds=args.window_seconds,
        state_path=args.state_path,
        events_path=args.events_path,
    )


def _emit(payload: object) -> None:
    print(json.dumps(payload, indent=2, default=str))


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        prog="mem20-retry-circuit-breaker",
        description="Retry circuit breaker for Teamz job stages.",
    )
    parser.add_argument("--threshold", type=int, default=DEFAULT_THRESHOLD)
    parser.add_argument("--window-seconds", type=float, default=DEFAULT_WINDOW_SECONDS)
    parser.add_argument("--state-path", default=None)
    parser.add_argument("--events-path", default=None)
    sub = parser.add_subparsers(dest="command", required=True)

    p = sub.add_parser("record-failure", help="Record one stage failure.")
    p.add_argument("--job", required=True)
    p.add_argument("--stage", required=True)
    p.add_argument("--error", default="")

    p = sub.add_parser("record-success", help="Record one stage success (clears the failure window).")
    p.add_argument("--job", required=True)
    p.add_argument("--stage", required=True)

    p = sub.add_parser("should-retry", help="Ask whether a retry is allowed (exit 3 when halted).")
    p.add_argument("--job", required=True)
    p.add_argument("--stage", required=True)

    p = sub.add_parser("state", help="Show the breaker state for one (job, stage).")
    p.add_argument("--job", required=True)
    p.add_argument("--stage", required=True)

    p = sub.add_parser("reset", help="Manually reset (close) an open breaker.")
    p.add_argument("--job", required=True)
    p.add_argument("--stage", required=True)
    p.add_argument("--reason", default="")

    sub.add_parser("status", help="Show the estate-wide breaker summary.")

    p = sub.add_parser("events", help="Show recent events from the orchestration log.")
    p.add_argument("--limit", type=int, default=50)

    args = parser.parse_args(argv)
    breaker = _breaker(args)
    try:
        if args.command == "record-failure":
            _emit(breaker.record_failure(args.job, args.stage, error=args.error))
        elif args.command == "record-success":
            _emit(breaker.record_success(args.job, args.stage))
        elif args.command == "should-retry":
            allowed = breaker.should_retry(args.job, args.stage)
            _emit({"job": args.job, "stage": args.stage, "should_retry": allowed})
            return 0 if allowed else EXIT_RETRY_HALTED
        elif args.command == "state":
            _emit(breaker.state(args.job, args.stage))
        elif args.command == "reset":
            _emit(breaker.reset(args.job, args.stage, reason=args.reason))
        elif args.command == "status":
            _emit(breaker.status())
        elif args.command == "events":
            _emit(breaker.recent_events(limit=args.limit))
    except ValueError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
