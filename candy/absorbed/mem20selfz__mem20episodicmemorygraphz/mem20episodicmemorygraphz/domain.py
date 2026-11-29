"""Episodic memory graph: pure in-memory episode functions plus report/probe.

Domain functions here are pure: they operate on in-memory episode dicts and
never write to the ledger or to the real SQLite store. EpisodicService owns
persistence to its own store; these functions are the graph logic it calls.
"""
from __future__ import annotations

import time
import uuid
from pathlib import Path
from typing import Any, Dict, List, Mapping, Optional, Sequence

__all__ = [
    "add_event", "context_diff", "create_episode", "entity_index",
    "episode_graph", "forget", "graph_query", "link_episodes", "neighbors",
    "recall", "timeline", "episodic_report", "probe", "estate_context",
]

_ENTITY_FIELDS = ("person", "place", "goal", "action", "outcome", "entity")


def _index_event(episode: dict, event: Mapping[str, Any]) -> None:
    """Extract entities/outcomes from an event into the episode (same fields
    as memory_engine.episodic._index_event)."""
    entities = episode.setdefault("entities", [])
    outcomes = episode.setdefault("outcomes", [])
    for key in _ENTITY_FIELDS:
        value = (event or {}).get(key)
        if value and str(value) not in entities:
            entities.append(str(value))
    if (event or {}).get("outcome"):
        outcome = str(event["outcome"])
        if outcome not in outcomes:
            outcomes.append(outcome)


def create_episode(title, events=None, episode_id=None, idempotency_key=None):
    """Create an episode dict. Same title without a key gives distinct ids;
    an explicit episode_id is honoured; the same idempotency_key always
    derives the same id (uuid5 over the key)."""
    if episode_id is not None and str(episode_id).strip():
        eid = str(episode_id)
    elif idempotency_key is not None and str(idempotency_key).strip():
        eid = uuid.uuid5(
            uuid.NAMESPACE_URL,
            f"mem20episodicmemorygraphz:{idempotency_key}",
        ).hex
    else:
        eid = uuid.uuid4().hex
    episode: Dict[str, Any] = {
        "id": eid,
        "title": str(title),
        "events": [dict(ev) for ev in (events or [])],
        "entities": [],
        "outcomes": [],
        "links": [],
        "created_at": time.time(),
        "fact_id": None,
    }
    for event in episode["events"]:
        _index_event(episode, event)
    return episode


def add_event(episode, event):
    """Append an event, extracting entities, without persisting anything."""
    from memory_engine.episodic import add_event as _engine_add_event
    result = _engine_add_event(dict(episode), dict(event or {}), persist=False)
    # Preserve any extra keys the caller carried (e.g. metadata, version)
    # that the engine's dict round-trip does not model.
    merged = {**episode, **result}
    merged["events"] = result.get("events") or []
    merged["entities"] = result.get("entities") or []
    merged["outcomes"] = result.get("outcomes") or []
    merged["links"] = result.get("links") or []
    return merged


def link_episodes(episodes, src_id, dst_id, relation="follows"):
    """Return the episode list with a directed link added to the src episode."""
    out = []
    for episode in (episodes or []):
        copied = dict(episode)
        copied["links"] = [dict(link) for link in (episode.get("links") or [])]
        if str(episode.get("id")) == str(src_id):
            copied["links"].append({
                "from": str(src_id),
                "to": str(dst_id),
                "relation": relation,
                "ts": time.time(),
            })
        out.append(copied)
    return out


def episode_graph(episodes):
    """Nodes + edges for the given episodes (list form)."""
    from memory_engine.episodic import episode_graph as _engine_graph
    return _engine_graph(list(episodes or []))


def recall(episodes, query):
    """Episodes whose title, entities, or events match the query text."""
    q = str(query or "").lower()
    if not q:
        return list(episodes or [])
    matched = []
    for episode in (episodes or []):
        if q in str(episode.get("title") or "").lower():
            matched.append(episode)
            continue
        if any(q in str(entity).lower() for entity in (episode.get("entities") or [])):
            matched.append(episode)
            continue
        if any(q in str(event).lower() for event in (episode.get("events") or [])):
            matched.append(episode)
    return matched


def timeline(episodes, limit=None):
    """Episodes ordered oldest-first by created_at."""
    ordered = sorted(
        list(episodes or []),
        key=lambda e: float(e.get("created_at") or 0) if e.get("created_at") is not None else 0.0,
    )
    if limit is not None:
        ordered = ordered[: max(0, int(limit))]
    return ordered


def graph_query(episodes, entity=None, relation=None, since=None, limit=50):
    """Filter episodes by entity/since, then return them with their graph.

    When a relation is given, only edges carrying that relation (and the
    episodes at either end of them) are returned.
    """
    eps = list(episodes or [])
    if entity is not None:
        ent = str(entity).lower()
        eps = [
            e for e in eps
            if ent in [str(x).lower() for x in (e.get("entities") or [])]
            or ent in str(e.get("title") or "").lower()
            or any(ent in str(ev).lower() for ev in (e.get("events") or []))
        ]
    if since is not None:
        threshold = float(since)
        eps = [
            e for e in eps
            if e.get("created_at") is not None and float(e.get("created_at") or 0) >= threshold
        ]
    if limit is not None:
        eps = eps[: max(0, int(limit))]
    graph = episode_graph(eps)
    if relation is not None:
        edges = [e for e in (graph.get("edges") or []) if e.get("relation") == relation]
        involved = {e.get("from") for e in edges} | {e.get("to") for e in edges}
        eps = [e for e in eps if e.get("id") in involved]
        graph = {
            "nodes": [n for n in (graph.get("nodes") or []) if n.get("id") in involved],
            "edges": edges,
        }
    return {"episodes": eps, "graph": graph}


def neighbors(episodes, episode_id):
    """Episodes directly linked to or from the given episode."""
    target = str(episode_id)
    linked_ids = set()
    for episode in (episodes or []):
        for link in (episode.get("links") or []):
            if str(episode.get("id")) == target and link.get("to") is not None:
                linked_ids.add(str(link.get("to")))
            if str(link.get("to")) == target:
                linked_ids.add(str(episode.get("id")))
    linked_ids.discard(target)
    by_id = {str(e.get("id")): e for e in (episodes or [])}
    return [by_id[eid] for eid in linked_ids if eid in by_id]


def forget(episodes, older_than_seconds):
    """Keep episodes younger than the given age (seconds); drop the rest."""
    now = time.time()
    threshold = float(older_than_seconds)
    kept = []
    for episode in (episodes or []):
        created = episode.get("created_at")
        age = now - float(created) if created is not None else 0.0
        if age <= threshold:
            kept.append(episode)
    return kept


def context_diff(a, b):
    # Judgment call: no test or caller defines context_diff; only __init__.py
    # imports it. This mirrors the timemachine state-dict diff shape:
    # {key: {"from": old, "to": new}} for every key whose value changed,
    # with None for a missing side on added/removed keys.
    a = a or {}
    b = b or {}
    diff: Dict[str, Any] = {}
    for key in sorted(set(a) | set(b)):
        if a.get(key) != b.get(key):
            diff[key] = {"from": a.get(key), "to": b.get(key)}
    return diff


def entity_index(episodes):
    # Judgment call: no test or caller defines entity_index; only __init__.py
    # imports it. This builds {entity: [episode_ids]} from each episode's
    # entities list, preserving episode order and de-duplicating ids.
    index: Dict[str, List[str]] = {}
    for episode in (episodes or []):
        episode_id = episode.get("id")
        if episode_id is None:
            continue
        for entity in (episode.get("entities") or []):
            entry = index.setdefault(str(entity), [])
            if str(episode_id) not in entry:
                entry.append(str(episode_id))
    return index


def episodic_report():
    """Real report from EpisodicService on a temporary SQLite DB plus the
    six-peer ecosystem probe."""
    import tempfile
    from . import ecosystem
    from .service import EpisodicService
    with tempfile.TemporaryDirectory(prefix="mem20episodic-") as tmpdir:
        service = EpisodicService(Path(tmpdir) / "episodic.db")
        status = service.status()
        probe_result = ecosystem.probe()
    return {
        "ok": bool(status.get("ok")) and bool(probe_result.get("ok")),
        "status": status,
        "probe": probe_result,
        "metrics": status.get("metrics", {}),
    }


def probe():
    from . import ecosystem
    return ecosystem.probe()


def _toolchest_inventory_path() -> Path:
    # Absorbed packages sit four levels below the repo root, so the usual
    # parents[2] shortcut points at candy/absorbed instead of the repo root
    # (and load_inventory then raises FileNotFoundError, as it does for the
    # template's own package). Walk up to the ancestor that really holds it.
    for ancestor in Path(__file__).resolve().parents:
        candidate = ancestor / "toolchest" / "inventory.json"
        if candidate.exists():
            return candidate
    root = Path(__file__).resolve().parents[2]
    return root / "toolchest" / "inventory.json"


def estate_context(store_path=None):
    # Imports are local so importing this module never depends on the
    # absorbed-package finder or on the repo root being on sys.path yet;
    # the estate helpers are only needed when this function actually runs.
    from memory_engine import EngineConfig, MemoryEngine
    from toolchest.catalog import load_inventory
    import mem20path
    from mem20webhooksupernetworkz.domain import DeliveryLedger
    from mem20mixedinitiativefocusenginez.domain import focus_score

    scripts = mem20path.discover_scripts()
    inv = load_inventory(_toolchest_inventory_path())
    ledger = DeliveryLedger(max_entries=4)
    ledger.add("episodic-probe")
    score = focus_score({"priority": 1, "distractions": 0})
    ctx = {
        "path_scripts": len(scripts) if isinstance(scripts, dict) else 0,
        "toolchest_total": int(inv.get("total", 0)) if isinstance(inv, dict) else 0,
        "dedup_probe_seen": "episodic-probe" in ledger,
        "focus_probe": float(score),
    }
    if store_path is not None:
        cfg = EngineConfig(store_path=Path(store_path).expanduser().resolve())
        eng = MemoryEngine(cfg)
        _ = eng.config
        ctx["engine_status_checked"] = True
    return ctx
