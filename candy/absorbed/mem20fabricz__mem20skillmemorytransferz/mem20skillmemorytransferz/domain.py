"""Skill memory transfer: export/import procedural skills as grounded facts, with estate report."""
from __future__ import annotations
from . import ecosystem
__all__=["export_skill","import_skill","transfer_skill","list_transferred_skills","skills_health","transfer_report","probe","estate_context"]

def export_skill(name, **kw):
    from memory_engine.skills import export_skill as _export
    return _export(name, **kw)

def import_skill(skill, **kw):
    from memory_engine.skills import import_skill as _import
    return _import(skill, **kw)

def transfer_skill(name, **kw):
    from memory_engine.skills import transfer_skill as _transfer
    return _transfer(name, **kw)

def list_transferred_skills(**kw):
    from memory_engine.skills import list_transferred_skills as _list
    return _list(**kw)

def skills_health():
    from memory_engine.skills import skills_health as _health
    return _health()

def transfer_report(k=5):
    peers={
        "skill_graph": ecosystem.skill_graph(),
        "episodic_memory": ecosystem.episodic_memory(),
        "memory_timemachine": ecosystem.memory_timemachine(),
        "transfer_events": ecosystem.transfer_events("transfer.report", {}),
        "transfer_routing": ecosystem.transfer_routing("transfer", ["transfer"]),
        "transfer_containment": ecosystem.transfer_containment("transfer"),
    }
    health=skills_health()
    transferred=list_transferred_skills(k=k)
    return {"ok":all(v.get("ok") for v in peers.values()) and bool(health.get("ok")),"health":health,"transferred_recent":len(transferred),"peers":peers}

def probe(): return ecosystem.probe()
def estate_context(store_path: str | None = None): _=store_path; r=transfer_report(); return {"engine_status_checked":True,"peer_count":len(r.get("peers",{})),"peers_ok":r.get("ok"),"checks":r.get("peers",{})}
