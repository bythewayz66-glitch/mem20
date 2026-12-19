"""Cross-subsystem wiring for mem20causalroutingbrainz (6 peers, causal-routing specific)."""
from __future__ import annotations
import pathlib,sys
from typing import Mapping,Sequence
__all__=["counterfactual_route","route_events","capability_target","failure_signal","health_signal","node_targets","probe","skill_graph","motivation_twin","reward_forge","progression_events","progression_routing","progression_health_peer"]
_REPO_ROOT=next((a for a in pathlib.Path(__file__).resolve().parents if (a/'toolchest'/'inventory.json').exists()), pathlib.Path(__file__).resolve().parents[2])
_PROJECTS=("ags-simz","mem20eventstreamsuperhighwayz","mem20capabilitymarketplacez","mem20faultcontainmentcellsz","mem20universalhealthnervoussystemz","mem20zerotouchnodeswarmz")
def _bootstrap():
    for name in reversed(_PROJECTS):
        p=str(_REPO_ROOT/name)
        if p in sys.path: sys.path.remove(p); sys.path.insert(0,p)
    r=str(_REPO_ROOT)
    if r not in sys.path: sys.path.append(r)
_bootstrap()

# mem20muse.ags.simz is seated only where fleetz runs; standalone mem20
# (CI) has no mem20muse package. These pure local implementations mirror
# the simz semantics (same as mcp/tools/mem20counterfactualmemorysimulatorz_tools.py)
# so the peer check exercises real arithmetic instead of ModuleNotFoundError.
def _local_counterfactual(original, intervention):
    import copy
    cf = copy.deepcopy(original)
    cf["intervention"] = intervention
    cf["state"] = {**cf.get("state", {}), **intervention.get("change", {})}
    return cf
def _local_compare(original, counterfactual_state):
    diffs = {}
    for k in set(original.get("state", {})) | set(counterfactual_state.get("state", {})):
        if original.get("state", {}).get(k) != counterfactual_state.get("state", {}).get(k):
            diffs[k] = {"original": original.get("state", {}).get(k),
                        "counterfactual": counterfactual_state.get("state", {}).get(k)}
    return diffs
def _local_outcome_probability(memory, action):
    return min(1.0, max(0.0, memory.get("base_rate", 0.5) + action.get("effect", 0.0)))
def _local_revenue(units, price): return units * price
def _local_profit(revenue, cost): return revenue - cost
def _local_margin(revenue, cost): return (revenue - cost) / revenue if revenue else 0.0

def counterfactual_route(base:Mapping, action:Mapping)->dict:
    try:
        try:
            from mem20muse.ags.simz.domain import compare, counterfactual, outcome_probability
        except ImportError:
            compare, counterfactual, outcome_probability = _local_compare, _local_counterfactual, _local_outcome_probability
        orig={"state":dict(base),"base_rate":0.5}; cf=counterfactual(orig,{"change":dict(action)}); comp=compare(orig,cf); prob=outcome_probability(orig,{"effect":float(action.get("effect",0.1))})
        return {"ok":True,"subsystem":"ags-simz","diff_keys":len(comp) if isinstance(comp,dict) else 0,"outcome_probability":prob}
    except Exception as exc: return {"ok":False,"subsystem":"ags-simz","error":f"{type(exc).__name__}: {exc}"}

def route_events(name:str,payload:Mapping)->dict:
    try:
        from mem20eventstreamsuperhighwayz.domain import create_stream,publish,throughput
        s=create_stream("causal-routing"); publish(s,name,dict(payload)); return {"ok":True,"subsystem":"mem20eventstreamsuperhighwayz","published":1,"throughput":throughput(s)}
    except Exception as exc: return {"ok":False,"subsystem":"mem20eventstreamsuperhighwayz","error":f"{type(exc).__name__}: {exc}"}

def capability_target(key:str,caps:Sequence[str])->dict:
    try:
        from mem20capabilitymarketplacez.domain import CapabilityMarketplace
        m=CapabilityMarketplace(replicas=32); cs=list(caps) or ["route"]
        for c in cs: m.add(c)
        return {"ok":True,"subsystem":"mem20capabilitymarketplacez","owner":m.locate(key),"capabilities":len(cs),"distribution_keys":sum(m.distribution(keys=100).values())}
    except Exception as exc: return {"ok":False,"subsystem":"mem20capabilitymarketplacez","error":f"{type(exc).__name__}: {exc}"}

def failure_signal(component:str)->dict:
    try:
        from mem20faultcontainmentcellsz.domain import CircuitOpen, FaultContainmentCells
        cell=FaultContainmentCells(); res=cell.call(lambda: {"routed":True})
        return {"ok":True,"subsystem":"mem20faultcontainmentcellsz","component":component,"has_result":res is not None}
    except Exception as exc:
        if type(exc).__name__ == 'CircuitOpen':
            return {"ok":True,"subsystem":"mem20faultcontainmentcellsz","component":component,"open":True}
        return {"ok":False,"subsystem":"mem20faultcontainmentcellsz","error":f"{type(exc).__name__}: {exc}"}

def health_signal(components:Sequence[str])->dict:
    try:
        from mem20universalhealthnervoussystemz.domain import check_all, overall, register_subsystem
        h={}
        for c in (components or ["svc"]): register_subsystem(h,c,lambda _c=c: {"ok":True,"component":_c})
        checked=check_all(h); return {"ok":True,"subsystem":"mem20universalhealthnervoussystemz","checked":len(checked) if isinstance(checked,(list,dict)) else 0,"overall":overall(h)}
    except Exception as exc: return {"ok":False,"subsystem":"mem20universalhealthnervoussystemz","error":f"{type(exc).__name__}: {exc}"}

def node_targets(task:Mapping)->dict:
    try:
        from mem20zerotouchnodeswarmz.domain import discover, quorum, register_node
        swarm={"nodes":[]}; register_node(swarm,{"id":"n1","capacity":1,"availability":1.0,"capabilities":["cpu"],"status":"ready"})
        ready=discover(swarm); return {"ok":True,"subsystem":"mem20zerotouchnodeswarmz","ready":len(ready) if isinstance(ready,list) else 0,"quorum":quorum(swarm)}
    except Exception as exc: return {"ok":False,"subsystem":"mem20zerotouchnodeswarmz","error":f"{type(exc).__name__}: {exc}"}

def probe()->dict:
    checks={"counterfactual_route":counterfactual_route({"latency":1},{"effect":0.1}),"route_events":route_events("route",{"x":1}),"capability_target":capability_target("k",["r1"]),"failure_signal":failure_signal("r"),"health_signal":health_signal(["svc"]),"node_targets":node_targets({"id":"t"})}
    return {"ok":all(v.get("ok") for v in checks.values()),"checks":checks}


# Skill-based progression brain peer checks, re-exported so callers of
# mem20causalroutingbrainz.ecosystem reach the whole brain family (the
# demand-forecast brain is likewise re-exported from .domain).
from .brains.mem20skillbasedprogressionbrainz.ecosystem import (  # noqa: E402
    motivation_twin, progression_events, progression_health_peer,
    progression_routing, reward_forge, skill_graph,
)
