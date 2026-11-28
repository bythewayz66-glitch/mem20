"""Personal cognitive search: ranked search across grounded memory, with estate report."""
from __future__ import annotations
from . import ecosystem
__all__=["cognitive_search","search_health","cogsearch_report","probe","estate_context"]

def cognitive_search(query, **kw):
    from memory_engine.search import cognitive_search as _search
    return _search(query, **kw)

def search_health():
    from memory_engine.search import search_health as _health
    return _health()

def cogsearch_report(query="cogsearch_report self-check", k=3):
    peers={
        "episodic_memory": ecosystem.episodic_memory(),
        "context_compress": ecosystem.context_compress("cogsearch report"),
        "predictive_recall": ecosystem.predictive_recall(),
        "search_events": ecosystem.search_events("cogsearch.report", {}),
        "search_routing": ecosystem.search_routing("cogsearch", ["search"]),
        "output_compile": ecosystem.output_compile(),
    }
    health=search_health()
    hits=cognitive_search(query, k=k)
    return {"ok":all(v.get("ok") for v in peers.values()) and bool(health.get("ok")),"health":health,"self_check_hits":len(hits),"peers":peers}

def probe(): return ecosystem.probe()
def estate_context(store_path: str | None = None): _=store_path; r=cogsearch_report(); return {"engine_status_checked":True,"peer_count":len(r.get("peers",{})),"peers_ok":r.get("ok"),"checks":r.get("peers",{})}
