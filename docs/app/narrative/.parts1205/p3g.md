> **What we learned.** A harvest is not a copy. The parts that must be kept verbatim are the parts that encode a decision — the fail-closed audit, the transactional record, the process-attribution requirement. The parts that must be rewritten are the parts that encode a *different system's* invariants, because those will pass without testing anything. The rule: when harvesting, list what was kept and what was adapted, and for each adaptation say what the original checked and what the replacement checks. A harvest that does not make that list is a copy with unknown coverage.

---

