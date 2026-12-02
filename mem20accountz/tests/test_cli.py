"""CLI: create/grant/list/check go through the store, passwords via stdin."""

from __future__ import annotations

import json

import pytest

from mem20accountz.__main__ import main
from mem20accountz.accounts import AccountStore


@pytest.fixture()
def store_dir(tmp_path, monkeypatch):
    directory = str(tmp_path / "accounts")
    monkeypatch.setenv("MEM20ACCOUNTZ_STORE_DIR", directory)
    return directory


def _run(argv, stdin, capsys):
    import io
    import sys

    old_stdin = sys.stdin
    sys.stdin = io.StringIO(stdin)
    try:
        code = main(argv)
    finally:
        sys.stdin = old_stdin
    return code, capsys.readouterr()


def test_create_grant_all_and_check_via_cli(store_dir, capsys):
    code, out = _run(["create", "--username", "Jammee"], "cli-password-1\n", capsys)
    assert code == 0
    account = json.loads(out.out)
    assert account["username"] == "Jammee"

    code, out = _run(["grant", "--username", "Jammee", "--all"], "", capsys)
    assert code == 0
    assert len(json.loads(out.out)["entitlements"]) == 46

    code, out = _run(["check", "--username", "Jammee"], "cli-password-1\n", capsys)
    assert code == 0 and out.out.strip() == "ok"

    code, out = _run(["check", "--username", "Jammee"], "wrong-password-1\n", capsys)
    assert code == 1 and out.out.strip() == "wrong_password"


def test_cli_create_refuses_a_duplicate(store_dir, capsys):
    _run(["create", "--username", "Jammee"], "cli-password-1\n", capsys)
    code, out = _run(["create", "--username", "Jammee"], "other-password-1\n", capsys)
    assert code == 1
    assert "already exists" in out.err


def test_cli_list_and_show(store_dir, capsys):
    AccountStore(store_dir).create("Jammee", "cli-password-1")
    code, out = _run(["list"], "", capsys)
    assert code == 0
    assert [a["username"] for a in json.loads(out.out)] == ["Jammee"]
    assert "password_hash" not in out.out

    code, out = _run(["show", "--username", "Jammee"], "", capsys)
    assert code == 0
    assert json.loads(out.out)["username"] == "Jammee"

    code, out = _run(["show", "--username", "Nobody"], "", capsys)
    assert code == 1


def test_cli_entitlements_lists_the_real_catalog(store_dir, capsys):
    code, out = _run(["entitlements"], "", capsys)
    assert code == 0
    items = json.loads(out.out)
    assert len(items) == 46
    assert {item["id"] for item in items} >= {"team", "hosted-personal"}


def test_cli_grant_refuses_unknown_entitlement(store_dir, capsys):
    AccountStore(store_dir).create("Jammee", "cli-password-1")
    code, out = _run(
        ["grant", "--username", "Jammee", "--entitlement", "nope"], "", capsys
    )
    assert code == 1
    assert "unknown entitlement" in out.err


def test_cli_create_with_email_and_set_email(store_dir, capsys):
    code, out = _run(
        ["create", "--username", "Jammee", "--email", "Jammee@Example.test"],
        "cli-password-1\n",
        capsys,
    )
    assert code == 0
    assert json.loads(out.out)["email"] == "jammee@example.test"

    code, out = _run(
        ["set-email", "--username", "Jammee", "--email", "new@example.test"], "", capsys
    )
    assert code == 0
    assert json.loads(out.out)["email"] == "new@example.test"


def test_cli_create_refuses_a_bad_email(store_dir, capsys):
    code, out = _run(
        ["create", "--username", "Jammee", "--email", "not-an-email"],
        "cli-password-1\n",
        capsys,
    )
    assert code == 1
    assert "valid email" in out.err
