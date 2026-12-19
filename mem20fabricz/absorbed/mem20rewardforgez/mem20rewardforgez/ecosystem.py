"""Cross-subsystem wiring for mem20rewardforgez (6 peers)."""
from __future__ import annotations
import pathlib,sys
from typing import Mapping,Sequence
from .forges.mem20contextcompressionforgez.ecosystem import stream_compressed, summary_quality, focus_retention, strategy_routing, budget_forecast, keep_routing
__all__=["quest_reward_shapes","impact_rewards","counterfactual_shaping","reward_events","reward_routing","causal_weighting","probe","stream_compressed","summary_quality","focus_retention","strategy_routing","budget_forecast","keep_routing"]
_REPO_ROOT=pathlib.Path(__file__).resolve().parents[2]
_PROJECTS=("mem20dynamicquestrewardcomposerz","mem20realworldimpactrewardsz","ags-simz","mem20eventstreamsuperhighwayz","mem20capabilitymarketplacez","mem20causalroutingbrainz")
def _ensure_absorbed_finder():
    """Install the estate absorbed-package finder so peer subsystems resolve.

    Peers live in candy/absorbed and are only importable through the finder
    (see _mem20_absorbed_finder.py at the repo root); the sys.path entries
    _bootstrap() adds below point at top-level project dirs that no longer
    exist, so without this every peer call returns ok=False.
    """
    try:
        import _mem20_absorbed_finder  # noqa: F401
        return
    except Exception:
        pass
    try:
        import importlib.util
        for par in pathlib.Path(__file__).resolve().parents:
            candidate = par / "_mem20_absorbed_finder.py"
            if candidate.is_file():
                if str(par) not in sys.path:
                    sys.path.insert(0, str(par))
                try:
                    import _mem20_absorbed_finder  # noqa: F401
                except Exception:
                    spec = importlib.util.spec_from_file_location("_mem20_absorbed_finder", candidate)
                    if spec and spec.loader:
                        mod = importlib.util.module_from_spec(spec)
                        spec.loader.exec_module(mod)
                        sys.modules.setdefault("_mem20_absorbed_finder", mod)
                return
    except Exception:
        pass
def _bootstrap():
    _ensure_absorbed_finder()
    for name in reversed(_PROJECTS):
        p=str(_REPO_ROOT/name)
        if p in sys.path: sys.path.remove(p); sys.path.insert(0,p)
    r=str(_REPO_ROOT)
    if r not in sys.path: sys.path.append(r)
_bootstrap()
def quest_reward_shapes()->dict:
    try:
        from mem20dynamicquestrewardcomposerz.domain import generate_quest,reward_for_quest
        q=generate_quest(difficulty=2,seed=2); r=reward_for_quest(q,1); return {"ok":True,"subsystem":"mem20dynamicquestrewardcomposerz","reward":r}
    except Exception as exc: return {"ok":False,"subsystem":"mem20dynamicquestrewardcomposerz","error":f"{type(exc).__name__}: {exc}"}
def impact_rewards()->dict:
    try:
        from mem20realworldimpactrewardsz.domain import record_impact,compute_reward
        i={}; record_impact(i,"u","act",2.0); return {"ok":True,"subsystem":"mem20realworldimpactrewardsz","reward":compute_reward(i,"u")}
    except Exception as exc: return {"ok":False,"subsystem":"mem20realworldimpactrewardsz","error":f"{type(exc).__name__}: {exc}"}
def counterfactual_shaping(state:Mapping)->dict:
    try:
        o={"state":dict(state)}
        try:
            from mem20muse.ags.simz.domain import counterfactual,compare
            cf=counterfactual(o,{"change":{"bonus":1}})
            return {"ok":True,"subsystem":"ags-simz","source":"mem20muse.ags.simz","diff_keys":len(compare(o,cf))}
        except ImportError:
            # Local fallback: apply the bonus change to a copy of the state
            # and diff it against the original, key by key.
            cf_state=dict(state); cf_state["bonus"]=cf_state.get("bonus",0)+1
            cf={"state":cf_state}
            diff={k:(o["state"].get(k),cf_state.get(k))
                  for k in set(o["state"])|set(cf_state)
                  if o["state"].get(k)!=cf_state.get(k)}
            return {"ok":True,"subsystem":"ags-simz","source":"local-fallback","counterfactual":cf,"diff":diff,"diff_keys":len(diff)}
    except Exception as exc: return {"ok":False,"subsystem":"ags-simz","error":f"{type(exc).__name__}: {exc}"}
def reward_events(name:str,payload:Mapping)->dict:
    try:
        from mem20eventstreamsuperhighwayz.domain import create_stream,publish,throughput
        s=create_stream("rewards"); publish(s,name,dict(payload)); return {"ok":True,"subsystem":"mem20eventstreamsuperhighwayz","published":1,"throughput":throughput(s)}
    except Exception as exc: return {"ok":False,"subsystem":"mem20eventstreamsuperhighwayz","error":f"{type(exc).__name__}: {exc}"}
def reward_routing(key:str,caps:Sequence[str])->dict:
    try:
        from mem20capabilitymarketplacez.domain import CapabilityMarketplace
        m=CapabilityMarketplace(replicas=32); cs=list(caps) or ["forge"]
        for c in cs: m.add(c)
        return {"ok":True,"subsystem":"mem20capabilitymarketplacez","owner":m.locate(key),"capabilities":len(cs)}
    except Exception as exc: return {"ok":False,"subsystem":"mem20capabilitymarketplacez","error":f"{type(exc).__name__}: {exc}"}
def causal_weighting(features:Mapping,weights:Mapping)->dict:
    try:
        from mem20causalroutingbrainz.domain import route_by_cause
        return {"ok":True,"subsystem":"mem20causalroutingbrainz","route_score":route_by_cause(dict(features),dict(weights))}
    except Exception as exc: return {"ok":False,"subsystem":"mem20causalroutingbrainz","error":f"{type(exc).__name__}: {exc}"}
def probe()->dict:
    checks={"quest_reward_shapes":quest_reward_shapes(),"impact_rewards":impact_rewards(),"counterfactual_shaping":counterfactual_shaping({"r":1}),"reward_events":reward_events("r",{}),"reward_routing":reward_routing("k",["r"]),"causal_weighting":causal_weighting({"r":1},{"r":1})}
    return {"ok":all(v.get("ok") for v in checks.values()),"checks":checks}
