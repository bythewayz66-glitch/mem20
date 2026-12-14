"""v4.5 slice 7 — CI, install, docs, PyPI packaging, agent skill.

These tests pin the packaging contract without network or a wheel build:
the version story is one story, the shipped skill cannot drift between
its two copies or rot into a hardcoded op list, the installer never
reaches for sudo, the bundled-binary layout resolves, and the CI
workflow that closes #546 actually runs the gates and suite. The wheel
build + clean-venv install + installer end-to-end are proven by
tools/build_wheel.py runs and the CI wheel/installer jobs, with the
measured evidence recorded in TODO.md.
"""
from __future__ import annotations

import os
import re
import stat
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
REPO = ROOT.parent


def test_version_is_one_story_and_not_stale():
    import mem20kilnz

    pyproject = (ROOT / "pyproject.toml").read_text(encoding="utf-8")
    m = re.search(r'^version = "([^"]+)"', pyproject, re.M)
    assert m, "pyproject.toml must declare a version"
    assert m.group(1) == mem20kilnz.__version__, (
        "pyproject version and __version__ must move together "
        "(publish-day bump touches both)")
    assert mem20kilnz.__version__ != "1.5.0", (
        "1.5.0 was the v1.5 release version; v4.5 must not ship under it")
    assert mem20kilnz.__version__ == "6.0.0", (
        "v6.0.0 bump (Jesse, Dec 14, 2026): v5 complete at 920 ops")
    assert (ROOT / "CHANGELOG.md").is_file()


def test_skill_copies_identical_and_discovery_first():
    packaged = ROOT / "mem20kilnz" / "skills" / "kilnz" / "SKILL.md"
    repo_copy = ROOT / "skills" / "kilnz" / "SKILL.md"
    assert packaged.is_file() and repo_copy.is_file()
    assert packaged.read_bytes() == repo_copy.read_bytes(), (
        "packaged skill and repo skill drifted; edit one, copy to the other")
    text = packaged.read_text(encoding="utf-8")
    # Discovery-first: teaches pulling the live surface, names the
    # verified entry commands, and does not hardcode an op catalogue
    # that would rot as ops are added.
    for needle in ("kiln doctor", "kiln ops", "kiln build", "kiln gate",
                   "op_names()", "gen_neural_status"):
        assert needle in text, f"skill must teach {needle}"
    assert "discovery-first" in text
    op_mentions = set(re.findall(r"`([a-z]+_[a-z_]+)`", text))
    assert len(op_mentions) <= 3, (
        f"skill names {sorted(op_mentions)} ops directly; keep it "
        "discovery-first so op additions cannot rot it")


def test_installer_is_readable_safe_and_honest():
    script = ROOT / "install.sh"
    assert script.is_file()
    text = script.read_text(encoding="utf-8")
    assert subprocess.run(["sh", "-n", str(script)]).returncode == 0
    assert "sudo" not in text.replace("never uses sudo", ""), (
        "installer must never use sudo")
    for needle in ("KILNZ_VERSION", "KILNZ_SHA256", "sha256sum",
                   "pipx", "uv tool", "kiln doctor", "uninstall"):
        assert needle in text, f"installer must handle {needle}"
    # Honest status until publish day: domain proposed, not live.
    assert "not live" in text
    assert os.access(script, os.R_OK)


def test_bundled_binary_layout_resolves(tmp_path, monkeypatch):
    from mem20kilnz import engine

    fake_pkg = tmp_path / "mem20kilnz"
    (fake_pkg / "bin").mkdir(parents=True)
    fake_bin = fake_pkg / "bin" / "kiln"
    fake_bin.write_text("#!/bin/sh\nexit 0\n", encoding="utf-8")
    fake_bin.chmod(fake_bin.stat().st_mode | stat.S_IXUSR)
    monkeypatch.setattr(engine, "bundled_binary_path", lambda: fake_bin)
    monkeypatch.delenv("KILNZ_BINARY", raising=False)
    assert engine.binary_path() == fake_bin
    info = engine.engine_info()
    assert info["binary_origin"] == "bundled"
    assert info["bundled_binary_exists"] is True


def test_kilnz_binary_override_still_wins(tmp_path, monkeypatch):
    from mem20kilnz import engine

    override = tmp_path / "my-kiln"
    override.write_text("#!/bin/sh\nexit 0\n", encoding="utf-8")
    override.chmod(override.stat().st_mode | stat.S_IXUSR)
    monkeypatch.setenv("KILNZ_BINARY", str(override))
    assert engine.binary_path() == override


def test_ci_workflow_runs_gates_suite_wheel_installer():
    workflow = REPO / ".github" / "workflows" / "kilnz.yml"
    assert workflow.is_file(), "Kilnz CI workflow missing (issue #546)"
    text = workflow.read_text(encoding="utf-8")
    for needle in ("check_op_sync.py", "check_vision_gates.py",
                   "check_doc_sync.py", "p16_acceptance.py",
                   "pytest mem20kilnz/tests/", "build_wheel.py",
                   "install.sh", "mem20kilnz/**"):
        assert needle in text, f"CI workflow must run {needle}"


def test_install_docs_lead_with_one_command_and_publish_gate():
    docs = (ROOT / "docs" / "INSTALL.md").read_text(encoding="utf-8")
    assert "pipx install mem20kilnz" in docs
    assert "not yet published" in docs
    assert "publish-day checklist" in docs.lower()
    # Platform honesty: only Linux x86_64 advertised as built.
    assert "manylinux_2_35_x86_64" in docs
    assert "Planned" in docs
