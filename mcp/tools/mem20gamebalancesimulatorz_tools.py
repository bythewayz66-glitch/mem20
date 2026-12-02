"""mem20gamebalancesimulatorz MCP tools.

Creative Corps member (Wave 1): the game balance simulator.
Tools call the member's real domain/ecosystem modules — no
re-implementation, no canned data.
"""
from __future__ import annotations
import json, os, sys
from typing import Any, Dict
try:
    import mcp_types as mt
    MCP_SDK_AVAILABLE = True
except ImportError:
    MCP_SDK_AVAILABLE = False
    mt = None  # type: ignore
_REPO_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def _load():
    p = os.path.join(_REPO_ROOT, "mem20ccorpz")
    if p not in sys.path:
        sys.path.insert(0, p)
    import mem20ccorpz.members.mem20gamebalancesimulatorz.domain as domain  # type: ignore
    import mem20ccorpz.members.mem20gamebalancesimulatorz.ecosystem as ecosystem  # type: ignore
    return {"domain": domain, "ecosystem": ecosystem}


def _d(v):
    return json.dumps(v, indent=2, default=str)


class GameBalanceSimulatorzToolsMixin:
    def register_gamebalancesimulatorz_tools(self):
        if not MCP_SDK_AVAILABLE:
            return
        self.tools["gamebalance_simulate"] = mt.Tool(
            name="gamebalance_simulate", title="Game Balance Simulate",
            description="Run a deterministic seeded Monte Carlo balance simulation with mem20gamebalancesimulatorz: distributions, outliers, sensitivity, and balance diagnostics.",
            inputSchema={"type": "object", "properties": {
                "config": {"type": "object", "description": "Combat/progression/economy config override (merged over DEFAULT_CONFIG)."},
                "strategies": {"type": "array", "description": "Player strategies to simulate."},
                "runs": {"type": "integer", "description": "Runs per strategy (default 100)."},
                "seed": {"type": "integer", "description": "Seed; same seed gives the same report (default 0)."}}})
        self.tools["gamebalance_stats"] = mt.Tool(
            name="gamebalance_stats", title="Game Balance Stats",
            description="Compute balance stats with mem20gamebalancesimulatorz: DPS, TTK, economy balance, difficulty curve, balance check, win rate.",
            inputSchema={"type": "object", "properties": {
                "damage": {"type": "number", "description": "Damage per hit (default 10)."},
                "attack_speed": {"type": "number", "description": "Attacks per second (default 1)."},
                "health": {"type": "number", "description": "Health for TTK (default 100)."},
                "income": {"type": "number", "description": "Income for economy balance (default 0)."},
                "expenses": {"type": "number", "description": "Expenses for economy balance (default 0)."},
                "levels": {"type": "integer", "description": "Levels for the difficulty curve (default 3)."},
                "stats": {"type": "object", "description": "Actual stats for balance_check."},
                "targets": {"type": "object", "description": "Target stats for balance_check."},
                "simulations": {"type": "array", "description": "Simulation records ({winner: player|enemy}) for win_rate."}}})
        self.tools["gamebalance_status"] = mt.Tool(
            name="gamebalance_status", title="Game Balance Status",
            description="Probe the six peer signals of mem20gamebalancesimulatorz (skill progression, player motivation, level architecture, community challenge, skill transfer, impact rewards).",
            inputSchema={"type": "object", "properties": {}})

    async def _gamebalance_simulate(self, args: Dict[str, Any]) -> str:
        try:
            dom = _load()["domain"]
            return _d(dom.monte_carlo_balance(
                args.get("config"), args.get("strategies"),
                runs=int(args.get("runs") or 100), seed=int(args.get("seed") or 0)))
        except Exception as e:
            return _d({"ok": False, "error": str(e)})

    async def _gamebalance_stats(self, args: Dict[str, Any]) -> str:
        try:
            dom = _load()["domain"]
            damage = float(args.get("damage", 10))
            attack_speed = float(args.get("attack_speed", 1))
            dps = dom.dps(damage, attack_speed)
            return _d({
                "ok": True,
                "dps": dps,
                "ttk": dom.ttk(float(args.get("health", 100)), dps),
                "economy_balance": dom.economy_balance(
                    float(args.get("income", 0)), float(args.get("expenses", 0))),
                "difficulty_curve": dom.difficulty_curve(int(args.get("levels", 3))),
                "balance_check": dom.balance_check(
                    args.get("stats") or {}, args.get("targets") or {}),
                "win_rate": dom.win_rate(args.get("simulations") or []),
            })
        except Exception as e:
            return _d({"ok": False, "error": str(e)})

    async def _gamebalance_status(self, args: Dict[str, Any]) -> str:
        try:
            return _d(_load()["ecosystem"].probe())
        except Exception as e:
            return _d({"ok": False, "error": str(e)})
