"""
OREO Runtime - Compiler Backends
Compiles GIR graphs to various target formats.
"""

from abc import ABC, abstractmethod
from dataclasses import dataclass, field
from typing import Optional, List, Dict, Any, Set
from enum import Enum

from mem20oreo.parser.gir import (
    Graph, Node, NodeKind, Edge, EdgeKind,
    FunctionNode, TypeRef,
    INT, BOOL, STRING, UNIT, FunctionType,
)


class TargetBackend(Enum):
    """Compilation target backends."""
    BYTECODE = "bytecode"      # Custom bytecode for VM
    LLVM_IR = "llvm_ir"        # LLVM Intermediate Representation
    WASM = "wasm"              # WebAssembly
    C = "c"                    # C source code
    RUST = "rust"              # Rust source code
    PYTHON = "python"          # Python source code
    JAVASCRIPT = "javascript"  # JavaScript/TypeScript


@dataclass
class CompilationUnit:
    """A unit of compilation (function or module)."""
    name: str
    graph: Graph
    entry_function: Optional[str] = None
    metadata: Dict[str, Any] = field(default_factory=dict)


@dataclass
class CompilationResult:
    """Result of compilation."""
    success: bool
    output: str = ""
    errors: List[str] = field(default_factory=list)
    warnings: List[str] = field(default_factory=list)
    artifacts: Dict[str, Any] = field(default_factory=dict)  # backend-specific


class CompilerBackend(ABC):
    """Abstract compiler backend."""
    
    def __init__(self, target: TargetBackend):
        self.target = target
    
    @abstractmethod
    def compile(self, unit: CompilationUnit) -> CompilationResult:
        """Compile a compilation unit."""
        pass
    
    @abstractmethod
    def get_file_extension(self) -> str:
        """Get output file extension."""
        pass


class BytecodeCompiler(CompilerBackend):
    """Compiles GIR to custom bytecode for OREO VM."""
    
    def __init__(self):
        super().__init__(TargetBackend.BYTECODE)
        self.instruction_counter = 0
        self.string_pool: List[str] = []
        self.function_table: Dict[str, int] = {}
    
    def get_file_extension(self) -> str:
        return ".oreobc"
    
    def compile(self, unit: CompilationUnit) -> CompilationResult:
        self.instruction_counter = 0
        self.string_pool = []
        self.function_table = {}
        
        bytecode = []
        bytecode.append("; OREO Bytecode v1")
        bytecode.append(f"; Module: {unit.name}")
        bytecode.append("")
        
        # Collect all functions
        functions = [n for n in unit.graph.nodes.values() if n.kind == NodeKind.FUNCTION]
        
        # Build function table
        for i, func in enumerate(functions):
            self.function_table[func.name] = i
        
        # String pool
        if self.string_pool:
            bytecode.append(".strings:")
            for i, s in enumerate(self.string_pool):
                bytecode.append(f'  {i}: "{self._escape_string(s)}"')
            bytecode.append("")
        
        # Function table
        bytecode.append(".functions:")
        for name, idx in self.function_table.items():
            bytecode.append(f"  {idx}: {name}")
        bytecode.append("")
        
        # Compile each function
        for func in functions:
            if func.name == unit.entry_function or unit.entry_function is None:
                func_bytecode = self._compile_function(func, unit.graph)
                bytecode.extend(func_bytecode)
                bytecode.append("")
        
        return CompilationResult(
            success=True,
            output="\n".join(bytecode),
            artifacts={"functions": self.function_table, "strings": self.string_pool}
        )
    
    def _compile_function(self, func: FunctionNode, graph: Graph) -> List[str]:
        lines = []
        lines.append(f".function {func.name}:")
        lines.append(f"  ; params: {len(func.params)}")
        lines.append(f"  ; returns: {func.return_type}")
        lines.append(f"  ; effects: {func.effects}")
        
        # Allocate locals for parameters
        for i, param in enumerate(func.params):
            lines.append(f"  param {i} -> local {i}  ; {param.param_name}: {param.param_type}")
        
        # Compile body
        if func.body:
            body_code = self._compile_node(func.body, graph, local_offset=len(func.params))
            lines.extend(body_code)
        else:
            lines.append("  ret  ; implicit return")
        
        lines.append("  end")
        return lines
    
    def _compile_node(self, node: Node, graph: Graph, local_offset: int = 0, indent: str = "  ") -> List[str]:
        lines = []
        
        if node.kind == NodeKind.LITERAL:
            from mem20oreo.parser.gir import LiteralNode
            if isinstance(node, LiteralNode):
                val = node.value
                if isinstance(val, str):
                    str_idx = self._get_string_index(val)
                    lines.append(f"{indent}ldstr {str_idx}")
                elif isinstance(val, bool):
                    lines.append(f"{indent}ldbool {1 if val else 0}")
                elif isinstance(val, int):
                    lines.append(f"{indent}ldint {val}")
                elif isinstance(val, float):
                    lines.append(f"{indent}ldfloat {val}")
                else:
                    lines.append(f"{indent}ldnull")
        
        elif node.kind == NodeKind.VARIABLE:
            from mem20oreo.parser.gir import VariableNode
            if isinstance(node, VariableNode):
                # Find local index
                local_idx = self._find_local(node.var_name, graph)
                if local_idx >= 0:
                    lines.append(f"{indent}ldloc {local_offset + local_idx}")
                else:
                    lines.append(f"{indent}ldglob {node.var_name}")
        
        elif node.kind == NodeKind.CALL:
            from mem20oreo.parser.gir import CallNode
            if isinstance(node, CallNode):
                # Compile arguments in reverse order (stack-based)
                arg_edges = [e for e in graph.edges 
                            if e.kind == EdgeKind.DATA and e.target == node.id and e.target_port.startswith("arg")]
                arg_edges.sort(key=lambda e: e.target_port)  # arg0, arg1, ...
                
                for edge in arg_edges:
                    source = graph.nodes.get(edge.source)
                    if source:
                        lines.extend(self._compile_node(source, graph, local_offset, indent))
                
                # Function reference
                func_edge = next((e for e in graph.edges 
                                 if e.kind == EdgeKind.DATA and e.target == node.id and e.target_port == "function"), None)
                if func_edge:
                    func_node = graph.nodes.get(func_edge.source)
                    if func_node and func_node.kind == NodeKind.FUNCTION:
                        func_idx = self.function_table.get(func_node.name, -1)
                        if func_idx >= 0:
                            lines.append(f"{indent}call {func_idx}")
                        else:
                            lines.append(f"{indent}call_dyn  ; {func_node.name}")
        
        elif node.kind == NodeKind.ARITHMETIC:
            from mem20oreo.parser.gir import ArithmeticNode, ArithmeticOp
            if isinstance(node, ArithmeticNode):
                # Get operands
                lhs_edge = next((e for e in graph.edges 
                                if e.kind == EdgeKind.DATA and e.target == node.id and e.target_port == "lhs"), None)
                rhs_edge = next((e for e in graph.edges 
                                if e.kind == EdgeKind.DATA and e.target == node.id and e.target_port == "rhs"), None)
                
                if lhs_edge:
                    source = graph.nodes.get(lhs_edge.source)
                    if source:
                        lines.extend(self._compile_node(source, graph, local_offset, indent))
                
                if rhs_edge:
                    source = graph.nodes.get(rhs_edge.source)
                    if source:
                        lines.extend(self._compile_node(source, graph, local_offset, indent))
                
                op_map = {
                    ArithmeticOp.ADD: "add",
                    ArithmeticOp.SUB: "sub",
                    ArithmeticOp.MUL: "mul",
                    ArithmeticOp.DIV: "div",
                    ArithmeticOp.MOD: "mod",
                }
                lines.append(f"{indent}{op_map.get(node.op, 'add')}")
        
        elif node.kind == NodeKind.RETURN:
            from mem20oreo.parser.gir import ReturnNode
            if isinstance(node, ReturnNode):
                # Get return value
                val_edge = next((e for e in graph.edges 
                                if e.kind == EdgeKind.DATA and e.source == node.id and e.source_port == "value"), None)
                if val_edge:
                    source = graph.nodes.get(val_edge.target)
                    if source:
                        lines.extend(self._compile_node(source, graph, local_offset, indent))
                lines.append(f"{indent}ret")
        
        elif node.kind == NodeKind.SEQUENCE:
            children = graph.get_children(node.id)
            for child in children:
                lines.extend(self._compile_node(child, graph, local_offset, indent))
        
        elif node.kind == NodeKind.IF:
            from mem20oreo.parser.gir import IfNode
            if isinstance(node, IfNode):
                # Condition
                cond_edge = next((e for e in graph.edges 
                                 if e.kind == EdgeKind.DATA and e.target == node.id and e.target_port == "condition"), None)
                if cond_edge:
                    source = graph.nodes.get(cond_edge.source)
                    if source:
                        lines.extend(self._compile_node(source, graph, local_offset, indent))
                
                lines.append(f"{indent}brfalse ELSE_{node.id[:8]}")
                
                # Then branch
                then_edge = next((e for e in graph.edges 
                                 if e.kind == EdgeKind.CONTROL and e.source == node.id and e.source_port == "then"), None)
                if then_edge:
                    then_node = graph.nodes.get(then_edge.target)
                    if then_node:
                        lines.extend(self._compile_node(then_node, graph, local_offset, indent))
                
                lines.append(f"{indent}br END_{node.id[:8]}")
                lines.append(f"{indent}ELSE_{node.id[:8]}:")
                
                # Else branch
                else_edge = next((e for e in graph.edges 
                                 if e.kind == EdgeKind.CONTROL and e.source == node.id and e.source_port == "else"), None)
                if else_edge:
                    else_node = graph.nodes.get(else_edge.target)
                    if else_node:
                        lines.extend(self._compile_node(else_node, graph, local_offset, indent))
                
                lines.append(f"{indent}END_{node.id[:8]}:")
        
        return lines
    
    def _get_string_index(self, s: str) -> int:
        if s in self.string_pool:
            return self.string_pool.index(s)
        self.string_pool.append(s)
        return len(self.string_pool) - 1
    
    def _find_local(self, name: str, graph: Graph) -> int:
        # Simplified - would need proper scope analysis
        return -1
    
    def _escape_string(self, s: str) -> str:
        return s.replace('"', '\\"').replace('\n', '\\n').replace('\t', '\\t')


class LLVMIRCompiler(CompilerBackend):
    """Compiles GIR to LLVM IR."""
    
    def __init__(self):
        super().__init__(TargetBackend.LLVM_IR)
    
    def get_file_extension(self) -> str:
        return ".ll"
    
    def compile(self, unit: CompilationUnit) -> CompilationResult:
        lines = []
        lines.append("; ModuleID = 'oreo_module'")
        lines.append(f'source_filename = "{unit.name}.oreo"')
        lines.append("")
        
        # Declare external functions
        lines.append("declare i32 @printf(i8*, ...)")
        lines.append("declare i32 @scanf(i8*, ...)")
        lines.append("")
        
        # Compile functions
        functions = [n for n in unit.graph.nodes.values() if n.kind == NodeKind.FUNCTION]
        for func in functions:
            if func.name == unit.entry_function or unit.entry_function is None:
                func_ir = self._compile_function(func, unit.graph)
                lines.extend(func_ir)
                lines.append("")
        
        return CompilationResult(
            success=True,
            output="\n".join(lines)
        )
    
    def _compile_function(self, func: FunctionNode, graph: Graph) -> List[str]:
        lines = []
        
        # Function signature
        ret_type = self._type_to_llvm(func.return_type) if func.return_type else "void"
        param_types = [self._type_to_llvm(p.param_type) for p in func.params]
        params_str = ", ".join(f"{t} %{p.param_name}" for p, t in zip(func.params, param_types))
        
        lines.append(f"define {ret_type} @{func.name}({params_str}) {{")
        lines.append("entry:")
        
        # Allocate stack slots for parameters
        for param in func.params:
            llvm_type = self._type_to_llvm(param.param_type)
            lines.append(f"  %{{param.param_name}}.addr = alloca {llvm_type}")
            lines.append(f"  store {llvm_type} %{param.param_name}, {llvm_type}* %{param.param_name}.addr")
        
        # Compile body
        if func.body:
            body_code = self._compile_node(func.body, graph)
            lines.extend(f"  {line}" for line in body_code)
        else:
            if ret_type != "void":
                lines.append(f"  ret {ret_type} 0")
            else:
                lines.append("  ret void")
        
        lines.append("}")
        return lines
    
    def _compile_node(self, node: Node, graph: Graph) -> List[str]:
        lines = []
        
        if node.kind == NodeKind.LITERAL:
            from mem20oreo.parser.gir import LiteralNode
            if isinstance(node, LiteralNode):
                val = node.value
                if isinstance(val, int):
                    lines.append(f"; literal: {val}")
                elif isinstance(val, bool):
                    lines.append(f"; literal: {1 if val else 0}")
                elif isinstance(val, str):
                    lines.append(f"; literal: \"{val}\"")
        
        elif node.kind == NodeKind.RETURN:
            from mem20oreo.parser.gir import ReturnNode
            if isinstance(node, ReturnNode):
                val_edge = next((e for e in graph.edges 
                                if e.kind == EdgeKind.DATA and e.source == node.id and e.source_port == "value"), None)
                if val_edge:
                    # Simplified
                    lines.append("ret i32 0")
                else:
                    lines.append("ret void")
        
        return lines
    
    def _type_to_llvm(self, type_ref: TypeRef) -> str:
        if not type_ref:
            return "i32"
        
        name = type_ref.name.lower()
        if name in ("int", "integer"):
            return "i32"
        elif name in ("bool", "boolean"):
            return "i1"
        elif name in ("float", "double"):
            return "double"
        elif name in ("string", "str"):
            return "i8*"
        elif name in ("unit", "void"):
            return "void"
        else:
            return "i32"  # Default


class PythonCompiler(CompilerBackend):
    """Compiles GIR to Python source code."""
    
    def __init__(self):
        super().__init__(TargetBackend.PYTHON)
    
    def get_file_extension(self) -> str:
        return ".py"
    
    def compile(self, unit: CompilationUnit) -> CompilationResult:
        lines = []
        lines.append("# Generated by OREO Python Compiler")
        lines.append(f"# Module: {unit.name}")
        lines.append("")
        
        # Imports
        lines.append("from typing import Any, List, Dict, Optional")
        lines.append("")
        
        # Compile functions
        functions = [n for n in unit.graph.nodes.values() if n.kind == NodeKind.FUNCTION]
        # Emit every function: helpers/recursion must exist at runtime.
        for func in functions:
            func_code = self._compile_function(func, unit.graph)
            lines.extend(func_code)
            lines.append("")
        
        # Main entry point
        if unit.entry_function:
            lines.append("if __name__ == '__main__':")
            lines.append(f"    {unit.entry_function}()")
        
        return CompilationResult(
            success=True,
            output="\n".join(lines)
        )
    
    def _compile_function(self, func: FunctionNode, graph: Graph) -> List[str]:
        lines = []
        
        # Function signature
        params = [p.param_name for p in func.params]
        params_str = ", ".join(params)
        
        lines.append(f"def {func.name}({params_str}):")
        
        if func.body:
            body_code = self._compile_node(func.body, graph, indent="    ")
            lines.extend(body_code)
        else:
            lines.append("    pass")
        
        return lines
    
    def _input_node(self, node: Node, graph: Graph, port: str):
        edge = next((e for e in graph.edges
                     if e.kind == EdgeKind.DATA and e.target == node.id
                     and e.target_port == port), None)
        return graph.nodes.get(edge.source) if edge else None

    def _branch_node(self, node: Node, graph: Graph, port: str):
        edge = next((e for e in graph.edges
                     if e.kind == EdgeKind.CONTROL and e.source == node.id
                     and port in (e.source_port, e.target_port)), None)
        return graph.nodes.get(edge.target) if edge else None

    def _compile_expr(self, node: Node, graph: Graph) -> str:
        """Compile an expression node to a Python expression string."""
        kind = node.kind
        if kind == NodeKind.LITERAL:
            return repr(getattr(node, "value", None))
        if kind == NodeKind.CONSTANT:
            return repr(getattr(node, "value", None))
        if kind == NodeKind.VARIABLE:
            return getattr(node, "var_name", "") or node.name
        if kind == NodeKind.PARAMETER:
            return getattr(node, "param_name", "") or node.name
        if kind in (NodeKind.ARITHMETIC, NodeKind.LOGIC, NodeKind.COMPARISON):
            lhs_node = self._input_node(node, graph, "lhs")
            if lhs_node is None:
                raise ValueError(f"{kind.value} node has no lhs input")
            lhs = self._compile_expr(lhs_node, graph)
            op = node.op.value
            if op == "neg":
                return f"(-{lhs})"
            if op == "not":
                return f"(not {lhs})"
            rhs_node = self._input_node(node, graph, "rhs")
            if rhs_node is None:
                raise ValueError(f"{kind.value} node has no rhs input")
            rhs = self._compile_expr(rhs_node, graph)
            symbol = {"add": "+", "sub": "-", "mul": "*", "div": "/",
                      "mod": "%", "pow": "**", "and": "and", "or": "or",
                      "xor": "^", "eq": "==", "ne": "!=", "lt": "<",
                      "le": "<=", "gt": ">", "ge": ">="}[op]
            return f"({lhs} {symbol} {rhs})"
        if kind == NodeKind.CALL:
            func_edge = next((e for e in graph.edges
                              if e.kind == EdgeKind.DATA and e.target == node.id
                              and e.target_port == "function"), None)
            func_name = node.name
            if func_edge:
                func_node = graph.nodes.get(func_edge.source)
                if func_node is not None:
                    func_name = (getattr(func_node, "func_name", "")
                                 or func_node.name
                                 or getattr(func_node, "var_name", ""))
            if not func_name:
                raise ValueError("Call node has no resolvable function")
            arg_edges = [e for e in graph.edges
                         if e.kind == EdgeKind.DATA and e.target == node.id
                         and e.target_port.startswith("arg")]
            arg_edges.sort(key=lambda e: int(e.target_port[3:])
                           if e.target_port[3:].isdigit() else 0)
            args = [self._compile_expr(graph.nodes[e.source], graph)
                    for e in arg_edges if e.source in graph.nodes]
            return f"{func_name}({', '.join(args)})"
        if kind == NodeKind.INDEX:
            collection = self._input_node(node, graph, "collection")
            index = self._input_node(node, graph, "index")
            return (f"{self._compile_expr(collection, graph)}"
                    f"[{self._compile_expr(index, graph)}]")
        if kind == NodeKind.FIELD_ACCESS:
            obj = self._input_node(node, graph, "object")
            return f"{self._compile_expr(obj, graph)}.{node.field_name}"
        if kind == NodeKind.CAST:
            value = self._input_node(node, graph, "value")
            target = getattr(getattr(node, "target_type", None), "name", "")
            converter = {"Int": "int", "Float": "float",
                         "String": "str", "Bool": "bool"}.get(target)
            if converter is None:
                raise ValueError(f"Unsupported cast target {target!r}")
            return f"{converter}({self._compile_expr(value, graph)})"
        raise ValueError(f"Cannot compile {kind.value} node as expression")

    def _compile_node(self, node: Node, graph: Graph, indent: str = "    ") -> List[str]:
        """Compile a statement node to Python source lines."""
        kind = node.kind
        if kind == NodeKind.SEQUENCE:
            lines: List[str] = []
            for child in graph.get_children(node.id):
                lines.extend(self._compile_node(child, graph, indent))
            return lines or [f"{indent}pass"]
        if kind == NodeKind.RETURN:
            value = self._input_node(node, graph, "value")
            if value is None:
                return [f"{indent}return"]
            return [f"{indent}return {self._compile_expr(value, graph)}"]
        if kind == NodeKind.IF:
            condition = self._input_node(node, graph, "condition")
            if condition is None:
                raise ValueError("If node has no condition input")
            lines = [f"{indent}if {self._compile_expr(condition, graph)}:"]
            then_node = self._branch_node(node, graph, "then")
            lines.extend(self._compile_node(then_node, graph, indent + "    ")
                         if then_node else [f"{indent}    pass"])
            else_node = self._branch_node(node, graph, "else")
            if else_node is not None:
                lines.append(f"{indent}else:")
                lines.extend(self._compile_node(else_node, graph, indent + "    "))
            return lines
        if kind == NodeKind.LOOP:
            body = self._branch_node(node, graph, "body")
            collection = self._input_node(node, graph, "collection")
            condition = self._input_node(node, graph, "condition")
            if collection is not None:
                var = getattr(node, "iterator_var", None) or "_item"
                lines = [f"{indent}for {var} in "
                         f"{self._compile_expr(collection, graph)}:"]
            elif condition is not None:
                lines = [f"{indent}while {self._compile_expr(condition, graph)}:"]
            else:
                lines = [f"{indent}while True:"]
            lines.extend(self._compile_node(body, graph, indent + "    ")
                         if body else [f"{indent}    pass"])
            return lines
        if kind == NodeKind.BREAK:
            return [f"{indent}break"]
        if kind == NodeKind.CONTINUE:
            return [f"{indent}continue"]
        if kind == NodeKind.VARIABLE:
            value = self._input_node(node, graph, "value")
            if value is not None:
                name = getattr(node, "var_name", "") or node.name
                return [f"{indent}{name} = {self._compile_expr(value, graph)}"]
            return [f"{indent}{self._compile_expr(node, graph)}"]
        if kind == NodeKind.TRY:
            lines = [f"{indent}try:"]
            try_node = self._branch_node(node, graph, "try")
            lines.extend(self._compile_node(try_node, graph, indent + "    ")
                         if try_node else [f"{indent}    pass"])
            catch = self._branch_node(node, graph, "catch")
            if catch is not None:
                lines.append(f"{indent}except Exception:")
                lines.extend(self._compile_node(catch, graph, indent + "    "))
            finally_node = self._branch_node(node, graph, "finally")
            if finally_node is not None:
                lines.append(f"{indent}finally:")
                lines.extend(self._compile_node(finally_node, graph, indent + "    "))
            return lines
        # Expression statement (call, arithmetic, literal, ...)
        return [f"{indent}{self._compile_expr(node, graph)}"]


class Compiler:
    """Main compiler coordinating multiple backends."""
    
    def __init__(self):
        self.backends: Dict[TargetBackend, CompilerBackend] = {
            TargetBackend.BYTECODE: BytecodeCompiler(),
            TargetBackend.LLVM_IR: LLVMIRCompiler(),
            TargetBackend.PYTHON: PythonCompiler(),
        }
    
    def register_backend(self, backend: CompilerBackend):
        self.backends[backend.target] = backend
    
    def compile(self, graph: Graph, target: TargetBackend, 
                entry_function: str = None, module_name: str = "main") -> CompilationResult:
        """Compile graph to target backend."""
        if target not in self.backends:
            return CompilationResult(
                success=False,
                errors=[f"Unknown target backend: {target}"]
            )
        
        unit = CompilationUnit(
            name=module_name,
            graph=graph,
            entry_function=entry_function
        )
        
        backend = self.backends[target]
        return backend.compile(unit)
    
    def get_available_targets(self) -> List[TargetBackend]:
        return list(self.backends.keys())


def create_compiler() -> Compiler:
    """Factory function to create compiler with default backends."""
    return Compiler()