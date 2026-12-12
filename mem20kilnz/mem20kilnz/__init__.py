"""KilNZ — the native mem20 3D subsystem.

AI-first: the agent is the caller. Every engine capability is an op reachable
over JSON-RPC, and this package is the client, the build harness for the native
kernel, and the pipeline that turns a brief into a verified asset.

Standard library only. The engine is a C++ binary this package owns: shipped
prebuilt inside the wheel (v4.5 slice 7), or built from the source beside
this package in a checkout.
"""
from __future__ import annotations

# v4.5 is in progress (further slices remain), so the
# package version is a dev version of 4.5.0, not a release claim. The stale
# 1.5.0 this replaces dated from the v1.5 release (Dec 8, 2026). Publish day
# bumps this and pyproject.toml to 4.5.0 together — a test pins them equal.
__version__ = "4.5.0.dev0"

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
