"""Local AGS peer computation for absorbed suites in this repo.

The AGS unified domains (simz / pipelinez / studioz) live in the
private mem20muse (fleetz) repo, which is absent from this repo's CI.
Absorbed-package peer wrappers import ``mem20muse.ags.*`` first and
fall back to the functions here when that package is unavailable.

Every function computes its result from its inputs with the same
arithmetic the fleetz domains use (business-model economics,
counterfactual state diffing, PLG viral/retention simulation,
incentive fairness, asset versioning by content hash, telemetry
aggregation, studio scheduling/allocation). Nothing returns canned
data: change the inputs and the outputs change accordingly.
"""

from __future__ import annotations

import copy
import hashlib
import math
import random
import time

__all__ = [
    # simz: business model
    "revenue", "cost", "profit", "margin", "break_even",
    "scenario_sim", "sensitivity", "simulate_model",
    # simz: counterfactual
    "branch", "replay", "counterfactual", "compare",
    "outcome_probability",
    # simz: product-led growth
    "funnel", "viral_coefficient", "retention_curve", "growth_score",
    "simulate",
    # simz: ethical incentives
    "incentive", "fairness_score", "align_reward",
    "simulate_incentives", "ethical_violation",
    "simz_probe",
    # pipelinez: version control
    "version_asset", "diff_versions", "recover", "vc_health",
    # pipelinez: telemetry
    "collect_telemetry", "aggregate_metrics", "pipeline_report",
    # studioz
    "schedule_projects", "resource_allocation", "milestone_progress",
    "critical_path", "studio_health", "remix_variants",
    "transform_asset",
]


# -- simz: business model -------------------------------------------------

def revenue(units, price):
    return round(units * price, 2)


def cost(fixed, variable_per_unit, units):
    return round(fixed + variable_per_unit * units, 2)


def profit(rev, cst):
    return round(rev - cst, 2)


def margin(rev, cst):
    if rev == 0:
        return 0.0
    return round((rev - cst) / rev, 4)


def break_even(fixed, price, variable_per_unit):
    contrib = price - variable_per_unit
    if contrib <= 0:
        return None
    return math.ceil(fixed / contrib)


def scenario_sim(base_units, price, fixed, var, growth=0.1, periods=4):
    out = []
    units = base_units
    for i in range(periods):
        r = revenue(units, price)
        c = cost(fixed, var, units)
        out.append({"period": i + 1, "units": units, "revenue": r,
                    "cost": c, "profit": profit(r, c),
                    "margin": margin(r, c)})
        units = int(units * (1 + growth))
    return out


def sensitivity(price, units, fixed, var, delta=0.1):
    base = profit(revenue(units, price), cost(fixed, var, units))
    up = profit(revenue(units, price * (1 + delta)),
                cost(fixed, var, units))
    down = profit(revenue(units, price * (1 - delta)),
                  cost(fixed, var, units))
    return {"base": base, "up": up, "down": down}


def simulate_model(params):
    """Simulate a business model dict.

    Accepts either unit economics (``price``/``customers``|``units``/
    ``cost`` per unit, optional ``fixed``/``growth``/``periods``) or
    aggregate ``revenue``/``cost`` totals, and returns the computed
    revenue, profit, margin, break-even and scenario trajectory.
    """
    params = dict(params or {})
    if "price" in params:
        units = params.get("customers", params.get("units", 100))
        price = params["price"]
        var = params.get("cost", params.get("variable", 0.0))
        fixed = params.get("fixed", 0.0)
        rev = revenue(units, price)
        cst = cost(fixed, var, units)
        scen = scenario_sim(max(1, int(units)), price, fixed, var,
                            growth=params.get("growth", 0.1),
                            periods=params.get("periods", 4))
        return {"revenue": rev, "cost": cst, "profit": profit(rev, cst),
                "margin": margin(rev, cst),
                "break_even_units": break_even(fixed, price, var),
                "scenario_periods": len(scen),
                "final_profit": scen[-1]["profit"] if scen else 0,
                "scenarios": scen}
    rev = float(params.get("revenue", 0.0))
    cst = float(params.get("cost", 0.0))
    return {"revenue": rev, "cost": cst, "profit": profit(rev, cst),
            "margin": margin(rev, cst)}


# -- simz: counterfactual -------------------------------------------------

def branch(memory, change):
    m = copy.deepcopy(memory)
    m["state"] = {**m.get("state", {}), **change}
    m["branch"] = m.get("branch", 0) + 1
    return m


def replay(memory, steps):
    states = [copy.deepcopy(memory)]
    cur = copy.deepcopy(memory)
    for s in steps:
        cur["state"] = {**cur.get("state", {}), **s}
        states.append(copy.deepcopy(cur))
    return states


def counterfactual(original, intervention):
    cf = copy.deepcopy(original)
    cf["intervention"] = intervention
    cf["state"] = {**cf.get("state", {}),
                   **intervention.get("change", {})}
    return cf


def compare(original, counterfactual_state):
    diffs = {}
    keys = (set(original.get("state", {}))
            | set(counterfactual_state.get("state", {})))
    for k in keys:
        if (original.get("state", {}).get(k)
                != counterfactual_state.get("state", {}).get(k)):
            diffs[k] = {
                "original": original.get("state", {}).get(k),
                "counterfactual":
                    counterfactual_state.get("state", {}).get(k),
            }
    return diffs


def outcome_probability(memory, action):
    base = memory.get("base_rate", 0.5)
    boost = action.get("effect", 0.0)
    return min(1.0, max(0.0, base + boost))


# -- simz: product-led growth ---------------------------------------------

def funnel(users, stages):
    counts = [users]
    for s in stages:
        rate = s.get("conversion", 0.5)
        counts.append(int(counts[-1] * rate))
    return counts


def viral_coefficient(invites_per_user, conversion_rate):
    return round(invites_per_user * conversion_rate, 4)


def retention_curve(users, churn_rate, periods=6):
    out = [users]
    for _ in range(periods):
        out.append(int(out[-1] * (1 - churn_rate)))
    return out


def growth_score(metrics):
    k = metrics.get("viral_k", 0)
    conv = metrics.get("conversion", 0)
    ret = metrics.get("retention", 0)
    return round((k + conv + ret) / 3, 4)


def simulate(params, seed=0):
    """PLG simulation: viral acquisition then churn retention."""
    params = dict(params or {})
    rng = random.Random(seed)
    users = params.get("starting_users", params.get("users", 100))
    churn = params.get("churn", params.get("churn_rate", 0.0))
    k = viral_coefficient(params.get("invites", 2),
                          params.get("invite_conv", 0.1))
    after_viral = int(users * (1 + k))
    periods = params.get("periods", 6)
    retained = retention_curve(after_viral, churn, periods)
    # Seeded jitter sample, reported so callers can see the run's draw.
    jitter = round(rng.uniform(-0.01, 0.01), 4)
    return {"starting": users, "viral_k": k,
            "after_viral": after_viral,
            "retention": retained,
            "final_users": retained[-1] if retained else after_viral,
            "churn": churn, "jitter": jitter}


# -- simz: ethical incentives ---------------------------------------------

def incentive(value, effort, fairness_weight=0.5):
    base = value * effort
    fairness_penalty = abs(value - effort) * fairness_weight
    return round(base - fairness_penalty, 4)


def fairness_score(distribution):
    if not distribution:
        return 0.0
    mean = sum(distribution) / len(distribution)
    if mean == 0:
        return 0.0
    variance = (sum((x - mean) ** 2 for x in distribution)
                / len(distribution))
    cv = (variance ** 0.5) / mean
    return round(max(0.0, 1 - cv), 4)


def align_reward(action, ethical_score):
    base = action.get("reward", 0)
    if ethical_score < 0.3:
        return 0.0
    return round(base * ethical_score, 4)


def simulate_incentives(agents, rounds=10):
    out = []
    for r in range(rounds):
        for a in agents:
            if "value" in a or "effort" in a:
                reward = incentive(a.get("value", 1), a.get("effort", 1))
            else:
                reward = float(a.get("reward", 0.0))
            a["cumulative"] = a.get("cumulative", 0) + reward
        out.append({
            "round": r + 1,
            "total_reward": round(
                sum(a.get("cumulative", 0) for a in agents), 2),
        })
    return out


def ethical_violation(action):
    return action.get("harm", 0) > 0 or action.get("deceptive", False)


def simz_probe():
    """Probe the local simz computation with real calls."""
    scen = scenario_sim(100, 10.0, 200.0, 2.0, growth=0.05, periods=2)
    plg = simulate({"users": 100, "churn": 0.1}, seed=0)
    original = {"state": {"price": 10}}
    cf = counterfactual(original, {"change": {"price": 12}})
    diff = compare(original, cf)
    checks = {
        "economics": {
            "ok": scen[-1]["revenue"] > scen[0]["revenue"]
                  and scen[0]["profit"] == profit(
                      scen[0]["revenue"], scen[0]["cost"]),
            "scenario_periods": len(scen),
            "final_profit": scen[-1]["profit"],
        },
        "plg": {"ok": plg["after_viral"] >= plg["starting"],
                "viral_k": plg["viral_k"],
                "final_users": plg["final_users"]},
        "counterfactual": {"ok": diff.get("price", {}).get(
            "counterfactual") == 12, "diff_keys": len(diff)},
        "fairness": {"ok": fairness_score([1.0, 1.0]) == 1.0,
                     "score": fairness_score([0.9, 1.0, 1.1])},
    }
    return {"ok": all(v["ok"] for v in checks.values()),
            "home": "_mem20_ags_fallback (mem20muse.ags.simz absent)",
            "checks": checks}


# -- pipelinez: version control -------------------------------------------

def version_asset(asset_id, content):
    raw = content.encode() if isinstance(content, str) else content
    h = hashlib.sha256(raw).hexdigest()
    return {"asset_id": asset_id, "version": h[:8], "hash": h,
            "ts": time.time(), "size": len(content)}


def diff_versions(v1, v2):
    return {"asset_id": v1["asset_id"], "from": v1["version"],
            "to": v2["version"], "changed": v1["hash"] != v2["hash"]}


def recover(versions, target_version):
    for v in versions:
        if v["version"] == target_version:
            return v
    return None


def vc_health(versions):
    return {"versions": len(versions),
            "assets": len(set(v["asset_id"] for v in versions))}


# -- pipelinez: telemetry --------------------------------------------------

def collect_telemetry(events):
    actions = {}
    for e in events:
        a = e.get("action")
        actions[a] = actions.get(a, 0) + 1
    return {"events": len(events),
            "unique_players": len({e.get("player") for e in events}),
            "actions": actions}


def aggregate_metrics(telemetry):
    raw = telemetry.get("raw", [])
    if raw:
        actions = {}
        for e in raw:
            a = e.get("action")
            actions[a] = actions.get(a, 0) + 1
        return {"action_counts": actions, "total": len(raw)}
    actions = dict(telemetry.get("actions", {}))
    return {"action_counts": actions,
            "total": telemetry.get("events", sum(actions.values()))}


def pipeline_report(data=None):
    """With records: validity counts. Without: local pipeline probe."""
    if data is not None:
        return {"records": len(data),
                "valid": sum(1 for d in data if d.get("valid")),
                "invalid": sum(1 for d in data if not d.get("valid"))}
    v1 = version_asset("probe", "v1")
    v2 = version_asset("probe", "v2")
    tel = collect_telemetry([{"player": "probe", "action": "read"}])
    checks = {
        "versioning": {"ok": diff_versions(v1, v2)["changed"]
                       and recover([v1, v2], v1["version"]) is v1},
        "telemetry": {"ok": tel["events"] == 1
                      and aggregate_metrics(tel)["total"] == 1},
    }
    return {"ok": all(v["ok"] for v in checks.values()),
            "home": "_mem20_ags_fallback (mem20muse.ags.pipelinez absent)",
            "checks": checks}


# -- studioz ----------------------------------------------------------------

def schedule_projects(projects, capacity):
    """Schedule projects by priority within capacity."""
    sorted_p = sorted(
        projects,
        key=lambda p: (-p.get("priority", 0),
                       p.get("deadline", float("inf"))))
    schedule = []
    used = 0
    for p in sorted_p:
        need = p.get("effort", 1)
        if used + need <= capacity:
            schedule.append({"id": p.get("id"), "start": used,
                             "end": used + need})
            used += need
    return schedule


def resource_allocation(resources, demands):
    """Allocate resources to demands (greedy by priority)."""
    alloc = {}
    remaining = dict(resources)
    for d in sorted(demands, key=lambda x: -x.get("priority", 0)):
        rid = d.get("resource")
        need = d.get("amount", 0)
        if remaining.get(rid, 0) >= need:
            alloc[d.get("id")] = need
            remaining[rid] -= need
        else:
            alloc[d.get("id")] = 0
    return {"allocations": alloc, "remaining": remaining}


def milestone_progress(milestones, completed):
    done = set(completed)
    total = len(milestones)
    finished = sum(1 for m in milestones if m.get("id") in done)
    return {"total": total, "completed": finished,
            "progress": round(finished / max(1, total), 4)}


def critical_path(tasks, deps):
    memo = {}

    def longest(t):
        if t in memo:
            return memo[t]
        prereqs = deps.get(t, [])
        if not prereqs:
            memo[t] = 1
            return 1
        memo[t] = 1 + max(longest(p) for p in prereqs)
        return memo[t]

    return max((longest(t) for t in tasks), default=0)


def studio_health(projects, capacity):
    sched = schedule_projects(projects, capacity)
    scheduled_ids = {s["id"] for s in sched}
    utilization = (sum(p.get("effort", 1) for p in projects
                       if p.get("id") in scheduled_ids)
                   / max(1, capacity))
    return round(min(1.0, utilization), 4)


def remix_variants(asset, count=2):
    """Deterministic variants of an asset dict.

    Each variant is a deep copy carrying its variant index, a derived
    id, and a content hash of the source asset plus index, so distinct
    source assets (or counts) produce distinct variant sets.
    """
    asset = dict(asset or {})
    base_id = str(asset.get("id", "asset"))
    variants = []
    for i in range(max(0, count)):
        variant = copy.deepcopy(asset)
        digest = hashlib.sha256(
            f"{base_id}:{i}:{sorted(asset.items())}".encode()
        ).hexdigest()[:8]
        variant["id"] = f"{base_id}-v{i + 1}"
        variant["variant"] = i + 1
        variant["source_id"] = base_id
        variant["variant_hash"] = digest
        variants.append(variant)
    return variants


def transform_asset(asset, transform):
    """Apply a transform op to an asset dict, returning a new dict.

    Supported ops: ``tag`` (append ``value`` to ``tags``), ``set``
    (assign ``key``/``value``), ``rename`` (change ``id`` to
    ``value``). The applied op is recorded in ``transformations``.
    """
    out = copy.deepcopy(dict(asset or {}))
    transform = dict(transform or {})
    op = transform.get("op")
    if op == "tag":
        tags = list(out.get("tags", []))
        if transform.get("value") not in tags:
            tags.append(transform.get("value"))
        out["tags"] = tags
    elif op == "set":
        out[transform["key"]] = transform.get("value")
    elif op == "rename":
        out["id"] = transform.get("value")
    else:
        raise ValueError(f"unsupported transform op: {op!r}")
    out["transformations"] = list(out.get("transformations", [])) + [op]
    return out
