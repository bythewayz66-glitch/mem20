"""Wheel packaging must ship the MCP server (issue #458).

The server lives in the repo-root ``mcp/`` script directory. It ships in
the wheel as ``mem20_runtime/mcp/`` via setuptools ``package-dir``
mapping, never as an importable top-level ``mcp`` package (that would
shadow the ``mcp`` SDK). These tests pin that declaration against the
live ``mcp/`` tree so a new server subpackage cannot silently drop out
of the wheel again.
"""

from __future__ import annotations

import sys
import tomllib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))


def _setuptools_config() -> dict:
    with open(ROOT / "pyproject.toml", "rb") as fh:
        return tomllib.load(fh)["tool"]["setuptools"]


def test_mcp_server_mapped_into_mem20_runtime() -> None:
    cfg = _setuptools_config()
    assert "mem20_runtime" in cfg["packages"]
    assert "mem20_runtime.mcp" in cfg["packages"]
    assert cfg["package-dir"]["mem20_runtime.mcp"] == "mcp"
    # The server must never ship as a top-level `mcp` package.
    assert "mcp" not in cfg["packages"]


def test_every_mcp_subpackage_is_shipped() -> None:
    cfg = _setuptools_config()
    shipped = {
        cfg["package-dir"][pkg]
        for pkg in cfg["packages"]
        if pkg in cfg.get("package-dir", {})
    }
    for sub in sorted((ROOT / "mcp").iterdir()):
        if not sub.is_dir() or sub.name in {"tests", "__pycache__"}:
            continue
        if any(sub.glob("*.py")):
            assert f"mcp/{sub.name}" in shipped, (
                f"mcp/{sub.name} has Python modules but is not mapped "
                "into the wheel"
            )


def test_py_modules_exist_on_disk() -> None:
    cfg = _setuptools_config()
    for mod in cfg["py-modules"]:
        assert (ROOT / f"{mod}.py").is_file(), (
            f"py-modules lists {mod!r} but {mod}.py does not exist; "
            "setuptools silently drops it from the wheel"
        )


def test_launcher_finds_bundled_server_in_checkout() -> None:
    import launcher

    mcp_dir = Path(launcher._mcp_dir())
    assert (mcp_dir / "mcp_server.py").is_file()
    assert (mcp_dir / "server.py").is_file()
