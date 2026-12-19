"""Cross-subsystem wiring for mem20uniteconomicsautopilotz (6 peers)."""
from __future__ import annotations
import pathlib,sys
from typing import Mapping,Sequence
__all__=["revenue_check","plg_sim","business_model","economics_events","economics_routing","economics_health_peer","probe"]
_REPO_ROOT=pathlib.Path(__file__).resolve().parents[2]
_PROJECTS=("mem20revenueleakhunterz","ags-simz","ags-simz","mem20eventstreamsuperhighwayz","mem20capabilitymarketplacez","mem20universalhealthnervoussystemz")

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
def revenue_check()->dict:
    try:
        from mem20revenueleakhunterz.domain import detect_leaks
        r=detect_leaks([{"id":"a","amount":10}], {"a":10}); return {"ok":True,"subsystem":"mem20revenueleakhunterz","checked":True}
    except Exception as exc: return {"ok":False,"subsystem":"mem20revenueleakhunterz","error":f"{type(exc).__name__}: {exc}"}
def plg_sim()->dict:
    try:
        try:
            from mem20muse.ags.simz.domain import simulate
        except ImportError:
            _fb = _ags_fallback(); simulate = _fb.simulate
        r=simulate({"users":100,"churn":0.1}, seed=0); return {"ok":True,"subsystem":"ags-simz","simulated":r is not None}
    except Exception as exc: return {"ok":False,"subsystem":"ags-simz","error":f"{type(exc).__name__}: {exc}"}
def business_model()->dict:
    try:
        try:
            from mem20muse.ags.simz.domain import probe as p
        except ImportError:
            _fb = _ags_fallback(); p = _fb.simz_probe
        r=p(); return {"ok":bool(r.get("ok",True)),"subsystem":"ags-simz","probe":r is not None}
    except Exception:
        try:
            try:
                from mem20muse.ags.simz.domain import simulate_model
            except ImportError:
                _fb = _ags_fallback(); simulate_model = _fb.simulate_model
            r=simulate_model({"revenue":100,"cost":60}); return {"ok":True,"subsystem":"ags-simz","simulated":r is not None}
        except Exception as exc: return {"ok":False,"subsystem":"ags-simz","error":f"{type(exc).__name__}: {exc}"}
def economics_events(name:str,payload:Mapping)->dict:
    try:
        from mem20eventstreamsuperhighwayz.domain import create_stream,publish,throughput
        s=create_stream("economics"); publish(s,name,dict(payload)); return {"ok":True,"subsystem":"mem20eventstreamsuperhighwayz","published":1,"throughput":throughput(s)}
    except Exception as exc: return {"ok":False,"subsystem":"mem20eventstreamsuperhighwayz","error":f"{type(exc).__name__}: {exc}"}
def economics_routing(key:str,caps:Sequence[str])->dict:
    try:
        from mem20capabilitymarketplacez.domain import CapabilityMarketplace
        m=CapabilityMarketplace(replicas=32); cs=list(caps) or ["economics"]
        for c in cs: m.add(c)
        return {"ok":True,"subsystem":"mem20capabilitymarketplacez","owner":m.locate(key),"capabilities":len(cs)}
    except Exception as exc: return {"ok":False,"subsystem":"mem20capabilitymarketplacez","error":f"{type(exc).__name__}: {exc}"}
def economics_health_peer()->dict:
    try:
        from mem20universalhealthnervoussystemz.domain import check_all,overall,register_subsystem
        h={}; register_subsystem(h,"economics",lambda: {"ok":True}); checked=check_all(h); return {"ok":True,"subsystem":"mem20universalhealthnervoussystemz","checked":len(checked) if isinstance(checked,(list,dict)) else 0,"overall":overall(h)}
    except Exception as exc: return {"ok":False,"subsystem":"mem20universalhealthnervoussystemz","error":f"{type(exc).__name__}: {exc}"}
def probe()->dict:
    checks={"revenue_check":revenue_check(),"plg_sim":plg_sim(),"business_model":business_model(),"economics_events":economics_events("e",{}),"economics_routing":economics_routing("k",["e"]),"economics_health_peer":economics_health_peer()}
    return {"ok":all(v.get("ok") for v in checks.values()),"checks":checks}
