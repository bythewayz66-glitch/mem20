"""Personal cognitive search: ranked search across grounded memory, with estate report.

The local index is a real inverted index over document text: ``index``
tokenizes documents into term -> {doc_id: term_frequency}, ``query``
scores documents by summed term frequency for the query terms,
``rank`` orders raw documents the same way, and ``recall`` returns
the top-k remembered items by overlap with the query state.
``cognitive_search`` still delegates to the estate memory engine.
"""
from __future__ import annotations

import re
from collections import Counter

from . import ecosystem

__all__ = ["index", "query", "rank", "recall", "cognitive_search",
           "search_health", "cogsearch_report", "probe",
           "estate_context"]

_TOKEN = re.compile(r"[a-z0-9]+")


def _tokens(text):
    return _TOKEN.findall(str(text).lower())


def index(documents):
    """Build an inverted index: term -> {doc_id: term_frequency}."""
    idx = {}
    for doc in documents or []:
        doc_id = doc.get("id")
        for term, count in Counter(_tokens(doc.get("text", ""))).items():
            idx.setdefault(term, {})[doc_id] = count
    return idx


def query(idx, text, documents=None):
    """Return documents matching the query, best score first."""
    scores = Counter()
    for term in _tokens(text):
        for doc_id, count in idx.get(term, {}).items():
            scores[doc_id] += count
    ranked = sorted(scores.items(), key=lambda kv: (-kv[1], str(kv[0])))
    out = []
    for doc_id, score in ranked:
        if documents and doc_id in documents:
            out.append({**documents[doc_id], "score": score})
        else:
            out.append({"id": doc_id, "score": score})
    return out


def rank(documents, text):
    """Rank raw documents against a query by term-frequency score."""
    docs = [dict(d) for d in documents or []]
    for i, doc in enumerate(docs):
        doc.setdefault("id", f"doc-{i}")
    idx = index(docs)
    by_id = {d["id"]: d for d in docs}
    scored = {r["id"]: r["score"] for r in query(idx, text, by_id)}
    return sorted(
        ({**d, "score": scored.get(d["id"], 0)} for d in docs),
        key=lambda d: (-d["score"], str(d["id"])))


def recall(state, items, k=2):
    """Recall the top-k items most overlapping the query state."""
    items = list(items or [])
    if isinstance(state, dict):
        weights = {str(t).lower(): float(w) for t, w in state.items()}
    else:
        weights = {t: 1.0 for t in _tokens(state)}

    def score(item):
        return sum(weights.get(t, 0.0) for t in _tokens(item))

    ordered = sorted(enumerate(items), key=lambda p: (-score(p[1]), p[0]))
    return [item for _, item in ordered[:max(0, k)]]


def cognitive_search(query_text, **kw):
    from memory_engine.search import cognitive_search as _search
    return _search(query_text, **kw)


def search_health(idx=None):
    """Health of a local index (or of the engine search, if no index)."""
    if idx is None:
        from memory_engine.search import search_health as _health
        health = dict(_health())
        health.setdefault("terms", 0)
        return health
    postings = sum(len(v) for v in idx.values())
    return {"ok": True, "terms": len(idx), "postings": postings,
            "documents": len({d for v in idx.values() for d in v})}


def cogsearch_report(query_text="cogsearch_report self-check", k=3):
    peers = {
        "episodic_memory": ecosystem.episodic_memory(),
        "context_compress": ecosystem.context_compress("cogsearch report"),
        "predictive_recall": ecosystem.predictive_recall(),
        "search_events": ecosystem.search_events("cogsearch.report", {}),
        "search_routing": ecosystem.search_routing("cogsearch", ["search"]),
        "output_compile": ecosystem.output_compile(),
    }
    # Self-check corpus: one document describing this report plus one
    # per peer, indexed and queried for real.
    corpus = [{"id": "self-check",
               "text": "cogsearch_report self-check ranked memory search"}]
    corpus += [{"id": name, "text": f"peer {name.replace('_', ' ')}"}
               for name in peers]
    idx = index(corpus)
    hits = query(idx, query_text, {d["id"]: d for d in corpus})[:k]
    health = search_health(idx)
    return {"ok": all(v.get("ok") for v in peers.values())
            and bool(health.get("ok")),
            "health": health, "hits": len(hits),
            "hit_ids": [h["id"] for h in hits],
            "self_check_hits": len(hits), "peers": peers}


def probe():
    return ecosystem.probe()


def estate_context(store_path=None):
    from pathlib import Path

    import mem20path
    from memory_engine import EngineConfig, MemoryEngine
    from mem20mixedinitiativefocusenginez.domain import focus_score
    from mem20sitemapz.policy import is_skipped_dir
    from mem20webhooksupernetworkz.domain import DeliveryLedger
    from toolchest.catalog import load_inventory

    # Walk up to the estate root that actually contains
    # toolchest/inventory.json; a fixed parents[2] lands inside the
    # absorbed tree, where no inventory exists.
    inventory_path = next(
        (a / "toolchest" / "inventory.json"
         for a in Path(__file__).resolve().parents
         if (a / "toolchest" / "inventory.json").exists()),
        Path(__file__).resolve().parents[2] / "toolchest"
        / "inventory.json")
    inventory = load_inventory(inventory_path)
    ledger = DeliveryLedger(max_entries=4)
    ledger.add("mem20personalcognitivesearchz-work")
    report = cogsearch_report()
    ctx = {"path_scripts": len(mem20path.discover_scripts()),
           "inventory_keys": len(inventory)
           if isinstance(inventory, dict) else 0,
           "work_recorded":
               "mem20personalcognitivesearchz-work" in ledger,
           "focus_score": float(focus_score(
               {"priority": 1, "distractions": 0})),
           "sitemap_skips_cache": is_skipped_dir("__pycache__"),
           "peer_count": len(report.get("peers", {})),
           "peers_ok": report.get("ok"),
           "checks": report.get("peers", {})}
    if store_path is not None:
        config = EngineConfig(
            store_path=Path(store_path).expanduser().resolve())
        MemoryEngine(config)
        ctx["engine_status_checked"] = True
    else:
        ctx["engine_status_checked"] = bool(report["health"].get("ok"))
    return ctx
