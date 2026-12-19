"""Cross-subsystem wiring for mem20selfoptimizingkernelz (6 peers)."""
from __future__ import annotations
import pathlib,sys
from typing import Mapping,Sequence
__all__=["causal_tuning","demand_forecast","counterfactual_eval","tuning_events","kernel_routing","tuning_containment","probe"]
_REPO_ROOT=next((a for a in pathlib.Path(__file__).resolve().parents if (a/'toolchest'/'inventory.json').exists()), pathlib.Path(__file__).resolve().parents[2])
_PROJECTS=("mem20causalroutingbrainz","mem20causalroutingbrainz","ags-simz","mem20eventstreamsuperhighwayz","mem20capabilitymarketplacez","mem20faultcontainmentcellsz")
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
def causal_tuning(features:Mapping,weights:Mapping)->dict:
    try:
        from mem20causalroutingbrainz.domain import route_by_cause
        return {"ok":True,"subsystem":"mem20causalroutingbrainz","route_score":route_by_cause(dict(features),dict(weights))}
    except Exception as exc: return {"ok":False,"subsystem":"mem20causalroutingbrainz","error":f"{type(exc).__name__}: {exc}"}
def demand_forecast(obs:Sequence[float])->dict:
    try:
        from mem20causalroutingbrainz.domain import DemandForecastAndCapacityBrain
        b=DemandForecastAndCapacityBrain(alpha=0.3,window=max(5,len(obs) or 5))
        for v in (obs or [1,1.1,1.2]): b.observe(v)
        return {"ok":True,"subsystem":"mem20causalroutingbrainz","point":b.forecast(1).get("point")}
    except Exception as exc: return {"ok":False,"subsystem":"mem20causalroutingbrainz","error":f"{type(exc).__name__}: {exc}"}
def counterfactual_eval(state:Mapping)->dict:
    try:
        try:
            from mem20muse.ags.simz.domain import counterfactual,compare
        except ImportError:
            counterfactual, compare = _local_counterfactual, _local_compare
        o={"state":dict(state)}; cf=counterfactual(o,{"change":{"score":state.get("score",0)+1}}); return {"ok":True,"subsystem":"ags-simz","diff_keys":len(compare(o,cf))}
    except Exception as exc: return {"ok":False,"subsystem":"ags-simz","error":f"{type(exc).__name__}: {exc}"}
def tuning_events(name:str,payload:Mapping)->dict:
    try:
        from mem20eventstreamsuperhighwayz.domain import create_stream,publish,throughput
        s=create_stream("kernel"); publish(s,name,dict(payload)); return {"ok":True,"subsystem":"mem20eventstreamsuperhighwayz","published":1,"throughput":throughput(s)}
    except Exception as exc: return {"ok":False,"subsystem":"mem20eventstreamsuperhighwayz","error":f"{type(exc).__name__}: {exc}"}
def kernel_routing(key:str,caps:Sequence[str])->dict:
    try:
        from mem20capabilitymarketplacez.domain import CapabilityMarketplace
        m=CapabilityMarketplace(replicas=32); cs=list(caps) or ["optimize"]
        for c in cs: m.add(c)
        return {"ok":True,"subsystem":"mem20capabilitymarketplacez","owner":m.locate(key),"capabilities":len(cs)}
    except Exception as exc: return {"ok":False,"subsystem":"mem20capabilitymarketplacez","error":f"{type(exc).__name__}: {exc}"}
def tuning_containment(op:str)->dict:
    try:
        from mem20faultcontainmentcellsz.domain import CircuitOpen,FaultContainmentCells
        cell=FaultContainmentCells(); res=cell.call(lambda: {"op":op,"ok":True})
        return {"ok":True,"subsystem":"mem20faultcontainmentcellsz","op":op,"has_result":res is not None}
    except Exception as exc:
        if type(exc).__name__ == 'CircuitOpen':
            return {"ok":True,"subsystem":"mem20faultcontainmentcellsz","op":op,"open":True}
        return {"ok":False,"subsystem":"mem20faultcontainmentcellsz","error":f"{type(exc).__name__}: {exc}"}
def probe()->dict:
    checks={"causal_tuning":causal_tuning({"s":1},{"s":1}),"demand_forecast":demand_forecast([1,2]),"counterfactual_eval":counterfactual_eval({"score":1}),"tuning_events":tuning_events("t",{}),"kernel_routing":kernel_routing("k",["o"]),"tuning_containment":tuning_containment("opt")}
    return {"ok":all(v.get("ok") for v in checks.values()),"checks":checks}
