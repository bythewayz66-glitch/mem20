"""Sensory memory ingest: normalize multi-modal input into grounded memory, with estate report."""
from __future__ import annotations
import hashlib
from . import ecosystem
__all__ = ["ingest", "ingest_batch", "filter_by_modality", "recent",
           "ingest_health", "ingest_report", "probe", "estate_context"]


def _is_store(value) -> bool:
    return isinstance(value, dict) and isinstance(value.get("entries"), list)


def ingest(store_or_content, content="text", modality=None, **kw):
    """Ingest one item.

    Store form ``ingest(store, content, modality)`` appends a hashed entry
    to the caller's in-memory store (``{"entries": [...]}``) and returns it.
    Content form ``ingest(content, modality=...)`` delegates to the memory
    engine's grounded ingest.
    """
    if _is_store(store_or_content):
        store = store_or_content
        entry = {
            "content": content,
            "modality": modality or "text",
            "seq": len(store["entries"]),
            "content_hash": hashlib.sha256(
                f"{modality or 'text'}:{content}".encode()).hexdigest(),
        }
        store["entries"].append(entry)
        return entry
    from memory_engine.ingest import ingest as _ingest
    return _ingest(store_or_content, modality=modality or content, **kw)


def ingest_batch(items, **kw):
    from memory_engine.ingest import ingest_batch as _batch
    return _batch(items, **kw)


def filter_by_modality(store, modality):
    return [e for e in store.get("entries", []) if e.get("modality") == modality]


def recent(store, n=5):
    entries = store.get("entries", [])
    return entries[-n:] if n > 0 else []


def ingest_health(store=None):
    """Health of a local store, or of the engine backend when no store given."""
    if _is_store(store):
        modalities = {}
        for entry in store["entries"]:
            modalities[entry.get("modality", "text")] = \
                modalities.get(entry.get("modality", "text"), 0) + 1
        return {"ok": True, "entries": len(store["entries"]),
                "modalities": modalities}
    from memory_engine.ingest import ingest_health as _health
    return _health()


def ingest_report(content="ingest_report self-check", modality="text"):
    peers = {
        "episodic_store": ecosystem.episodic_store("sensory", {"modality": modality}),
        "ingest_events": ecosystem.ingest_events("ingest.report", {"modality": modality}),
        "context_compression": ecosystem.context_compression("sensory ingest report"),
        "ingest_routing": ecosystem.ingest_routing("ingest", ["ingest"]),
        "health_nervous": ecosystem.health_nervous(),
        "ingest_containment": ecosystem.ingest_containment("ingest"),
    }
    # Exercise the store path for real: the checked content plus the report
    # record itself, so health counts what this report actually ingested.
    store = {"entries": []}
    ingest(store, content, modality)
    ingest(store, "ingest_report", "report")
    health = ingest_health(store)
    engine_health = ingest_health()
    check = ingest(content, modality=modality, persist=False)
    self_ok = bool(check.get("content_hash"))
    return {"ok": all(v.get("ok") for v in peers.values())
            and bool(engine_health.get("ok")) and self_ok,
            "health": health, "engine_health": engine_health,
            "self_check": {"modality": check.get("modality"),
                           "content_hash": check.get("content_hash"),
                           "persisted": check.get("persisted")},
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
    ledger = DeliveryLedger(max_entries=4); ledger.add("mem20sensorymemoryingestz-work")
    ctx = {"path_scripts": len(mem20path.discover_scripts()),
           "inventory_keys": len(inventory) if isinstance(inventory, dict) else 0,
           "work_recorded": "mem20sensorymemoryingestz-work" in ledger,
           "focus_score": float(focus_score({"priority": 1, "distractions": 0})),
           "sitemap_skips_cache": is_skipped_dir("__pycache__")}
    if store_path is not None:
        config = EngineConfig(store_path=Path(store_path).expanduser().resolve())
        MemoryEngine(config); ctx["engine_status_checked"] = True
    else:
        ctx["engine_status_checked"] = False
    r = ingest_report(); ctx["peer_count"] = len(r.get("peers", {}))
    ctx["peers_ok"] = r.get("ok"); ctx["checks"] = r.get("peers", {})
    return ctx
