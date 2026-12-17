"""Model checking over the GIR control/composition graph.

Checks, exhaustively over the finite graph:
- reachability: every node is reachable from a module/function root
  following composition, control and data edges;
- deadlock freedom: every If/Loop/Match/Try branch target exists;
- no dangling edges (delegated to the validator's DANGLING_EDGE code);
- termination risk: a Loop with neither a collection nor a condition
  input and no Break in its body can only exit via the interpreter's
  iteration cap, so it is flagged.
"""

from __future__ import annotations

from dataclasses import dataclass, field
from typing import List

from ...parser.gir import EdgeKind, Graph, NodeKind, validate_graph

_BRANCH_KINDS = (NodeKind.IF, NodeKind.LOOP, NodeKind.MATCH, NodeKind.TRY)


@dataclass
class ModelCheckReport:
    reachable: int
    total: int
    unreachable: List[str] = field(default_factory=list)
    deadlocks: List[str] = field(default_factory=list)
    termination_risks: List[str] = field(default_factory=list)
    dangling_edges: int = 0

    @property
    def ok(self) -> bool:
        return not (self.unreachable or self.deadlocks
                    or self.termination_risks or self.dangling_edges)


def _reachable_ids(graph: Graph) -> set:
    roots = [n.id for n in graph.nodes.values()
             if n.kind in (NodeKind.MODULE, NodeKind.FUNCTION)]
    adjacency: dict = {}
    for edge in graph.edges:
        adjacency.setdefault(edge.source, []).append(edge.target)
        if edge.kind == EdgeKind.DATA:
            # Data producers are part of the program even though flow
            # points producer -> consumer.
            adjacency.setdefault(edge.target, []).append(edge.source)
    for node in graph.nodes.values():
        body = getattr(node, "body", None)
        if body is not None:
            adjacency.setdefault(node.id, []).append(body.id)
    seen: set = set()
    stack = list(roots)
    while stack:
        node_id = stack.pop()
        if node_id in seen or node_id not in graph.nodes:
            continue
        seen.add(node_id)
        stack.extend(adjacency.get(node_id, []))
    return seen


def check_graph(graph: Graph) -> ModelCheckReport:
    reachable = _reachable_ids(graph)
    unreachable = [node_id for node_id in graph.nodes
                   if node_id not in reachable]
    deadlocks: List[str] = []
    termination_risks: List[str] = []
    for node in graph.nodes.values():
        if node.kind in _BRANCH_KINDS:
            branches = [e for e in graph.edges
                        if e.kind == EdgeKind.CONTROL and e.source == node.id]
            if not branches:
                deadlocks.append(
                    f"{node.kind.value} node {node.id[:8]} has no branch target")
            for edge in branches:
                if edge.target not in graph.nodes:
                    deadlocks.append(
                        f"{node.kind.value} node {node.id[:8]} branches "
                        f"to missing node {edge.target[:8]}")
        if node.kind == NodeKind.LOOP:
            has_input = any(
                e.kind == EdgeKind.DATA and e.target == node.id
                and e.target_port in ("collection", "condition")
                for e in graph.edges)
            body_ids = [e.target for e in graph.edges
                        if e.kind == EdgeKind.CONTROL and e.source == node.id]
            body_kinds = {graph.nodes[b].kind for b in body_ids
                          if b in graph.nodes}
            # A sequence body may contain the break one level down.
            for body_id in body_ids:
                for child in graph.get_children(body_id):
                    body_kinds.add(child.kind)
            if not has_input and NodeKind.BREAK not in body_kinds:
                termination_risks.append(
                    f"loop node {node.id[:8]} has no collection/condition "
                    "input and no break in its body")
    dangling = sum(1 for issue in validate_graph(graph).errors()
                   if issue.code == "DANGLING_EDGE")
    return ModelCheckReport(
        reachable=len(reachable), total=len(graph.nodes),
        unreachable=unreachable, deadlocks=deadlocks,
        termination_risks=termination_risks, dangling_edges=dangling)
