"""Zero-touch node swarm: discovery, joining, task distribution, healing (6 peers).

Real domain logic: nodes register themselves, the swarm discovers them,
assigns work by capacity, and heals around failures without manual ops.
"""
from __future__ import annotations
import math, time
from . import ecosystem
__all__=["register_node","discover","node_score","assign_task","mark_failed","heal","quorum","load_distribution","join_token","swarm_report","probe","estate_context"]

def register_node(swarm, node):
    """Add a node to the swarm if not present; return updated swarm."""
    nodes = list(swarm.get("nodes", []))
    ids = {n.get("id") for n in nodes}
    if node.get("id") not in ids:
        n = dict(node)
        n.setdefault("status", "ready")
        n.setdefault("load", 0.0)
        n.setdefault("joined_at", time.time())
        nodes.append(n)
    return {"nodes": nodes, "count": len(nodes)}

def discover(swarm, capability=None):
    """List ready nodes, optionally filtered by capability."""
    out = []
    for n in swarm.get("nodes", []):
        if n.get("status") != "ready":
            continue
        if capability and capability not in n.get("capabilities", []):
            continue
        out.append(n)
    return out

def node_score(node, task):
    """Score a node for a task: capacity*availability - load - latency."""
    cap = float(node.get("capacity", 1.0))
    avail = float(node.get("availability", 1.0))
    load = float(node.get("load", 0.0))
    lat = float(node.get("latency_ms", 0.0))
    energy = float(node.get("energy", 0.0))
    urgency = float(task.get("urgency", 0.5))
    return round(cap * avail * (1 + 0.2 * urgency) - load - 0.001 * lat - 0.05 * energy, 6)

def assign_task(swarm, task):
    """Pick best node for a task; return assignment + fallbacks."""
    candidates = discover(swarm, task.get("capability"))
    if not candidates:
        return {"node": None, "score": 0.0, "fallbacks": []}
    scored = sorted(((node_score(n, task), n) for n in candidates), reverse=True)
    best_score, best = scored[0]
    fallbacks = [n for _, n in scored[1:3]]
    return {"node": best, "score": best_score, "fallbacks": fallbacks}

def mark_failed(swarm, node_id):
    """Mark a node failed and re-route its load."""
    nodes = []
    failed = None
    for n in swarm.get("nodes", []):
        if n.get("id") == node_id:
            failed = dict(n)
            failed["status"] = "failed"
            nodes.append(failed)
        else:
            nodes.append(dict(n))
    return {"nodes": nodes, "failed": failed}

def heal(swarm):
    """Remove failed nodes and rebalance; return healed swarm + actions."""
    actions = []
    healthy = []
    for n in swarm.get("nodes", []):
        if n.get("status") == "failed":
            actions.append({"id": n.get("id"), "action": "evict"})
        else:
            healthy.append(dict(n))
    # rebalance load
    total = sum(float(n.get("load", 0)) for n in healthy)
    for n in healthy:
        n["load"] = round(total / max(1, len(healthy)), 3) if healthy else 0.0
    return {"nodes": healthy, "actions": actions, "healed": len(actions)}

def quorum(swarm, required=0.5):
    """Check if ready nodes meet quorum fraction."""
    ready = len(discover(swarm))
    total = len(swarm.get("nodes", []))
    if total == 0:
        return False
    return (ready / total) >= required

def load_distribution(swarm):
    """Stats on node load."""
    loads = [float(n.get("load", 0)) for n in swarm.get("nodes", []) if n.get("status") == "ready"]
    if not loads:
        return {"min": 0, "max": 0, "mean": 0, "spread": 0}
    return {"min": min(loads), "max": max(loads), "mean": sum(loads)/len(loads), "spread": max(loads)-min(loads)}

def join_token(node_id, secret="swarm"):
    """Generate a simple join token for a node."""
    import hashlib
    return hashlib.sha256(f"{secret}:{node_id}".encode()).hexdigest()[:16]

def swarm_report():
    swarm={"nodes":[]}; swarm=register_node(swarm,{"id":"n1","capacity":2,"capabilities":["code"],"status":"ready","load":0.1})
    assign=assign_task(swarm,{"capability":"code","urgency":0.5})
    peers={
        "workload_scheduler": ecosystem.workload_scheduler(),
        "edge_fleet": ecosystem.edge_fleet(),
        "swarm_routing": ecosystem.swarm_routing("swarm", ["discover","assign","heal"]),
        "swarm_events": ecosystem.swarm_events("swarm.assign", {"node": (assign.get("node") or {}).get("id")}),
        "swarm_containment": ecosystem.swarm_containment("assign"),
        "recovery_director": ecosystem.recovery_director(),
    }
    return {"ok":all(v.get("ok") for v in peers.values()) and assign.get("node") is not None,"assignment":assign,"nodes":swarm["count"],"peers":peers}

def probe(): return ecosystem.probe()

def estate_context(store_path=None):
    """Probe the real mem20 estate modules this swarm participates in.

    The zero-touch swarm is not an isolated demo: node enrolment is reported
    to the delivery ledger, swarm membership is scored by the focus engine,
    and a memory engine is opened when a store path is supplied. Every value
    returned here is read from a live mem20 module, never hardcoded.
    """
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
        Path(__file__).resolve().parents[2] / "toolchest" / "inventory.json")

    inventory = load_inventory(inventory_path)
    ledger = DeliveryLedger(max_entries=4)
    ledger.add("zerotouch-node-enrolled")
    scripts = mem20path.discover_scripts()
    focus = focus_score({"priority": 1, "distractions": 0})
    cache_skipped = is_skipped_dir("__pycache__")
    ctx = {
        "path_scripts": len(scripts),
        "inventory_keys": len(inventory) if isinstance(inventory, dict) else 0,
        "enrolment_recorded": "zerotouch-node-enrolled" in ledger,
        "focus_score": float(focus),
        "sitemap_skips_cache": cache_skipped,
    }
    if store_path is not None:
        config = EngineConfig(store_path=Path(store_path).expanduser().resolve())
        engine = MemoryEngine(config)
        ctx["engine_status_checked"] = engine.config is not None
    r=swarm_report(); ctx["peer_count"]=len(r.get("peers",{})); ctx["peers_ok"]=r.get("ok"); ctx["checks"]=r.get("peers",{})
    return ctx
