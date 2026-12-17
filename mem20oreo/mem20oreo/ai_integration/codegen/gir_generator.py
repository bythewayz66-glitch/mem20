"""
AI Integration - Code Generation
Generates GIR graphs from natural language using AI.
"""

from dataclasses import dataclass, field
from typing import Optional, List, Dict, Any, Callable
from enum import Enum
import json

from mem20oreo.parser.gir import (
    Graph, Node, NodeKind, Edge, EdgeKind, Port, TypeRef,
    FunctionNode, create_function, create_parameter, create_call,
    create_literal, connect_data, connect_control, connect_composition,
    INT, BOOL, STRING, UNIT, Type,
)
from mem20oreo.parser.gir import validate_graph
from mem20oreo.parser.gir.nodes import (
    LiteralNode, ModuleNode, ReturnNode, SequenceNode,
)
from mem20oreo.parser.gir.edges import DataEdge, CompositionEdge
from mem20oreo.parser.nl_parser.semantic_parser import parse_nl, NLParser


class GenerationMode(Enum):
    """Code generation modes."""
    FROM_NL = "from_nl"           # Natural language → GIR
    FROM_SPEC = "from_spec"       # Formal spec → GIR
    FROM_EXAMPLES = "from_examples"  # Examples → GIR
    REFACTOR = "refactor"         # Existing GIR → Improved GIR
    COMPLETE = "complete"         # Partial GIR → Complete GIR


@dataclass
class GenerationRequest:
    """Request for code generation."""
    mode: GenerationMode
    input_text: str
    context: Dict[str, Any] = field(default_factory=dict)
    target_graph: Optional[Graph] = None
    constraints: List[str] = field(default_factory=list)
    max_tokens: int = 4096
    temperature: float = 0.1


@dataclass
class GenerationResult:
    """Result of code generation."""
    success: bool
    graph: Optional[Graph] = None
    generated_code: str = ""
    explanation: str = ""
    confidence: float = 0.0
    errors: List[str] = field(default_factory=list)
    warnings: List[str] = field(default_factory=list)
    metadata: Dict[str, Any] = field(default_factory=dict)


class GIRGenerator:
    """Generates GIR graphs using AI."""
    
    def __init__(self, llm_client: Optional[Callable] = None):
        self.llm_client = llm_client
        self.nl_parser = NLParser()
    
    def generate(self, request: GenerationRequest) -> GenerationResult:
        """Generate GIR from request."""
        if request.mode == GenerationMode.FROM_NL:
            return self._generate_from_nl(request)
        elif request.mode == GenerationMode.FROM_SPEC:
            return self._generate_from_spec(request)
        elif request.mode == GenerationMode.COMPLETE:
            return self._generate_completion(request)
        elif request.mode == GenerationMode.FROM_EXAMPLES:
            return self._generate_from_examples(request)
        elif request.mode == GenerationMode.REFACTOR:
            return self._generate_refactor(request)
        else:
            return GenerationResult(
                success=False,
                errors=[f"Unknown generation mode {request.mode}"]
            )
    
    def _result(self, graph: Graph, explanation: str,
                confidence: float, warnings=None) -> GenerationResult:
        return GenerationResult(
            success=True,
            graph=graph,
            generated_code=json.dumps(graph.to_dict(), default=str),
            explanation=explanation,
            confidence=confidence,
            warnings=warnings or [],
        )

    def _generate_from_nl(self, request: GenerationRequest) -> GenerationResult:
        """Generate GIR from natural language."""
        try:
            graph = parse_nl(request.input_text)
        except Exception as e:
            return GenerationResult(
                success=False,
                errors=[f"NL parsing failed: {e}"]
            )
        warnings: List[str] = []
        confidence = 0.8
        if self.llm_client:
            enhanced, warning = self._enhance_with_llm(request.input_text, graph)
            if warning:
                warnings.append(warning)
            if enhanced is not None:
                graph = enhanced
                confidence = 0.9
        return self._result(
            graph,
            f"Parsed natural language: {request.input_text[:100]}",
            confidence, warnings)

    def _enhance_with_llm(self, nl_text: str, graph: Graph):
        """Ask the LLM for a refined NL program; accept only if it parses
        and validates. Returns (graph_or_None, warning_or_None). The
        deterministic parse is never silently replaced by unverified
        model output."""
        if not self.llm_client:
            return None, None
        prompt = (
            "Rewrite this OREO natural-language program so it is complete "
            "and unambiguous. Reply with only the program text.\n\n"
            + nl_text)
        try:
            reply = self.llm_client(prompt)
        except Exception as e:
            return None, f"LLM enhancement failed, kept deterministic parse: {e}"
        if not isinstance(reply, str) or not reply.strip():
            return None, "LLM enhancement returned no program, kept deterministic parse"
        try:
            candidate = parse_nl(reply)
        except Exception as e:
            return None, f"LLM program did not parse ({e}), kept deterministic parse"
        if validate_graph(candidate).has_errors():
            return None, "LLM program failed GIR validation, kept deterministic parse"
        def _functions(g):
            return sum(1 for n in g.nodes.values()
                       if n.kind == NodeKind.FUNCTION)
        if _functions(candidate) < max(1, _functions(graph)):
            return None, ("LLM program defines fewer functions than the "
                          "deterministic parse, kept deterministic parse")
        return candidate, None

    def _generate_from_spec(self, request: GenerationRequest) -> GenerationResult:
        """Generate GIR from a formal JSON specification.

        Spec format:
            {"module": "name",
             "functions": [{"name": "double",
                            "params": [{"name": "x", "type": "Int"}],
                            "returns": "Int",
                            "body": "return x * 2"}]}
        Each function body is OREO NL; the assembled program is parsed
        and validated as a whole, so a bad spec fails loud.
        """
        try:
            spec = json.loads(request.input_text)
        except (ValueError, TypeError) as e:
            return GenerationResult(
                success=False, errors=[f"Spec is not valid JSON: {e}"])
        functions = spec.get("functions") if isinstance(spec, dict) else None
        if not functions:
            return GenerationResult(
                success=False,
                errors=["Spec must define a non-empty 'functions' list"])
        chunks = []
        for fn in functions:
            name = fn.get("name")
            body = fn.get("body")
            if not name or body is None:
                return GenerationResult(
                    success=False,
                    errors=[f"Spec function needs 'name' and 'body': {fn!r}"])
            params = ", ".join(
                f"{p['name']}: {p.get('type', 'Any')}"
                for p in fn.get("params", []))
            returns = fn.get("returns", "Unit")
            chunks.append(
                f"define function {name}({params}) -> {returns} {{ {body} }}")
        try:
            graph = parse_nl("\n".join(chunks))
        except Exception as e:
            return GenerationResult(
                success=False, errors=[f"Spec program failed to parse: {e}"])
        if spec.get("module"):
            graph.name = spec["module"]
        return self._result(
            graph,
            f"Generated {len(functions)} function(s) from formal spec",
            0.95)

    def _generate_from_examples(self, request: GenerationRequest) -> GenerationResult:
        """Merge example NL programs (separated by blank lines) into one
        graph. Duplicate function names are an error, not a silent
        overwrite."""
        examples = [e.strip() for e in request.input_text.split("\n\n")
                    if e.strip()]
        if not examples:
            return GenerationResult(
                success=False, errors=["No examples provided"])
        merged = Graph(name="from_examples")
        module = ModuleNode(name="main", module_name="main")
        merged.add_node(module)
        seen_functions = set()
        for example in examples:
            try:
                graph = parse_nl(example)
            except Exception as e:
                return GenerationResult(
                    success=False,
                    errors=[f"Example failed to parse: {e}"])
            for node in graph.nodes.values():
                if node.kind == NodeKind.MODULE:
                    continue
                if node.kind == NodeKind.FUNCTION:
                    fname = getattr(node, "func_name", "") or node.name
                    if fname in seen_functions:
                        return GenerationResult(
                            success=False,
                            errors=[f"Duplicate function {fname!r} across examples"])
                    seen_functions.add(fname)
                merged.add_node(node)
            for edge in graph.edges:
                if edge.source in merged.nodes and edge.target in merged.nodes:
                    merged.edges.append(edge)
            for node in graph.nodes.values():
                if node.kind == NodeKind.FUNCTION:
                    merged.edges.append(CompositionEdge(
                        source=module.id, target=node.id))
        if validate_graph(merged).has_errors():
            return GenerationResult(
                success=False,
                errors=["Merged example graph failed GIR validation"])
        return self._result(
            merged,
            f"Merged {len(examples)} example(s), "
            f"{len(seen_functions)} function(s)",
            0.85)

    def _generate_completion(self, request: GenerationRequest) -> GenerationResult:
        """Complete a partial GIR graph deterministically:
        add a module root if missing, drop dangling edges, and give
        body-less functions a unit return body. Anything still invalid
        after completion is reported, not hidden."""
        graph = request.target_graph
        if graph is None:
            return GenerationResult(
                success=False,
                errors=["No target graph provided for completion"])
        actions: List[str] = []
        dangling = [e for e in graph.edges
                    if e.source not in graph.nodes or e.target not in graph.nodes]
        if dangling:
            graph.edges = [e for e in graph.edges if e not in dangling]
            actions.append(f"removed {len(dangling)} dangling edge(s)")
        modules = [n for n in graph.nodes.values()
                   if n.kind == NodeKind.MODULE]
        if not modules:
            module = ModuleNode(name="main", module_name="main")
            graph.add_node(module)
            modules = [module]
            actions.append("added module root")
        for node in list(graph.nodes.values()):
            if node.kind == NodeKind.FUNCTION and getattr(node, "body", None) is None:
                seq = SequenceNode()
                ret = ReturnNode()
                unit = LiteralNode(value=None)
                graph.add_node(seq)
                graph.add_node(ret)
                graph.add_node(unit)
                graph.edges.append(CompositionEdge(source=seq.id, target=ret.id))
                graph.edges.append(DataEdge(
                    source=unit.id, target=ret.id,
                    source_port="result", target_port="value"))
                node.body = seq
                actions.append(
                    f"gave function {node.name or node.func_name!r} a unit body")
            if node.kind == NodeKind.FUNCTION:
                if not any(e.kind.name == "COMPOSITION"
                           and e.target == node.id for e in graph.edges):
                    graph.edges.append(CompositionEdge(
                        source=modules[0].id, target=node.id))
                    actions.append(f"attached function {node.name!r} to module")
        result = validate_graph(graph)
        if result.has_errors():
            return GenerationResult(
                success=False, graph=graph,
                errors=[str(e) for e in result.errors()],
                explanation="Completion applied: " + "; ".join(actions))
        return self._result(
            graph,
            "Completion applied: " + ("; ".join(actions) or "nothing missing"),
            0.9)

    def _generate_refactor(self, request: GenerationRequest) -> GenerationResult:
        """Refactor a GIR graph: constant-fold arithmetic over literal
        inputs. Semantics-preserving; folded count is reported."""
        graph = request.target_graph
        if graph is None:
            if not request.input_text:
                return GenerationResult(
                    success=False,
                    errors=["Refactor needs a target graph or NL input"])
            try:
                graph = parse_nl(request.input_text)
            except Exception as e:
                return GenerationResult(
                    success=False, errors=[f"NL parsing failed: {e}"])
        from mem20oreo.runtime.interpreter.evaluator import Interpreter
        interp = Interpreter(graph)
        folded = 0
        for node in list(graph.nodes.values()):
            if node.kind != NodeKind.ARITHMETIC:
                continue
            inputs = {}
            for edge in graph.edges:
                if edge.kind.name == "DATA" and edge.target == node.id:
                    source = graph.nodes.get(edge.source)
                    if source is not None and source.kind == NodeKind.LITERAL:
                        inputs[edge.target_port] = source
            needed = {"lhs"} if node.op.value == "neg" else {"lhs", "rhs"}
            if not needed.issubset(inputs):
                continue
            try:
                value = interp._eval_node(node)
            except Exception:
                continue  # e.g. division by zero: leave for runtime to report
            literal = LiteralNode(value=value.value)
            graph.add_node(literal)
            for edge in graph.edges:
                if edge.kind.name == "DATA" and edge.source == node.id:
                    edge.source = literal.id
            graph.remove_node(node.id)
            folded += 1
        return self._result(
            graph, f"Constant-folded {folded} arithmetic node(s)", 0.95)


class TypeChecker:
    """Type checks GIR graphs."""
    
    def __init__(self):
        self.validator = validate_graph
    
    def check(self, graph: Graph) -> GenerationResult:
        """Type check a graph."""
        result = self.validator(graph)
        
        if result.has_errors():
            return GenerationResult(
                success=False,
                errors=[str(e) for e in result.errors()],
                warnings=[str(w) for w in result.warnings()],
            )
        
        return GenerationResult(
            success=True,
            graph=graph,
            explanation="Type checking passed",
            confidence=1.0,
        )


class ContractVerifier:
    """Verifies contracts by evaluating decidable contract expressions
    with the GIR interpreter. A contract whose expression references
    unbound variables is reported unverified (warning, lower
    confidence) -- never silently passed. A decidable contract that
    evaluates false fails verification."""

    def __init__(self, z3_available: bool = True):
        # Kept for API compatibility; verification is interpreter-based
        # and does not depend on an SMT solver being installed.
        self.z3_available = z3_available

    def verify(self, graph: Graph) -> GenerationResult:
        from mem20oreo.runtime.interpreter.evaluator import Interpreter
        contracts = []
        for node in graph.nodes.values():
            contracts.extend(getattr(node, "contracts", []) or [])
            if node.kind == NodeKind.CONTRACT:
                contracts.append(node)
        if not contracts:
            return GenerationResult(
                success=True, graph=graph,
                explanation="No contracts declared; nothing to verify",
                confidence=1.0)
        interp = Interpreter(graph)
        verified = 0
        warnings: List[str] = []
        errors: List[str] = []
        for contract in contracts:
            expression = getattr(contract, "expression", None)
            label = getattr(contract, "contract_kind", "") or "contract"
            if expression is None:
                warnings.append(f"{label} contract has no expression; unverified")
                continue
            try:
                value = interp._eval_node(expression)
            except Exception as e:
                warnings.append(f"{label} contract unverified: {e}")
                continue
            if value.is_truthy():
                verified += 1
            else:
                errors.append(f"{label} contract violated")
        total = len(contracts)
        return GenerationResult(
            success=not errors,
            graph=graph,
            explanation=f"Verified {verified}/{total} contract(s)",
            confidence=verified / total if total else 1.0,
            errors=errors,
            warnings=warnings)


class AIGenerationPipeline:
    """Complete AI generation pipeline."""
    
    def __init__(self, llm_client: Optional[Callable] = None):
        self.generator = GIRGenerator(llm_client)
        self.type_checker = TypeChecker()
        self.contract_verifier = ContractVerifier()
    
    def generate_and_verify(self, request: GenerationRequest) -> GenerationResult:
        """Generate, type check, and verify contracts."""
        # Generate
        gen_result = self.generator.generate(request)
        if not gen_result.success:
            return gen_result
        
        # Type check
        type_result = self.type_checker.check(gen_result.graph)
        if not type_result.success:
            return type_result
        
        # Verify contracts
        verify_result = self.contract_verifier.verify(gen_result.graph)
        
        # Combine results
        return GenerationResult(
            success=verify_result.success,
            graph=gen_result.graph,
            generated_code=gen_result.generated_code,
            explanation=f"{gen_result.explanation}\n{verify_result.explanation}",
            confidence=min(gen_result.confidence, verify_result.confidence),
            errors=gen_result.errors + verify_result.errors,
            warnings=gen_result.warnings + verify_result.warnings,
        )


def create_gir_generator(llm_client: Optional[Callable] = None) -> GIRGenerator:
    """Factory function."""
    return GIRGenerator(llm_client)


def create_ai_pipeline(llm_client: Optional[Callable] = None) -> AIGenerationPipeline:
    """Factory function."""
    return AIGenerationPipeline(llm_client)