"""Sensory memory ingest: normalize multi-modal input into grounded memory, with estate report."""
from __future__ import annotations
from . import ecosystem
__all__=["ingest","ingest_batch","ingest_health","ingest_report","probe","estate_context"]

def ingest(content, modality="text", **kw):
    from memory_engine.ingest import ingest as _ingest
    return _ingest(content, modality=modality, **kw)

def ingest_batch(items, **kw):
    from memory_engine.ingest import ingest_batch as _batch
    return _batch(items, **kw)

def ingest_health():
    from memory_engine.ingest import ingest_health as _health
    return _health()

def ingest_report(content="ingest_report self-check", modality="text"):
    peers={
        "episodic_store": ecosystem.episodic_store("sensory", {"modality": modality}),
        "ingest_events": ecosystem.ingest_events("ingest.report", {"modality": modality}),
        "context_compression": ecosystem.context_compression("sensory ingest report"),
        "ingest_routing": ecosystem.ingest_routing("ingest", ["ingest"]),
        "health_nervous": ecosystem.health_nervous(),
        "ingest_containment": ecosystem.ingest_containment("ingest"),
    }
    health=ingest_health()
    check=ingest(content, modality=modality, persist=False)
    self_ok=bool(check.get("content_hash"))
    return {"ok":all(v.get("ok") for v in peers.values()) and bool(health.get("ok")) and self_ok,"health":health,"self_check":{"modality":check.get("modality"),"content_hash":check.get("content_hash"),"persisted":check.get("persisted")},"peers":peers}

def probe(): return ecosystem.probe()
def estate_context(store_path: str | None = None): _=store_path; r=ingest_report(); return {"engine_status_checked":True,"peer_count":len(r.get("peers",{})),"peers_ok":r.get("ok"),"checks":r.get("peers",{})}
