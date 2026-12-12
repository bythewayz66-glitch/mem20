"""Load mem20 engine modules by explicit file path, never via sys.path.

Issue #456: handlers used to put ``MEM20_STORE_PATH`` (a user-writable
data directory, default ``~/.mem20/store``) at ``sys.path[0]`` so that
``from memory import ...`` resolved there. Any ``.py`` file in the
store then shadowed stdlib/site-packages modules and executed as code;
a planted ``store/memory.py`` became the memory engine.

The engines are repo code, not store data. This loader resolves them by
file location relative to this file (repo checkout layout, or the
installed ``mem20_runtime/mcp`` bundle where ``memory_engine`` sits in
site-packages) and registers them in ``sys.modules`` so later
``import memory`` / ``from cognitive_engine import ...`` statements in
handlers resolve from the cache. The store directory is never added to
``sys.path`` and no module is ever loaded from it. Data still lives
under ``MEM20_STORE_PATH``; the engine reads that itself.
"""

from __future__ import annotations

import importlib.util
import os
import sys
from pathlib import Path

_MCP_DIR = Path(__file__).resolve().parent
# Checkout: <repo>/mcp/engine_loader.py -> <repo>
# Installed: <site-packages>/mem20_runtime/mcp/engine_loader.py -> <site-packages>
_ROOTS = (_MCP_DIR.parent, _MCP_DIR.parent.parent)


def _load_by_path(name: str, candidates: list[Path]):
    existing = sys.modules.get(name)
    if existing is not None:
        existing_file = getattr(existing, "__file__", None)
        if existing_file and Path(existing_file).resolve() in {
            c.resolve() for c in candidates if c.is_file()
        }:
            return existing
    for path in candidates:
        if not path.is_file():
            continue
        spec = importlib.util.spec_from_file_location(name, path)
        if spec is None or spec.loader is None:
            continue
        mod = importlib.util.module_from_spec(spec)
        sys.modules[name] = mod
        spec.loader.exec_module(mod)
        return mod
    raise ImportError(
        f"{name} not found at any of: " + ", ".join(str(c) for c in candidates)
    )


def load_memory_engine():
    """Return the memory engine module, registered as ``sys.modules['memory']``."""
    candidates = [root / "memory_engine" / "memory.py" for root in _ROOTS]
    loaded = sys.modules.get("memory_engine.memory")
    if loaded is not None and getattr(loaded, "__file__", None):
        if Path(loaded.__file__).resolve() in {
            c.resolve() for c in candidates if c.is_file()
        }:
            sys.modules.setdefault("memory", loaded)
            return loaded
    return _load_by_path("memory", candidates)


def load_cognitive_engine():
    """Return cog/cognitive_engine.py, registered as ``cognitive_engine``.

    ``MEM20_COG_PATH`` may point at an alternate cog directory; only the
    single ``cognitive_engine.py`` file inside it is loaded, by path —
    the directory itself never goes on ``sys.path``.
    """
    candidates = []
    cog_path = os.environ.get("MEM20_COG_PATH")
    if cog_path:
        candidates.append(Path(cog_path) / "cognitive_engine.py")
    candidates += [root / "cog" / "cognitive_engine.py" for root in _ROOTS]
    # cognitive_engine imports the memory engine and repo-root llm.py;
    # make sure `memory` is the real engine before it loads.
    load_memory_engine()
    return _load_by_path("cognitive_engine", candidates)
