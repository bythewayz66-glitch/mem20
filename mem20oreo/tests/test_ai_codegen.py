"""AI codegen tests: every GenerationMode does real work, LLM output is
gated on parse+validation, and contract verification never fake-passes.
"""

from __future__ import annotations

import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from mem20oreo.ai_integration.codegen.gir_generator import (
    AIGenerationPipeline,
    ContractVerifier,
    GenerationMode,
    GenerationRequest,
    GIRGenerator,
    TypeChecker,
)
from mem20oreo.parser.gir import Graph, NodeKind
from mem20oreo.parser.gir.nodes import (
    ComparisonNode,
    ComparisonOp,
    ContractNode,
    FunctionNode,
    LiteralNode,
    VariableNode,
)
from mem20oreo.parser.gir.edges import DataEdge
from mem20oreo.parser.nl_parser.semantic_parser import parse_nl
from mem20oreo.runtime.interpreter.evaluator import interpret

MAIN_42 = "define function main() -> Int { return 42 }"


def test_from_nl():
    result = GIRGenerator().generate(
        GenerationRequest(GenerationMode.FROM_NL, MAIN_42))
    assert result.success
    assert isinstance(result.generated_code, str)
    assert interpret(result.graph).value == 42


def test_from_spec():
    spec = json.dumps({
        "module": "specdemo",
        "functions": [
            {"name": "double", "params": [{"name": "x", "type": "Int"}],
             "returns": "Int", "body": "return x * 2"},
            {"name": "main", "returns": "Int", "body": "return double(21)"},
        ],
    })
    result = GIRGenerator().generate(
        GenerationRequest(GenerationMode.FROM_SPEC, spec))
    assert result.success, result.errors
    assert interpret(result.graph).value == 42


def test_from_spec_rejects_bad_json_and_empty():
    gen = GIRGenerator()
    assert not gen.generate(
        GenerationRequest(GenerationMode.FROM_SPEC, "not json")).success
    assert not gen.generate(
        GenerationRequest(GenerationMode.FROM_SPEC, "{}")).success


def test_from_examples_merges_and_rejects_duplicates():
    gen = GIRGenerator()
    examples = ("define function double(x: Int) -> Int { return x * 2 }\n\n"
                "define function main() -> Int { return double(21) }")
    result = gen.generate(
        GenerationRequest(GenerationMode.FROM_EXAMPLES, examples))
    assert result.success, result.errors
    assert interpret(result.graph).value == 42

    dup = MAIN_42 + "\n\n" + MAIN_42
    assert not gen.generate(
        GenerationRequest(GenerationMode.FROM_EXAMPLES, dup)).success


def test_complete_fixes_partial_graph():
    graph = Graph(name="partial")
    func = FunctionNode(func_name="main")  # no module, no body
    graph.add_node(func)
    result = GIRGenerator().generate(GenerationRequest(
        GenerationMode.COMPLETE, "", target_graph=graph))
    assert result.success, result.errors
    assert any(n.kind == NodeKind.MODULE for n in graph.nodes.values())
    assert func.body is not None
    assert interpret(graph).value is None


def test_refactor_constant_folds():
    result = GIRGenerator().generate(GenerationRequest(
        GenerationMode.REFACTOR,
        "define function main() -> Int { return 2 + 3 }"))
    assert result.success
    assert "Constant-folded 1" in result.explanation
    assert interpret(result.graph).value == 5
    assert not any(n.kind == NodeKind.ARITHMETIC
                   for n in result.graph.nodes.values())


def test_llm_enhancement_accepted_only_when_valid():
    good = GIRGenerator(llm_client=lambda prompt: MAIN_42)
    result = good.generate(GenerationRequest(
        GenerationMode.FROM_NL, "define function main() -> Int { return 1 }"))
    assert result.success
    assert interpret(result.graph).value == 42

    bad = GIRGenerator(llm_client=lambda prompt: "total nonsense {{{")
    result = bad.generate(GenerationRequest(GenerationMode.FROM_NL, MAIN_42))
    assert result.success  # deterministic parse kept
    assert interpret(result.graph).value == 42
    assert result.warnings


def test_type_checker_and_pipeline():
    graph = parse_nl(MAIN_42)
    assert TypeChecker().check(graph).success
    result = AIGenerationPipeline().generate_and_verify(
        GenerationRequest(GenerationMode.FROM_NL, MAIN_42))
    assert result.success, result.errors


def _graph_with_contract(lhs_value, rhs_value):
    graph = Graph(name="contracts")
    cmp_node = ComparisonNode(op=ComparisonOp.GT)
    lhs = LiteralNode(value=lhs_value)
    rhs = LiteralNode(value=rhs_value)
    for node in (cmp_node, lhs, rhs):
        graph.add_node(node)
    graph.edges.append(DataEdge(source=lhs.id, target=cmp_node.id,
                                source_port="result", target_port="lhs"))
    graph.edges.append(DataEdge(source=rhs.id, target=cmp_node.id,
                                source_port="result", target_port="rhs"))
    contract = ContractNode(contract_kind="pre", expression=cmp_node)
    graph.add_node(contract)
    func = FunctionNode(func_name="main", contracts=[contract])
    graph.add_node(func)
    return graph


def test_contract_verifier_decidable_pass_and_fail():
    assert ContractVerifier().verify(_graph_with_contract(5, 3)).success
    violated = ContractVerifier().verify(_graph_with_contract(3, 5))
    assert not violated.success
    assert violated.errors


def test_contract_verifier_undecidable_is_not_fake_passed():
    graph = Graph(name="contracts")
    var = VariableNode(var_name="unbound")
    contract = ContractNode(contract_kind="pre", expression=var)
    graph.add_node(var)
    graph.add_node(contract)
    result = ContractVerifier().verify(graph)
    assert result.confidence == 0.0
    assert result.warnings
    assert "0/1" in result.explanation
