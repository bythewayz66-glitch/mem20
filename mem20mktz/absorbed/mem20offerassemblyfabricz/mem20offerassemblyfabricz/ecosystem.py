"""Cross-subsystem wiring for mem20offerassemblyfabricz (6 peers)."""
from __future__ import annotations
import pathlib,sys
from typing import Mapping,Sequence
__all__=["deal_desk","bundle_engine","plg_sim","revenue_check","offer_events","offer_routing","probe"]
_REPO_ROOT=pathlib.Path(__file__).resolve().parents[2]
_PROJECTS=("mem20autonomousdealdeskz","mem20servicebundlingenginez","ags-simz","mem20revenueleakhunterz","mem20eventstreamsuperhighwayz","mem20capabilitymarketplacez")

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
def deal_desk()->dict:
    try:
        from mem20autonomousdealdeskz.domain import probe as p
        r=p(); return {"ok":bool(r.get("ok",True)),"subsystem":"mem20autonomousdealdeskz","probe":r is not None}
    except Exception as exc: return {"ok":False,"subsystem":"mem20autonomousdealdeskz","error":f"{type(exc).__name__}: {exc}"}
def bundle_engine()->dict:
    try:
        from mem20servicebundlingenginez.domain import probe as p
        r=p(); return {"ok":bool(r.get("ok",True)),"subsystem":"mem20servicebundlingenginez","probe":r is not None}
    except Exception as exc: return {"ok":False,"subsystem":"mem20servicebundlingenginez","error":f"{type(exc).__name__}: {exc}"}
def plg_sim()->dict:
    try:
        try:
            from mem20muse.ags.simz.domain import probe as p
        except ImportError:
            _fb = _ags_fallback(); p = _fb.simz_probe
        r=p(); return {"ok":bool(r.get("ok",True)),"subsystem":"ags-simz","probe":r is not None}
    except Exception as exc: return {"ok":False,"subsystem":"ags-simz","error":f"{type(exc).__name__}: {exc}"}
def revenue_check()->dict:
    try:
        from mem20revenueleakhunterz.domain import detect_leaks,hunter_health
        leaks=detect_leaks([{"id":"a","amount":10}],{"a":10})
        return {"ok":True,"subsystem":"mem20revenueleakhunterz","leaks":len(leaks) if isinstance(leaks,(list,dict)) else 0,"health":hunter_health(leaks)}
    except Exception as exc: return {"ok":False,"subsystem":"mem20revenueleakhunterz","error":f"{type(exc).__name__}: {exc}"}
def offer_events(name:str,payload:Mapping)->dict:
    try:
        from mem20eventstreamsuperhighwayz.domain import create_stream,publish as es_publish,throughput
        s=create_stream("offers"); es_publish(s,name,dict(payload)); return {"ok":True,"subsystem":"mem20eventstreamsuperhighwayz","published":1,"throughput":throughput(s)}
    except Exception as exc: return {"ok":False,"subsystem":"mem20eventstreamsuperhighwayz","error":f"{type(exc).__name__}: {exc}"}
def offer_routing(key:str,caps:Sequence[str])->dict:
    try:
        from mem20capabilitymarketplacez.domain import CapabilityMarketplace
        m=CapabilityMarketplace(replicas=32); cs=list(caps) or ["offer"]
        for c in cs: m.add(c)
        return {"ok":True,"subsystem":"mem20capabilitymarketplacez","owner":m.locate(key),"capabilities":len(cs)}
    except Exception as exc: return {"ok":False,"subsystem":"mem20capabilitymarketplacez","error":f"{type(exc).__name__}: {exc}"}
def probe()->dict:
    checks={"deal_desk":deal_desk(),"bundle_engine":bundle_engine(),"plg_sim":plg_sim(),"revenue_check":revenue_check(),"offer_events":offer_events("o",{}),"offer_routing":offer_routing("k",["o"])}
    return {"ok":all(v.get("ok") for v in checks.values()),"checks":checks}
