"""Skill memory transfer: export/import procedural skills as grounded facts, with estate report."""
from __future__ import annotations
import copy
from . import ecosystem
__all__ = ["export_skill", "import_skill", "transfer_skill",
           "list_transferred_skills", "skills_health", "extract", "transfer",
           "merge_skills", "transfer_health", "transfer_report", "probe",
           "estate_context"]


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


def extract(store, name):
    """Return a deep copy of one skill from a ``{"skills": {...}}`` store."""
    skills = store.get("skills", {}) if isinstance(store, dict) else {}
    if name not in skills:
        raise KeyError(name)
    return copy.deepcopy(skills[name])


def transfer(src, dst, name):
    """Copy skill ``name`` from src store into dst store (created if absent)."""
    skill = extract(src, name)
    dst.setdefault("skills", {})[name] = skill
    return {"ok": True, "skill": name, "transferred": copy.deepcopy(skill)}


def merge_skills(store, incoming):
    """Merge ``incoming`` skills into store; incoming wins per skill name."""
    merged = {"skills": copy.deepcopy(store.get("skills", {}))}
    for name, skill in (incoming or {}).items():
        merged["skills"][name] = copy.deepcopy(skill)
    return merged


def transfer_health(results):
    """Count successful transfers in a sequence of transfer results."""
    results = list(results or [])
    ok = sum(1 for r in results if isinstance(r, dict) and r.get("ok"))
    return {"ok": ok, "total": len(results),
            "failed": len(results) - ok}


def transfer_report(k=5):
    peers = {
        "skill_graph": ecosystem.skill_graph(),
        "episodic_memory": ecosystem.episodic_memory(),
        "memory_timemachine": ecosystem.memory_timemachine(),
        "transfer_events": ecosystem.transfer_events("transfer.report", {}),
        "transfer_routing": ecosystem.transfer_routing("transfer", ["transfer"]),
        "transfer_containment": ecosystem.transfer_containment("transfer"),
    }
    health = skills_health()
    transferred = list_transferred_skills(k=k)
    return {"ok": all(v.get("ok") for v in peers.values()) and bool(health.get("ok")),
            "health": health, "transferred_recent": len(transferred),
            "peers": peers}


def probe():
    return ecosystem.probe()

def estate_context(store_path=None):
    """Real estate integrations: engine, toolchest inventory, focus, sitemap."""
    from pathlib import Path
    import mem20path
    from memory_engine import EngineConfig, MemoryEngine
    from mem20mixedinitiativefocusenginez.domain import focus_score
    from mem20sitemapz.policy import is_skipped_dir
    from mem20webhooksupernetworkz.domain import DeliveryLedger
    from toolchest.catalog import load_inventory
    # Walk up to the estate root: absorbed packages sit deeper than the
    # standalone layout, so a fixed parents[N] lands inside absorbed/.
    inventory_path = next(
        (p / "toolchest" / "inventory.json"
         for p in Path(__file__).resolve().parents
         if (p / "toolchest" / "inventory.json").is_file()),
        Path(__file__).resolve().parents[2] / "toolchest" / "inventory.json")
    inventory = load_inventory(inventory_path)
    ledger = DeliveryLedger(max_entries=4); ledger.add("mem20skillmemorytransferz-work")
    ctx = {"path_scripts": len(mem20path.discover_scripts()),
           "inventory_keys": len(inventory) if isinstance(inventory, dict) else 0,
           "work_recorded": "mem20skillmemorytransferz-work" in ledger,
           "focus_score": float(focus_score({"priority": 1, "distractions": 0})),
           "sitemap_skips_cache": is_skipped_dir("__pycache__")}
    if store_path is not None:
        config = EngineConfig(store_path=Path(store_path).expanduser().resolve())
        MemoryEngine(config); ctx["engine_status_checked"] = True
    else:
        ctx["engine_status_checked"] = False
    r = transfer_report(); ctx["peer_count"] = len(r.get("peers", {}))
    ctx["peers_ok"] = r.get("ok"); ctx["checks"] = r.get("peers", {})
    return ctx
