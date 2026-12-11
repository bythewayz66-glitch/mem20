"""#471: candy/mcp_tools modules must gate honestly, never fake success.

candy/ is quarantine (candy/README.md): the estate must not register
MCP tools from there. Every module in candy/mcp_tools/ must therefore
declare STATUS="not_implemented_quarantined" and refuse registration
with NotImplementedError. This test loads each module by path (candy
is deliberately not on the estate import path) and checks the gate.
"""

from __future__ import annotations

import importlib.util
from pathlib import Path

import pytest

TOOLS_DIR = Path(__file__).resolve().parent.parent / "candy" / "mcp_tools"
MODULE_FILES = sorted(TOOLS_DIR.glob("*_tools.py"))


def _load(path: Path):
    spec = importlib.util.spec_from_file_location(f"candy_gate_{path.stem}", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def test_all_19_modules_present():
    assert len(MODULE_FILES) == 19


@pytest.mark.parametrize("path", MODULE_FILES, ids=lambda p: p.name)
def test_module_gates_honestly(path: Path):
    module = _load(path)
    assert module.STATUS == "not_implemented_quarantined"
    assert module.PACKAGE
    with pytest.raises(NotImplementedError, match="not implemented"):
        module.register_tools()


def test_mixed_initiative_helpers_never_fake_success():
    module = _load(TOOLS_DIR / "mixedinitiativefocusenginez_tools.py")
    try:
        result = module.focus_engine_score({})
    except NotImplementedError:
        return  # quarantined domain not importable: honest refusal
    assert isinstance(result, float)  # real domain answered
