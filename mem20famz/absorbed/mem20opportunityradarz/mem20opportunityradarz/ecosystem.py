"""Cross-subsystem wiring for mem20opportunityradarz (6 peers)."""
from __future__ import annotations
import pathlib,sys
from typing import Mapping,Sequence
__all__=["sales_lab","plg_sim","causal_routing","revenue_check","radar_events","radar_routing","probe"]
_REPO_ROOT=pathlib.Path(__file__).resolve().parents[2]
_PROJECTS=("mem20autonomoussaleslaboratoryz","ags-simz","mem20causalroutingbrainz","mem20revenueleakhunterz","mem20eventstreamsuperhighwayz","mem20capabilitymarketplacez")

def _ags_fallback():
    """Load the repo-local AGS peer computation (mem20muse absent)."""
    import importlib.util as _ilu
    import pathlib as _pl
    import sys as _sys
    if "_mem20_ags_fallback" in _sys.modules:
        return _sys.modules["_mem20_ags_fallback"]
    for _anc in _pl.Path(__file__).resolve().parents:
        _cand = _anc / "_mem20_ags_fallback.py"
        if _cand.is_file():
            _spec = _ilu.spec_from_file_location(
                "_mem20_ags_fallback", _cand)
            _mod = _ilu.module_from_spec(_spec)
            _sys.modules["_mem20_ags_fallback"] = _mod
            _spec.loader.exec_module(_mod)
            return _mod
    raise ImportError("_mem20_ags_fallback.py not found above " + __file__)

def _bootstrap():
    for name in reversed(_PROJECTS):
        p=str(_REPO_ROOT/name)
        if p in sys.path: sys.path.remove(p); sys.path.insert(0,p)
    r=str(_REPO_ROOT)
    if r not in sys.path: sys.path.append(r)
_bootstrap()
def sales_lab()->dict:
    try:
        from mem20autonomoussaleslaboratoryz.domain import probe as p
        r=p(); return {"ok":bool(r.get("ok",True)),"subsystem":"mem20autonomoussaleslaboratoryz","probe":r is not None}
    except Exception as exc: return {"ok":False,"subsystem":"mem20autonomoussaleslaboratoryz","error":f"{type(exc).__name__}: {exc}"}
def plg_sim()->dict:
    try:
        try:
            from mem20muse.ags.simz.domain import probe as p
        except ImportError:
            _fb = _ags_fallback(); p = _fb.simz_probe
        r=p(); return {"ok":bool(r.get("ok",True)),"subsystem":"ags-simz","probe":r is not None}
    except Exception as exc: return {"ok":False,"subsystem":"ags-simz","error":f"{type(exc).__name__}: {exc}"}
def causal_routing(features:Mapping,weights:Mapping)->dict:
    try:
        from mem20causalroutingbrainz.domain import route_by_cause
        return {"ok":True,"subsystem":"mem20causalroutingbrainz","route_score":route_by_cause(dict(features),dict(weights))}
    except Exception as exc: return {"ok":False,"subsystem":"mem20causalroutingbrainz","error":f"{type(exc).__name__}: {exc}"}
def revenue_check()->dict:
    try:
        from mem20revenueleakhunterz.domain import detect_leaks,hunter_health
        leaks=detect_leaks([{"id":"a","amount":10}],{"a":10})
        return {"ok":True,"subsystem":"mem20revenueleakhunterz","leaks":len(leaks) if isinstance(leaks,(list,dict)) else 0,"health":hunter_health(leaks)}
    except Exception as exc: return {"ok":False,"subsystem":"mem20revenueleakhunterz","error":f"{type(exc).__name__}: {exc}"}
def radar_events(name:str,payload:Mapping)->dict:
    try:
        from mem20eventstreamsuperhighwayz.domain import create_stream,publish,throughput
        s=create_stream("radar"); publish(s,name,dict(payload)); return {"ok":True,"subsystem":"mem20eventstreamsuperhighwayz","published":1,"throughput":throughput(s)}
    except Exception as exc: return {"ok":False,"subsystem":"mem20eventstreamsuperhighwayz","error":f"{type(exc).__name__}: {exc}"}
def radar_routing(key:str,caps:Sequence[str])->dict:
    try:
        from mem20capabilitymarketplacez.domain import CapabilityMarketplace
        m=CapabilityMarketplace(replicas=32); cs=list(caps) or ["radar"]
        for c in cs: m.add(c)
        return {"ok":True,"subsystem":"mem20capabilitymarketplacez","owner":m.locate(key),"capabilities":len(cs)}
    except Exception as exc: return {"ok":False,"subsystem":"mem20capabilitymarketplacez","error":f"{type(exc).__name__}: {exc}"}
def probe()->dict:
    checks={"sales_lab":sales_lab(),"plg_sim":plg_sim(),"causal_routing":causal_routing({"x":1},{"x":1}),"revenue_check":revenue_check(),"radar_events":radar_events("r",{}),"radar_routing":radar_routing("k",["r"])}
    return {"ok":all(v.get("ok") for v in checks.values()),"checks":checks}
