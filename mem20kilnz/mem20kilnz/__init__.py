"""KilNZ — the native mem20 3D subsystem.

AI-first: the agent is the caller. Every engine capability is an op reachable
over JSON-RPC, and this package is the client, the build harness for the native
kernel, and the pipeline that turns a brief into a verified asset.

Standard library only. The engine is a C++ binary this package owns: shipped
prebuilt inside the wheel (v4.5 slice 7), or built from the source beside
this package in a checkout.
"""
from __future__ import annotations

# v6.0.0 (Jesse, Dec 14, 2026): v5 complete (15 slices, 920 ops,
# 650/1,000 AI-only); v6 is the run to 1,000. Publish day (PyPI,
# kilnz.mem20.com) is still Jesse's separate go-ahead. A test pins
# this and pyproject.toml equal.
__version__ = "6.0.0"

from .errors import (
    EngineMissing,
    KilnError,
    OpFailed,
    ValidationFailed,
)
from .rpc import Kiln

__all__ = ["Kiln", "KilnError", "OpFailed", "EngineMissing", "ValidationFailed", "__version__"]


def engine_dir():
    """Where the C++ kernel source lives, next to this package."""
    from pathlib import Path

    return Path(__file__).resolve().parent.parent / "engine"
