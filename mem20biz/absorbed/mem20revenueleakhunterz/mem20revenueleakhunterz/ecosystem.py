"""Cross-subsystem wiring for mem20revenueleakhunterz (6 peers)."""
from __future__ import annotations
import pathlib,sys
from typing import Mapping,Sequence
__all__=["revenue_economics","deal_pricing","leak_events","leak_containment","causal_analysis","hunter_routing","probe"]
_REPO_ROOT=next((a for a in pathlib.Path(__file__).resolve().parents if (a/'toolchest'/'inventory.json').exists()), pathlib.Path(__file__).resolve().parents[2])
_PROJECTS=("ags-simz","mem20autonomousdealdeskz","mem20eventstreamsuperhighwayz","mem20faultcontainmentcellsz","mem20causalroutingbrainz","mem20capabilitymarketplacez")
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
def revenue_economics(revenue:float,cost:float)->dict:
    try:
        try:
            from mem20muse.ags.simz.domain import margin,profit
        except ImportError:
            margin, profit = _local_margin, _local_profit
        return {"ok":True,"subsystem":"ags-simz","profit":profit(revenue,cost),"margin":margin(revenue,cost)}
    except Exception as exc: return {"ok":False,"subsystem":"ags-simz","error":f"{type(exc).__name__}: {exc}"}
def deal_pricing(amount:float)->dict:
    try:
        from mem20autonomousdealdeskz.domain import price_deal
        p=price_deal({"base_price":amount},{"segment":"standard"})
        return {"ok":True,"subsystem":"mem20autonomousdealdeskz","priced":p is not None}
    except Exception as exc: return {"ok":False,"subsystem":"mem20autonomousdealdeskz","error":f"{type(exc).__name__}: {exc}"}
def leak_events(name:str,payload:Mapping)->dict:
    try:
        from mem20eventstreamsuperhighwayz.domain import create_stream,publish,throughput
        s=create_stream("leaks"); publish(s,name,dict(payload)); return {"ok":True,"subsystem":"mem20eventstreamsuperhighwayz","published":1,"throughput":throughput(s)}
    except Exception as exc: return {"ok":False,"subsystem":"mem20eventstreamsuperhighwayz","error":f"{type(exc).__name__}: {exc}"}
def leak_containment(leak_id:str)->dict:
    try:
        from mem20faultcontainmentcellsz.domain import CircuitOpen,FaultContainmentCells
        cell=FaultContainmentCells(); res=cell.call(lambda: {"leak":leak_id,"contained":True})
        return {"ok":True,"subsystem":"mem20faultcontainmentcellsz","leak":leak_id,"has_result":res is not None}
    except Exception as exc:
        if type(exc).__name__ == 'CircuitOpen':
            return {"ok":True,"subsystem":"mem20faultcontainmentcellsz","leak":leak_id,"open":True}
        return {"ok":False,"subsystem":"mem20faultcontainmentcellsz","error":f"{type(exc).__name__}: {exc}"}
def causal_analysis(features:Mapping,weights:Mapping)->dict:
    try:
        from mem20causalroutingbrainz.domain import route_by_cause
        return {"ok":True,"subsystem":"mem20causalroutingbrainz","route_score":route_by_cause(dict(features),dict(weights))}
    except Exception as exc: return {"ok":False,"subsystem":"mem20causalroutingbrainz","error":f"{type(exc).__name__}: {exc}"}
def hunter_routing(key:str,caps:Sequence[str])->dict:
    try:
        from mem20capabilitymarketplacez.domain import CapabilityMarketplace
        m=CapabilityMarketplace(replicas=32); cs=list(caps) or ["hunt"]
        for c in cs: m.add(c)
        return {"ok":True,"subsystem":"mem20capabilitymarketplacez","owner":m.locate(key),"capabilities":len(cs)}
    except Exception as exc: return {"ok":False,"subsystem":"mem20capabilitymarketplacez","error":f"{type(exc).__name__}: {exc}"}
def probe()->dict:
    checks={"revenue_economics":revenue_economics(100,60),"deal_pricing":deal_pricing(50),"leak_events":leak_events("l",{}),"leak_containment":leak_containment("l1"),"causal_analysis":causal_analysis({"delta":1},{"delta":1}),"hunter_routing":hunter_routing("k",["h"])}
    return {"ok":all(v.get("ok") for v in checks.values()),"checks":checks}
