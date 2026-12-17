"""Runtime tests: NL -> GIR -> interpret, and NL -> GIR -> Python.

Regression coverage for the value-propagation bugs that made the
interpreter return None for every program: return edges read backwards,
entry-function lookup by the wrong name field, if-branch edges pointing
into the IfNode, else branches swallowed by brace handling, and
recursive calls failing to resolve.
"""

from __future__ import annotations

import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from mem20oreo.parser.gir import Graph, NodeKind
from mem20oreo.parser.gir.edges import ControlEdge, DataEdge
from mem20oreo.parser.gir.nodes import (
    ArithmeticNode,
    ArithmeticOp,
    BreakNode,
    CallNode,
    FunctionNode,
    LiteralNode,
    LoopNode,
    ModuleNode,
    ReturnNode,
    SequenceNode,
    VariableNode,
)
from mem20oreo.parser.nl_parser.semantic_parser import parse_nl
from mem20oreo.runtime.compiler.backends import Compiler, TargetBackend
from mem20oreo.runtime.interpreter.evaluator import interpret


def run(program: str):
    return interpret(parse_nl(program)).value


def test_return_literal():
    assert run("define function main() -> Int { return 42 }") == 42


def test_call_with_argument():
    program = ("define function double(x: Int) -> Int { return x * 2 } "
               "define function main() -> Int { return double(21) }")
    assert run(program) == 42


def test_entry_point_is_main_not_first_function():
    program = ("define function helper() -> Int { return 1 } "
               "define function main() -> Int { return 2 }")
    assert run(program) == 2


def test_missing_entry_point_fails_loud():
    graph = parse_nl("define function helper() -> Int { return 1 }")
    with pytest.raises(RuntimeError, match="No entry function"):
        interpret(graph)


def test_if_then_and_else():
    assert run("define function main() -> Int { if 1 < 2 then "
               "{ return 7 } else { return 9 } }") == 7
    assert run("define function main() -> Int { if 2 < 1 then "
               "{ return 7 } else { return 9 } }") == 9


def test_recursion_factorial():
    program = ("define function fact(n: Int) -> Int { if n <= 1 then "
               "{ return 1 } else { return n * fact(n - 1) } } "
               "define function main() -> Int { return fact(5) }")
    assert run(program) == 120


def test_division_by_zero_is_loud():
    with pytest.raises(ZeroDivisionError):
        run("define function main() -> Int { return 1 / 0 }")


def _graph_with_main(body_nodes, edges):
    graph = Graph(name="manual")
    module = ModuleNode(name="main", module_name="main")
    graph.add_node(module)
    seq = SequenceNode()
    graph.add_node(seq)
    for node in body_nodes:
        graph.add_node(node)
    for edge in edges:
        graph.edges.append(edge)
    func = FunctionNode(func_name="main", body=seq)
    graph.add_node(func)
    return graph, seq


def test_loop_for_each_with_break():
    """Sum 1..10 but break after adding 3: total 1+2+3=6 via state var."""
    total = VariableNode(var_name="total")
    init_total = VariableNode(var_name="total")
    # body sequence: total = total + item ; if item == 3 break
    from mem20oreo.parser.gir.nodes import (
        ComparisonNode, ComparisonOp, IfNode,
    )
    add = ArithmeticNode(op=ArithmeticOp.ADD)
    total_ref = VariableNode(var_name="total")
    item_ref = VariableNode(var_name="item")
    cmp_node = ComparisonNode(op=ComparisonOp.EQ)
    item_ref2 = VariableNode(var_name="item")
    three = LiteralNode(value=3)
    if_node = IfNode()
    break_node = BreakNode()
    break_seq = SequenceNode()
    body = SequenceNode()
    loop = LoopNode(iterator_var="item")
    collection = LiteralNode(value=[1, 2, 3, 4, 5])
    zero = LiteralNode(value=0)
    ret = ReturnNode()
    total_out = VariableNode(var_name="total")
    nodes = [total, init_total, add, total_ref, item_ref, cmp_node, item_ref2, three,
             if_node, break_node, break_seq, body, loop, collection, zero,
             ret, total_out]
    edges = [
        DataEdge(source=zero.id, target=init_total.id,
                 source_port="result", target_port="value"),
        DataEdge(source=total_ref.id, target=add.id,
                 source_port="result", target_port="lhs"),
        DataEdge(source=item_ref.id, target=add.id,
                 source_port="result", target_port="rhs"),
        DataEdge(source=add.id, target=total.id,
                 source_port="result", target_port="value"),
        DataEdge(source=item_ref2.id, target=cmp_node.id,
                 source_port="result", target_port="lhs"),
        DataEdge(source=three.id, target=cmp_node.id,
                 source_port="result", target_port="rhs"),
        DataEdge(source=cmp_node.id, target=if_node.id,
                 source_port="result", target_port="condition"),
        ControlEdge(source=if_node.id, target=break_seq.id,
                    source_port="then"),
        DataEdge(source=collection.id, target=loop.id,
                 source_port="result", target_port="collection"),
        ControlEdge(source=loop.id, target=body.id, source_port="body"),
        DataEdge(source=total_out.id, target=ret.id,
                 source_port="result", target_port="value"),
    ]
    graph, seq = _graph_with_main(nodes, edges)
    from mem20oreo.parser.gir.edges import CompositionEdge
    for child in (init_total, loop, ret):
        graph.edges.append(CompositionEdge(source=seq.id, target=child.id))
    for child in (total, if_node):
        graph.edges.append(CompositionEdge(source=body.id, target=child.id))
    graph.edges.append(CompositionEdge(source=break_seq.id,
                                       target=break_node.id))
    assert interpret(graph).value == 6


def test_builtin_call_by_name():
    graph, seq = _graph_with_main([], [])
    call = CallNode(name="string_length")
    arg = LiteralNode(value="oreo")
    ret = ReturnNode()
    for node in (call, arg, ret):
        graph.add_node(node)
    graph.edges.append(DataEdge(source=arg.id, target=call.id,
                                source_port="result", target_port="arg0"))
    graph.edges.append(DataEdge(source=call.id, target=ret.id,
                                source_port="result", target_port="value"))
    from mem20oreo.parser.gir.edges import CompositionEdge
    graph.edges.append(CompositionEdge(source=seq.id, target=ret.id))
    assert interpret(graph).value == 4


def test_python_backend_emits_runnable_program():
    program = ("define function fact(n: Int) -> Int { if n <= 1 then "
               "{ return 1 } else { return n * fact(n - 1) } } "
               "define function main() -> Int { return fact(5) }")
    result = Compiler().compile(parse_nl(program), TargetBackend.PYTHON,
                                entry_function="main")
    assert result.success
    assert "if True" not in result.output
    namespace: dict = {}
    exec(result.output, namespace)
    assert namespace["main"]() == 120
    assert namespace["fact"](6) == 720
