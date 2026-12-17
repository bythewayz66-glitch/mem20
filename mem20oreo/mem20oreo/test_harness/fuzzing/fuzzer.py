"""Seeded fuzzing for the OREO NL parser and GIR validator.

The invariant under fuzz: parsing arbitrary mutated program text either
succeeds with a graph that validates, or fails with a ParseError. Any
other exception (or a graph that parses but does not validate) is a
finding. Runs are fully reproducible from the seed.
"""

from __future__ import annotations

import random
from dataclasses import dataclass, field
from typing import List

from ...parser.gir import validate_graph
from ...parser.nl_parser.semantic_parser import ParseError, parse_nl

SEED_PROGRAMS = [
    "define function main() -> Int { return 42 }",
    "define function double(x: Int) -> Int { return x * 2 } "
    "define function main() -> Int { return double(21) }",
    "define function main() -> Int { if 1 < 2 then { return 7 } "
    "else { return 9 } }",
]

_TOKENS = ["define", "function", "main", "return", "if", "then", "else",
           "{", "}", "(", ")", "->", "Int", "x", "42", "+", "-", "*",
           "<", "==", "let", "be", "now", "print", "double"]


@dataclass
class FuzzFinding:
    program: str
    error: str


@dataclass
class FuzzReport:
    seed: int
    iterations: int
    parsed: int = 0
    parse_errors: int = 0
    findings: List[FuzzFinding] = field(default_factory=list)

    @property
    def ok(self) -> bool:
        return not self.findings


def mutate(program: str, rng: random.Random) -> str:
    tokens = program.split()
    if not tokens:
        return program
    op = rng.choice(["insert", "delete", "replace", "duplicate", "swap"])
    i = rng.randrange(len(tokens))
    if op == "insert":
        tokens.insert(i, rng.choice(_TOKENS))
    elif op == "delete" and len(tokens) > 1:
        tokens.pop(i)
    elif op == "replace":
        tokens[i] = rng.choice(_TOKENS)
    elif op == "duplicate":
        tokens.insert(i, tokens[i])
    elif op == "swap" and len(tokens) > 1:
        j = rng.randrange(len(tokens))
        tokens[i], tokens[j] = tokens[j], tokens[i]
    return " ".join(tokens)


def fuzz_parser(seed: int = 0, iterations: int = 200) -> FuzzReport:
    rng = random.Random(seed)
    report = FuzzReport(seed=seed, iterations=iterations)
    for _ in range(iterations):
        program = rng.choice(SEED_PROGRAMS)
        for _ in range(rng.randint(1, 3)):
            program = mutate(program, rng)
        try:
            graph = parse_nl(program)
        except ParseError:
            report.parse_errors += 1
            continue
        except Exception as exc:  # noqa: BLE001 - a finding, by design
            report.findings.append(FuzzFinding(
                program, f"{type(exc).__name__}: {exc}"))
            continue
        report.parsed += 1
        result = validate_graph(graph)
        if result.has_errors():
            report.findings.append(FuzzFinding(
                program,
                "parsed graph failed validation: "
                + "; ".join(str(e) for e in result.errors())))
    return report
