"""Test-harness tests: property suite, fuzzer, integration runner and
model checker all run for real and agree with the runtime.
"""

from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from mem20oreo.parser.gir import Graph
from mem20oreo.parser.gir.nodes import LoopNode, ModuleNode, SequenceNode
from mem20oreo.parser.gir.edges import ControlEdge
from mem20oreo.parser.nl_parser.semantic_parser import parse_nl
from mem20oreo.test_harness.fuzzing import fuzz_parser
from mem20oreo.test_harness.integration import run_integration
from mem20oreo.test_harness.model_checking import check_graph
from mem20oreo.test_harness.property_tests import run_property_tests


def test_property_suite_passes_seeded():
    summary = run_property_tests(seed=7)
    assert summary["failed"] == 0, summary
    assert summary["passed"] == summary["total_tests"] == 5


def test_fuzzer_finds_no_crashes_and_is_reproducible():
    first = fuzz_parser(seed=1, iterations=200)
    second = fuzz_parser(seed=1, iterations=200)
    assert first.ok, first.findings
    assert first.parsed == second.parsed
    assert first.parse_errors == second.parse_errors
    assert first.parsed + first.parse_errors == 200


def test_integration_cases_interpret_and_compile_agree():
    results = run_integration()
    assert results
    for result in results:
        assert result.passed, f"{result.name}: {result.error}"
        assert result.interpreted == result.compiled


def test_model_checker_clean_program():
    graph = parse_nl(
        "define function main() -> Int { if 1 < 2 then { return 7 } "
        "else { return 9 } }")
    report = check_graph(graph)
    assert report.ok, report
    assert report.reachable == report.total


def test_model_checker_flags_unbounded_loop():
    graph = Graph(name="loopy")
    module = ModuleNode(name="main", module_name="main")
    loop = LoopNode()
    body = SequenceNode()
    for node in (module, loop, body):
        graph.add_node(node)
    graph.edges.append(ControlEdge(source=loop.id, target=body.id,
                                   source_port="body"))
    report = check_graph(graph)
    assert report.termination_risks
    assert not report.ok
