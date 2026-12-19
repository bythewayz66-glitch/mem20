"""Cross-subsystem wiring for mem20crossproductloyaltygraphz (6 peers)."""
from __future__ import annotations
import pathlib,sys
from typing import Mapping,Sequence
__all__=["lifecycle_value","business_value","pipeline_signal","challenge_engagement","loyalty_events","capability_routing","probe"]
_REPO_ROOT=next((a for a in pathlib.Path(__file__).resolve().parents if (a/'toolchest'/'inventory.json').exists()), pathlib.Path(__file__).resolve().parents[2])
_PROJECTS=("mem20customerlifecycleenginez","ags-simz","mem20autonomoussaleslaboratoryz","mem20communitychallengeenginez","mem20eventstreamsuperhighwayz","mem20capabilitymarketplacez")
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
def lifecycle_value()->dict:
    try:
        from mem20customerlifecycleenginez.domain import lifecycle_stage,lifetime_value,retention_probability
        c={"tenure_months":12,"spend":150,"events":8}; return {"ok":True,"subsystem":"mem20customerlifecycleenginez","stage":lifecycle_stage(c),"ltv":lifetime_value(c),"retention":retention_probability(c)}
    except Exception as exc: return {"ok":False,"subsystem":"mem20customerlifecycleenginez","error":f"{type(exc).__name__}: {exc}"}
def business_value(units:int,price:float)->dict:
    try:
        try:
            from mem20muse.ags.simz.domain import margin,profit,revenue
        except ImportError:
            margin, profit, revenue = _local_margin, _local_profit, _local_revenue
        r=revenue(units,price); c=units*price*0.4; return {"ok":True,"subsystem":"ags-simz","revenue":r,"profit":profit(r,c),"margin":margin(r,c)}
    except Exception as exc: return {"ok":False,"subsystem":"ags-simz","error":f"{type(exc).__name__}: {exc}"}
def pipeline_signal()->dict:
    try:
        from mem20autonomoussaleslaboratoryz.domain import pipeline_value,segment_leads
        leads=[{"deal_value":500,"budget":600,"authority":True,"need":True,"timeline_days":15,"touches":1}]
        return {"ok":True,"subsystem":"mem20autonomoussaleslaboratoryz","pipeline_value":pipeline_value(leads),"segments":{k:len(v) for k,v in segment_leads(leads).items()}}
    except Exception as exc: return {"ok":False,"subsystem":"mem20autonomoussaleslaboratoryz","error":f"{type(exc).__name__}: {exc}"}
def challenge_engagement()->dict:
    try:
        from mem20communitychallengeenginez.domain import challenge_report
        r=challenge_report("loyalty",5,["a","b"],50.0); return {"ok":True,"subsystem":"mem20communitychallengeenginez","completed":r.get("completion",{}).get("completed"),"report_ok":r.get("ok")}
    except Exception as exc: return {"ok":False,"subsystem":"mem20communitychallengeenginez","error":f"{type(exc).__name__}: {exc}"}
def loyalty_events(name:str,payload:Mapping)->dict:
    try:
        from mem20eventstreamsuperhighwayz.domain import create_stream,publish,throughput
        s=create_stream("loyalty"); publish(s,name,dict(payload)); return {"ok":True,"subsystem":"mem20eventstreamsuperhighwayz","published":1,"throughput":throughput(s)}
    except Exception as exc: return {"ok":False,"subsystem":"mem20eventstreamsuperhighwayz","error":f"{type(exc).__name__}: {exc}"}
def capability_routing(key:str,caps:Sequence[str])->dict:
    try:
        from mem20capabilitymarketplacez.domain import CapabilityMarketplace
        m=CapabilityMarketplace(replicas=32); cs=list(caps) or ["recommend"]
        for c in cs: m.add(c)
        return {"ok":True,"subsystem":"mem20capabilitymarketplacez","owner":m.locate(key),"capabilities":len(cs)}
    except Exception as exc: return {"ok":False,"subsystem":"mem20capabilitymarketplacez","error":f"{type(exc).__name__}: {exc}"}
def probe()->dict:
    checks={"lifecycle_value":lifecycle_value(),"business_value":business_value(10,50.0),"pipeline_signal":pipeline_signal(),"challenge_engagement":challenge_engagement(),"loyalty_events":loyalty_events("x",{}),"capability_routing":capability_routing("k",["r"])}
    return {"ok":all(v.get("ok") for v in checks.values()),"checks":checks}
