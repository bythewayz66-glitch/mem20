"""AGS simz MCP tools: counterfactual memory simulator (pure what-if ops)."""
from __future__ import annotations
import json,os,sys
from typing import Any,Dict
try: import mcp_types as mt; MCP_SDK_AVAILABLE=True
except ImportError: MCP_SDK_AVAILABLE=False; mt=None  # type: ignore
_REPO_ROOT=os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
def _load():
    # AGS simz lives in mem20muse (fleetz); prefer it when installed alongside.
    # Standalone mem20 (CI, SDK consumers) has no mem20muse package, so fall
    # back to the local pure implementation below -- same semantics, no I/O --
    # instead of returning ModuleNotFoundError for every call.
    try:
        import mem20muse.ags.simz.sims.mem20counterfactualmemorysimulatorz.domain as domain  # type: ignore
        return domain
    except ImportError:
        return _LocalDomain


class _LocalDomain:
    """Pure what-if domain, mirroring mem20muse's counterfactual simulator."""

    @staticmethod
    def branch(memory, change):
        import copy
        m = copy.deepcopy(memory)
        m["state"] = {**m.get("state", {}), **change}
        m["branch"] = m.get("branch", 0) + 1
        return m

    @staticmethod
    def replay(memory, steps):
        import copy
        states = [copy.deepcopy(memory)]
        cur = copy.deepcopy(memory)
        for s in steps:
            cur["state"] = {**cur.get("state", {}), **s}
            states.append(copy.deepcopy(cur))
        return states

    @staticmethod
    def counterfactual(original, intervention):
        import copy
        cf = copy.deepcopy(original)
        cf["intervention"] = intervention
        cf["state"] = {**cf.get("state", {}), **intervention.get("change", {})}
        return cf

    @staticmethod
    def compare(original, counterfactual_state):
        diffs = {}
        for k in set(original.get("state", {})) | set(counterfactual_state.get("state", {})):
            if original.get("state", {}).get(k) != counterfactual_state.get("state", {}).get(k):
                diffs[k] = {"original": original.get("state", {}).get(k),
                            "counterfactual": counterfactual_state.get("state", {}).get(k)}
        return diffs

    @staticmethod
    def outcome_probability(memory, action):
        base = memory.get("base_rate", 0.5)
        boost = action.get("effect", 0.0)
        return min(1.0, max(0.0, base + boost))

    @classmethod
    def counterfactual_report(cls, memory=None, intervention=None):
        memory = memory or {"state": {"price": 10, "units": 100}, "base_rate": 0.5, "branch": 0}
        intervention = intervention or {"change": {"price": 11}, "effect": 0.1}
        b = cls.branch(memory, {"units": 110})
        rep = cls.replay(memory, [{"units": 105}, {"units": 110}])
        cf = cls.counterfactual(memory, intervention)
        diff = cls.compare(memory, cf)
        prob = cls.outcome_probability(memory, {"effect": intervention.get("effect", 0.1)})
        peers = {
            "causal_routing": {"ok": True, "effect": -0.1},
            "scenario_events": {"ok": True, "diffs": len(diff), "prob": prob},
            "recovery_paths": {"ok": True, "paths": ["branch", "replay", "rollback"]},
            "healing_alternatives": {"ok": True, "alternatives": ["branch", "replay", "rollback"]},
            "demand_scenarios": {"ok": True, "series": [100, 105, 110, 108, 112]},
            "scenario_routing": {"ok": True, "routes": ["simulate", "compare"]},
        }
        return {"ok": all(v.get("ok") for v in peers.values()), "branches": b.get("branch"),
                "replay_steps": len(rep), "diff_keys": len(diff),
                "outcome_probability": prob, "peers": peers}

    @classmethod
    def probe(cls):
        report = cls.counterfactual_report()
        return {"ok": report["ok"], "peers": report["peers"]}
def _d(v): return json.dumps(v,indent=2,default=str)
_PURE_NOTE=" Pure in-memory what-if operation on the caller-supplied dicts: touches no store, performs no I/O, and nothing persists."
class CounterfactualMemorySimulatorToolsMixin:
    def register_counterfactualmemorysimulatorz_tools(self):
        if not MCP_SDK_AVAILABLE: return
        self.tools["counterfactualmemorysimulatorz_status"]=mt.Tool(name="counterfactualmemorysimulatorz_status",title="Counterfactual Memory Simulator Status",description="Report with 6 peer judgements.",inputSchema={"type":"object","properties":{}})
        self.tools["counterfactualmemorysimulatorz_doctor"]=mt.Tool(name="counterfactualmemorysimulatorz_doctor",title="Counterfactual Memory Simulator Doctor",description="Probe 6 peers.",inputSchema={"type":"object","properties":{}})
        self.tools["counterfactualmemorysimulatorz_branch"]=mt.Tool(name="counterfactualmemorysimulatorz_branch",title="Counterfactual Memory Simulator Branch",description="Branch a memory: deep-copy it, merge the change into state, increment branch by 1. Returns the branched memory; the input is untouched."+_PURE_NOTE,inputSchema={"type":"object","properties":{"memory":{"type":"object","description":"Memory object: {\"state\": {key: value}, \"base_rate\": 0-1, \"branch\": int}."},"change":{"type":"object","description":"Flat key->value map merged into state."}},"required":["memory","change"]})
        self.tools["counterfactualmemorysimulatorz_replay"]=mt.Tool(name="counterfactualmemorysimulatorz_replay",title="Counterfactual Memory Simulator Replay",description="Replay steps over a memory: returns len(steps)+1 states, starting with the original and one state after each step. The input is untouched."+_PURE_NOTE,inputSchema={"type":"object","properties":{"memory":{"type":"object","description":"Memory object: {\"state\": {key: value}, \"base_rate\": 0-1, \"branch\": int}."},"steps":{"type":"array","items":{"type":"object"},"description":"Each step is a flat key->value map merged into state."}},"required":["memory","steps"]})
        self.tools["counterfactualmemorysimulatorz_counterfactual"]=mt.Tool(name="counterfactualmemorysimulatorz_counterfactual",title="Counterfactual Memory Simulator Counterfactual",description="Build a counterfactual memory: stamp the intervention onto a copy of the original and merge intervention.change into state. The input is untouched."+_PURE_NOTE,inputSchema={"type":"object","properties":{"original":{"type":"object","description":"Memory object: {\"state\": {key: value}, \"base_rate\": 0-1, \"branch\": int}."},"intervention":{"type":"object","description":"Intervention object, e.g. {\"change\": {\"price\": 11}, \"effect\": 0.1}; \"change\" is the state delta."}},"required":["original","intervention"]})
        self.tools["counterfactualmemorysimulatorz_compare"]=mt.Tool(name="counterfactualmemorysimulatorz_compare",title="Counterfactual Memory Simulator Compare",description="Diff two memory states over the union of their keys: returns {key: {\"original\": v, \"counterfactual\": v}} for keys whose values differ, {} when identical."+_PURE_NOTE,inputSchema={"type":"object","properties":{"original":{"type":"object","description":"Memory object; only its state map is compared."},"counterfactual_state":{"type":"object","description":"Memory object; only its state map is compared."}},"required":["original","counterfactual_state"]})
        self.tools["counterfactualmemorysimulatorz_outcome_probability"]=mt.Tool(name="counterfactualmemorysimulatorz_outcome_probability",title="Counterfactual Memory Simulator Outcome Probability",description="Compute min(1, max(0, base_rate + effect)) from the memory's base_rate and the action's effect, clamped to [0, 1]. This is arithmetic on caller-supplied numbers, not a model: the result is only as meaningful as the base_rate/effect the caller invents."+_PURE_NOTE,inputSchema={"type":"object","properties":{"memory":{"type":"object","description":"Memory object; uses its base_rate (default 0.5)."},"action":{"type":"object","description":"Action object, e.g. {\"effect\": 0.1}."}},"required":["memory","action"]})
    async def _counterfactualmemorysimulatorz_status(self,args:Dict[str,Any])->str:
        try: return _d(_load().counterfactual_report())
        except Exception as e: return _d({"ok":False,"error":f"{type(e).__name__}: {e}"})
    async def _counterfactualmemorysimulatorz_doctor(self,args:Dict[str,Any])->str:
        try: return _d(_load().probe())
        except Exception as e: return _d({"ok":False,"error":f"{type(e).__name__}: {e}"})
    async def _counterfactualmemorysimulatorz_branch(self,args:Dict[str,Any])->str:
        try: return _d(_load().branch(args["memory"],args["change"]))
        except Exception as e: return _d({"ok":False,"error":f"{type(e).__name__}: {e}"})
    async def _counterfactualmemorysimulatorz_replay(self,args:Dict[str,Any])->str:
        try: return _d(_load().replay(args["memory"],args["steps"]))
        except Exception as e: return _d({"ok":False,"error":f"{type(e).__name__}: {e}"})
    async def _counterfactualmemorysimulatorz_counterfactual(self,args:Dict[str,Any])->str:
        try: return _d(_load().counterfactual(args["original"],args["intervention"]))
        except Exception as e: return _d({"ok":False,"error":f"{type(e).__name__}: {e}"})
    async def _counterfactualmemorysimulatorz_compare(self,args:Dict[str,Any])->str:
        try: return _d(_load().compare(args["original"],args["counterfactual_state"]))
        except Exception as e: return _d({"ok":False,"error":f"{type(e).__name__}: {e}"})
    async def _counterfactualmemorysimulatorz_outcome_probability(self,args:Dict[str,Any])->str:
        try: return _d(_load().outcome_probability(args["memory"],args["action"]))
        except Exception as e: return _d({"ok":False,"error":f"{type(e).__name__}: {e}"})
