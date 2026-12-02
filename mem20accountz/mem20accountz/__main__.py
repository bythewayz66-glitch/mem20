"""``mem20-account`` — operate the customer account store.

Passwords are never a command-line argument and never logged. When stdin is
a pipe (the way automation and SSH pass a password in), one line is read from
it. When stdin is a terminal, the password is prompted for twice with
``getpass`` so it is never echoed.

Usage::

    mem20-account create --username Jammee [--email jammee@example.com]
    mem20-account set-email --username Jammee --email jammee@example.com
    mem20-account grant --username Jammee --all
    mem20-account grant --username Jammee --entitlement team
    mem20-account revoke --username Jammee --entitlement team
    mem20-account list
    mem20-account show --username Jammee
    mem20-account check --username Jammee
    mem20-account entitlements
"""

from __future__ import annotations

import argparse
import getpass
import json
import sys

from . import entitlements as entitlements_mod
from .accounts import AccountError, AccountStore
from .passwords import PasswordError


def _read_password(prompt: str, confirm: bool = False) -> str:
    if not sys.stdin.isatty():
        line = sys.stdin.readline()
        if not line:
            raise PasswordError("no password was provided on stdin")
        return line.rstrip("\r\n")
    first = getpass.getpass(prompt)
    if confirm:
        second = getpass.getpass("Repeat password: ")
        if first != second:
            raise PasswordError("passwords do not match")
    return first


def _store(args: argparse.Namespace) -> AccountStore:
    return AccountStore(args.store_dir)


def _cmd_create(args: argparse.Namespace) -> int:
    password = _read_password("Password: ", confirm=True)
    account = _store(args).create(args.username, password, email=args.email or "")
    print(json.dumps(account, indent=2))
    return 0


def _cmd_set_email(args: argparse.Namespace) -> int:
    account = _store(args).set_email(args.username, args.email)
    print(json.dumps(account, indent=2))
    return 0


def _cmd_list(args: argparse.Namespace) -> int:
    print(json.dumps(_store(args).list_accounts(), indent=2))
    return 0


def _cmd_show(args: argparse.Namespace) -> int:
    account = _store(args).get(args.username)
    if account is None:
        print(f"no such account: {args.username}", file=sys.stderr)
        return 1
    print(json.dumps(account, indent=2))
    return 0


def _cmd_grant(args: argparse.Namespace) -> int:
    store = _store(args)
    if args.all:
        account = store.grant_all(args.username)
    else:
        account = store.grant(args.username, args.entitlement)
    print(json.dumps(account, indent=2))
    return 0


def _cmd_revoke(args: argparse.Namespace) -> int:
    account = _store(args).revoke(args.username, args.entitlement)
    print(json.dumps(account, indent=2))
    return 0


def _cmd_check(args: argparse.Namespace) -> int:
    password = _read_password("Password: ")
    result = _store(args).authenticate(args.username, password)
    print(result.reason)
    return 0 if result.ok else 1


def _cmd_entitlements(args: argparse.Namespace) -> int:
    items = [e.as_dict() for e in entitlements_mod.load_catalog()]
    print(json.dumps(items, indent=2))
    return 0


def _cmd_set_password(args: argparse.Namespace) -> int:
    password = _read_password("New password: ", confirm=True)
    account = _store(args).set_password(args.username, password)
    print(json.dumps(account, indent=2))
    return 0


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="mem20-account", description="mem20 customer accounts and entitlements"
    )
    parser.add_argument(
        "--store-dir",
        default=None,
        help="account store directory (default: estate store/accounts)",
    )
    sub = parser.add_subparsers(dest="command", required=True)

    create = sub.add_parser("create", help="create an account (password via stdin or prompt)")
    create.add_argument("--username", required=True)
    create.add_argument("--email", default="")
    create.set_defaults(func=_cmd_create)

    set_email = sub.add_parser("set-email", help="set the email on an account")
    set_email.add_argument("--username", required=True)
    set_email.add_argument("--email", required=True)
    set_email.set_defaults(func=_cmd_set_email)

    list_p = sub.add_parser("list", help="list accounts (no password hashes)")
    list_p.set_defaults(func=_cmd_list)

    show = sub.add_parser("show", help="show one account")
    show.add_argument("--username", required=True)
    show.set_defaults(func=_cmd_show)

    grant = sub.add_parser("grant", help="grant an entitlement, or --all")
    grant.add_argument("--username", required=True)
    grant.add_argument("--entitlement", default=None)
    grant.add_argument("--all", action="store_true")
    grant.set_defaults(func=_cmd_grant)

    revoke = sub.add_parser("revoke", help="revoke one entitlement")
    revoke.add_argument("--username", required=True)
    revoke.add_argument("--entitlement", required=True)
    revoke.set_defaults(func=_cmd_revoke)

    check = sub.add_parser("check", help="verify a password (reads from stdin or prompt)")
    check.add_argument("--username", required=True)
    check.set_defaults(func=_cmd_check)

    ent = sub.add_parser("entitlements", help="list the entitlement catalog")
    ent.set_defaults(func=_cmd_entitlements)

    set_pw = sub.add_parser("set-password", help="change an account password")
    set_pw.add_argument("--username", required=True)
    set_pw.set_defaults(func=_cmd_set_password)

    return parser


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    if args.command == "grant" and not args.all and not args.entitlement:
        parser.error("grant needs --entitlement or --all")
    try:
        return args.func(args)
    except (AccountError, PasswordError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
