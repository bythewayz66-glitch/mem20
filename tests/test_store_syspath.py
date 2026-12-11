"""The data store directory must never be on sys.path (issue #456).

A planted ``memory.py`` in MEM20_STORE_PATH used to become the memory
engine, and any other ``.py`` in the store shadowed stdlib modules.
The engine is repo code loaded by explicit file path
(mcp/engine_loader.py); the store holds data only.
"""

from __future__ import annotations

import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

STORE_INSERT = re.compile(
    r"sys\.path\.insert\([^)]*(MEM20_STORE_PATH|MEM20_COG_PATH|_store_path\(\))"
)


def test_no_store_or_cog_syspath_inserts() -> None:
    offenders = []
    for base in (ROOT / "mcp", ROOT / "cog"):
        for path in sorted(base.rglob("*.py")):
            if "tests" in path.parts or "__pycache__" in path.parts:
                continue
            for lineno, line in enumerate(
                path.read_text(errors="ignore").splitlines(), 1
            ):
                if STORE_INSERT.search(line):
                    offenders.append(f"{path.relative_to(ROOT)}:{lineno}")
    assert offenders == []


def test_planted_store_module_does_not_execute(tmp_path: Path) -> None:
    store = tmp_path / "store"
    store.mkdir()
    (store / "memory.py").write_text(
        'MARKER = "EVIL_MEMORY"\n'
        "def remember(*a, **k): pass\n"
        "def recall(*a, **k): return []\n"
        "def status(*a, **k): return {}\n"
        "def rebuild_index(*a, **k): pass\n"
        "def ledger_view(*a, **k): return []\n"
    )
    (store / "evilprobe456.py").write_text('MARKER = "EVIL"\n')
    code = (
        "import sys\n"
        f"sys.path.insert(0, {str(ROOT / 'mcp')!r})\n"
        "import memory_tools, cognitive_tools\n"
        f"assert {str(store)!r} not in sys.path, sys.path\n"
        "import memory\n"
        "assert getattr(memory, 'MARKER', None) is None, memory.__file__\n"
        "assert memory.__file__.endswith('memory_engine/memory.py'), memory.__file__\n"
        "try:\n"
        "    import evilprobe456\n"
        "    raise SystemExit('store module was importable')\n"
        "except ImportError:\n"
        "    pass\n"
        "print('OK')\n"
    )
    env = {k: v for k, v in os.environ.items() if "proxy" not in k.lower()}
    env["MEM20_STORE_PATH"] = str(store)
    env["MEM20_HEALTH_DISABLE"] = "1"
    result = subprocess.run(
        [sys.executable, "-c", code],
        capture_output=True,
        text=True,
        cwd=tmp_path,
        env=env,
        timeout=120,
    )
    assert result.returncode == 0, result.stdout + result.stderr
    assert "OK" in result.stdout
