"""mem20 beta-testing runtime.

AI beta-testing of live production for edge cases. Probes run against the
real shop, store, hosted accounts, MCP gating, control plane, and docs
site, and every finding is stored with its evidence. Safe mutations only:
betaz- test accounts and synthetic signed events. Never real money, never
real charges, never real customer data.
"""

from __future__ import annotations

__version__ = "0.1.0"

MEMBERS = ("mem20betaz",)

__all__ = ["__version__", "MEMBERS"]
