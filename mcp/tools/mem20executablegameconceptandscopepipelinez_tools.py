"""mem20executablegameconceptandscopepipelinez MCP tools.

Creative Corps member (Wave 1): the game concept & scope pipeline.
Tools call the member's real domain/concept/ecosystem modules — no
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
    import mem20ccorpz.members.mem20executablegameconceptandscopepipelinez.domain as domain  # type: ignore
    import mem20ccorpz.members.mem20executablegameconceptandscopepipelinez.concept as concept  # type: ignore
    import mem20ccorpz.members.mem20executablegameconceptandscopepipelinez.ecosystem as ecosystem  # type: ignore
    return {"domain": domain, "concept": concept, "ecosystem": ecosystem}


def _d(v):
    return json.dumps(v, indent=2, default=str)


class ExecutableGameConceptAndScopePipelinezToolsMixin:
    def register_executablegameconceptandscopepipelinez_tools(self):
        if not MCP_SDK_AVAILABLE:
            return
        self.tools["gameconcept_analyse"] = mt.Tool(
            name="gameconcept_analyse", title="Game Concept Analyse",
            description="Analyse a game concept brief with mem20executablegameconceptandscopepipelinez: contradictions, scope findings, verdict, and GDD.",
            inputSchema={"type": "object", "properties": {
                "brief": {"type": "object", "description": "Concept brief (title, pitch, core_loop, features, risks, milestones, success_criteria)."},
                "budget_days": {"type": "number", "description": "Budget in days for scope control."}},
                "required": ["brief", "budget_days"]})
        self.tools["gameconcept_score"] = mt.Tool(
            name="gameconcept_score", title="Game Concept Score",
            description="Score a game concept with mem20executablegameconceptandscopepipelinez: concept score, scope estimate, feasibility, risks, pipeline stage.",
            inputSchema={"type": "object", "properties": {
                "concept": {"type": "object", "description": "Concept dict (innovation, market_fit, feasibility, features, complexity, team_size)."}},
                "required": ["concept"]})
        self.tools["gameconcept_status"] = mt.Tool(
            name="gameconcept_status", title="Game Concept Status",
            description="Probe the six peer signals of mem20executablegameconceptandscopepipelinez (production control, studio ops, growth feasibility, software foundry, game studio, microsaas foundry).",
            inputSchema={"type": "object", "properties": {}})

    async def _gameconcept_analyse(self, args: Dict[str, Any]) -> str:
        try:
            mods = _load()
            return _d(mods["concept"].analyse(args["brief"], float(args["budget_days"])))
        except Exception as e:
            return _d({"ok": False, "error": str(e)})

    async def _gameconcept_score(self, args: Dict[str, Any]) -> str:
        try:
            mods = _load()
            dom = mods["domain"]
            concept = args["concept"]
            return _d({
                "ok": True,
                "concept_score": dom.concept_score(concept),
                "scope": dom.scope_estimate(concept),
                "feasibility": dom.feasibility_check(concept),
                "risk_assessment": dom.risk_assessment(concept),
                "pipeline_stage": dom.pipeline_stage(concept),
            })
        except Exception as e:
            return _d({"ok": False, "error": str(e)})

    async def _gameconcept_status(self, args: Dict[str, Any]) -> str:
        try:
            return _d(_load()["ecosystem"].probe())
        except Exception as e:
            return _d({"ok": False, "error": str(e)})
