"""End-to-end integration runner: NL -> GIR -> validate -> interpret
and NL -> GIR -> Python backend -> exec, asserting both paths agree.
"""

from __future__ import annotations

from dataclasses import dataclass, field
from typing import Any, List, Optional

from ...parser.gir import validate_graph
from ...parser.nl_parser.semantic_parser import parse_nl
from ...runtime.compiler.backends import Compiler, TargetBackend
from ...runtime.interpreter.evaluator import interpret


@dataclass
class IntegrationCase:
    name: str
    program: str
    expected: Any
    entry: str = "main"


@dataclass
class IntegrationResult:
    name: str
    passed: bool
    interpreted: Any = None
    compiled: Any = None
    error: str = ""


STANDARD_CASES = [
    IntegrationCase("literal_return",
                    "define function main() -> Int { return 42 }", 42),
    IntegrationCase("call_and_arithmetic",
                    "define function double(x: Int) -> Int { return x * 2 } "
                    "define function main() -> Int { return double(21) }", 42),
    IntegrationCase("if_then",
                    "define function main() -> Int { if 1 < 2 then "
                    "{ return 7 } else { return 9 } }", 7),
    IntegrationCase("if_else",
                    "define function main() -> Int { if 2 < 1 then "
                    "{ return 7 } else { return 9 } }", 9),
    IntegrationCase("recursion_factorial",
                    "define function fact(n: Int) -> Int { if n <= 1 then "
                    "{ return 1 } else { return n * fact(n - 1) } } "
                    "define function main() -> Int { return fact(5) }", 120),
]


def run_case(case: IntegrationCase) -> IntegrationResult:
    try:
        graph = parse_nl(case.program)
        validation = validate_graph(graph)
        if validation.has_errors():
            return IntegrationResult(
                case.name, False,
                error=f"validation failed: {validation}")
        interpreted = interpret(graph, entry=case.entry).value
        compiled_result = Compiler().compile(
            graph, TargetBackend.PYTHON, entry_function=case.entry)
        if not compiled_result.success:
            return IntegrationResult(
                case.name, False, interpreted=interpreted,
                error=f"python backend failed: {compiled_result.errors}")
        namespace: dict = {}
        exec(compiled_result.output, namespace)  # noqa: S102 - generated code under test
        compiled = namespace[case.entry]()
    except Exception as exc:  # noqa: BLE001 - reported as case failure
        return IntegrationResult(
            case.name, False, error=f"{type(exc).__name__}: {exc}")
    passed = interpreted == case.expected and compiled == case.expected
    return IntegrationResult(
        case.name, passed, interpreted=interpreted, compiled=compiled,
        error="" if passed else
        f"expected {case.expected!r}, interpreted {interpreted!r}, "
        f"compiled {compiled!r}")


def run_integration(cases: Optional[List[IntegrationCase]] = None
                    ) -> List[IntegrationResult]:
    return [run_case(case) for case in (cases or STANDARD_CASES)]
