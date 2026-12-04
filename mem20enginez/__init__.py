"""Root package shim for estate-root resolution.

Real implementation: `mem20enginez.mem20enginez`.
"""
from __future__ import annotations

import os as _os

# Ensure inner package dir is on path for submodule resolution (cli, domain, etc.)
_inner = _os.path.join(_os.path.dirname(__file__), "mem20enginez")
__path__ = [_inner] + list(__path__)  # type: ignore

# Re-export inner implementation as subpackage content at this package level.
from mem20enginez.mem20enginez import (  # noqa: F401
    MEMBERS, __version__, EngineMember, MemberStatus, RuntimePlan, RuntimeReport,
    EngineRuntimeService, ValidationError, check_member, compatibility,
    dispatch_plan, member_registry, summarize, ecosystem,
)

__all__ = [
    "MEMBERS", "__version__", "EngineMember", "MemberStatus", "RuntimePlan", "RuntimeReport",
    "EngineRuntimeService", "ValidationError", "check_member", "compatibility",
    "dispatch_plan", "member_registry", "summarize", "ecosystem",
]
