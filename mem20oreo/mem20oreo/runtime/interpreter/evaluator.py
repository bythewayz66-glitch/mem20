"""
OREO Runtime - Graph Interpreter
Executes GIR graphs directly.
"""

from enum import Enum
from dataclasses import dataclass, field
from typing import Optional, List, Dict, Any, Callable, Set, Union
from collections import defaultdict
import uuid

from mem20oreo.parser.gir import (
    Graph, Node, NodeKind, Edge, EdgeKind, DataEdge, ControlEdge, CompositionEdge,
    LiteralNode, VariableNode, ParameterNode, FunctionNode,
    IfNode, LoopNode, SequenceNode, ParallelNode, ReturnNode,
    ArithmeticNode, LogicNode, ComparisonNode, CallNode,
    ArithmeticOp, LogicOp, ComparisonOp,
    INT, BOOL, STRING, UNIT, FunctionType,
    TypeRef,
    validate_graph,
)


class _Break(Exception):
    """Internal control-flow signal for BreakNode."""


class _Continue(Exception):
    """Internal control-flow signal for ContinueNode."""


class _Return(Exception):
    """Internal control-flow signal carrying a ReturnNode value."""

    def __init__(self, value):
        super().__init__()
        self.value = value


class Value:
    """Runtime value representation."""
    
    def __init__(self, value: Any, type_: Any = None):
        self.value = value
        self.type = type_
    
    def __repr__(self):
        return f"Value({self.value!r}, type={self.type})"
    
    def __eq__(self, other):
        if not isinstance(other, Value):
            return False
        return self.value == other.value and self.type == other.type
    
    def is_truthy(self) -> bool:
        if isinstance(self.value, bool):
            return self.value
        if self.value is None:
            return False
        if isinstance(self.value, (int, float)):
            return self.value != 0
        if isinstance(self.value, str):
            return len(self.value) > 0
        if isinstance(self.value, (list, dict)):
            return len(self.value) > 0
        return True


@dataclass
class StackFrame:
    """Call stack frame."""
    function: FunctionNode
    locals: Dict[str, Value] = field(default_factory=dict)
    pc: int = 0  # program counter - index in sequence
    return_value: Optional[Value] = None
    parent_frame: Optional['StackFrame'] = None


@dataclass
class InterpreterState:
    """Global interpreter state."""
    globals: Dict[str, Value] = field(default_factory=dict)
    call_stack: List[StackFrame] = field(default_factory=list)
    heap: Dict[str, Any] = field(default_factory=dict)  # for allocated objects
    next_heap_id: int = 0
    
    def allocate(self, value: Any) -> str:
        """Allocate object on heap, return reference."""
        ref = f"ref_{self.next_heap_id}"
        self.next_heap_id += 1
        self.heap[ref] = value
        return ref
    
    def get_global(self, name: str) -> Optional[Value]:
        return self.globals.get(name)
    
    def set_global(self, name: str, value: Value):
        self.globals[name] = value
    
    def get_local(self, name: str) -> Optional[Value]:
        for frame in reversed(self.call_stack):
            if name in frame.locals:
                return frame.locals[name]
        return None
    
    def set_local(self, name: str, value: Value):
        for frame in reversed(self.call_stack):
            if name in frame.locals:
                frame.locals[name] = value
                return
        # If not found in any frame, set in current frame
        if self.call_stack:
            self.call_stack[-1].locals[name] = value
        else:
            self.globals[name] = value


class Interpreter:
    """Graph interpreter for OREO GIR."""
    
    def __init__(self, graph: Graph, debug: bool = False):
        self.graph = graph
        self.debug = debug
        self.state = InterpreterState()
        self._node_handlers: Dict[NodeKind, Callable] = {}
        self._register_handlers()
    
    def _register_handlers(self):
        """Register node type handlers."""
        self._node_handlers = {
            NodeKind.LITERAL: self._eval_literal,
            NodeKind.VARIABLE: self._eval_variable,
            NodeKind.PARAMETER: self._eval_parameter,
            NodeKind.FUNCTION: self._eval_function_def,
            NodeKind.CALL: self._eval_call,
            NodeKind.IF: self._eval_if,
            NodeKind.LOOP: self._eval_loop,
            NodeKind.SEQUENCE: self._eval_sequence,
            NodeKind.PARALLEL: self._eval_parallel,
            NodeKind.RETURN: self._eval_return,
            NodeKind.ARITHMETIC: self._eval_arithmetic,
            NodeKind.LOGIC: self._eval_logic,
            NodeKind.COMPARISON: self._eval_comparison,
            NodeKind.CONSTANT: self._eval_constant,
            NodeKind.CAST: self._eval_cast,
            NodeKind.INDEX: self._eval_index,
            NodeKind.FIELD_ACCESS: self._eval_field_access,
            NodeKind.BREAK: self._eval_break,
            NodeKind.CONTINUE: self._eval_continue,
            NodeKind.MATCH: self._eval_match,
            NodeKind.TRY: self._eval_try,
            NodeKind.IO: self._eval_io,
            NodeKind.STATE: self._eval_state,
            NodeKind.EXCEPTION: self._eval_exception,
        }
    
    def run(self, entry_point: str = "main", args: List[Value] = None) -> Value:
        """Run the program starting from entry point."""
        # Validate graph first
        result = validate_graph(self.graph)
        if result.has_errors():
            raise RuntimeError(f"Graph validation failed: {result}")
        
        entry_func = None
        for node in self.graph.nodes.values():
            if node.kind == NodeKind.FUNCTION and entry_point in (
                    node.name, getattr(node, "func_name", "")):
                entry_func = node
                break
        if not entry_func:
            raise RuntimeError(f"No entry function {entry_point!r} found")
        
        # Call entry function
        return self._call_function(entry_func, args or [])
    
    def _call_function(self, func: FunctionNode, args: List[Value]) -> Value:
        """Call a function (or a registered builtin)."""
        builtin = getattr(func, "_builtin", None)
        if builtin is not None:
            result = builtin(*args)
            return result if isinstance(result, Value) else Value(result, UNIT)
        # Create new stack frame
        frame = StackFrame(function=func)
        
        # Bind parameters
        for i, param in enumerate(func.params):
            if i < len(args):
                frame.locals[param.param_name] = args[i]
            elif param.default_value is not None:
                frame.locals[param.param_name] = Value(param.default_value)
            else:
                frame.locals[param.param_name] = Value(None)
        
        self.state.call_stack.append(frame)
        
        try:
            if func.body:
                result = self._eval_node(func.body)
            else:
                result = Value(None, UNIT)
            if frame.return_value is not None:
                result = frame.return_value
            return result
        except _Return as ret:
            return ret.value
        finally:
            self.state.call_stack.pop()
    
    def _eval_node(self, node: Node) -> Value:
        """Evaluate a single node."""
        if self.debug:
            print(f"EVAL: {node.kind.value} ({node.id[:8]}) {node.name}")
        
        handler = self._node_handlers.get(node.kind)
        if handler:
            return handler(node)
        if node.kind in (NodeKind.MODULE, NodeKind.SCOPE,
                         NodeKind.PRIMITIVE_TYPE, NodeKind.COMPOSITE_TYPE,
                         NodeKind.FUNCTION_TYPE, NodeKind.EFFECT_TYPE,
                         NodeKind.GENERIC_TYPE, NodeKind.CONTRACT,
                         NodeKind.ANNOTATION, NodeKind.DOCUMENTATION,
                         NodeKind.SOURCE_MAP, NodeKind.ASYNC,
                         NodeKind.RESOURCE):
            return Value(None, UNIT)
        raise RuntimeError(f"No interpreter handler for node kind {node.kind.value}")
    
    def _get_input_values(self, node: Node) -> Dict[str, Value]:
        """Get values from incoming data edges."""
        inputs = {}
        for edge in self.graph.edges:
            if edge.kind == EdgeKind.DATA and edge.target == node.id:
                source_node = self.graph.nodes.get(edge.source)
                if source_node:
                    # Evaluate source if not already
                    source_value = self._eval_node(source_node)
                    inputs[edge.target_port] = source_value
        return inputs
    
    def _set_output_value(self, node: Node, port: str, value: Value):
        """Set output value (store for downstream nodes)."""
        # In a real implementation, we'd store this on the node or in a value map
        # For now, we'll attach it to the node
        if not hasattr(node, '_outputs'):
            node._outputs = {}
        node._outputs[port] = value
    
    def _get_output_value(self, node: Node, port: str) -> Optional[Value]:
        """Get output value from node."""
        if hasattr(node, '_outputs'):
            return node._outputs.get(port)
        return None
    
    # --- Node Handlers ---
    
    def _eval_literal(self, node: Node) -> Value:
        from mem20oreo.parser.gir import LiteralNode
        if isinstance(node, LiteralNode):
            return Value(node.value, node.literal_type)
        return Value(None)
    
    def _eval_variable(self, node: Node) -> Value:
        from mem20oreo.parser.gir import VariableNode
        if isinstance(node, VariableNode):
            bound = self._get_input(node, "value")
            if bound is not None:
                self.state.set_local(node.var_name, bound)
                return bound
            local = self.state.get_local(node.var_name)
            if local is not None:
                return local
            global_val = self.state.get_global(node.var_name)
            if global_val is not None:
                return global_val
            raise RuntimeError(f"Undefined variable {node.var_name!r}")
        return Value(None)
    
    def _eval_parameter(self, node: Node) -> Value:
        name = getattr(node, "param_name", "") or node.name
        local = self.state.get_local(name)
        if local is not None:
            return local
        if getattr(node, "default_value", None) is not None:
            return Value(node.default_value)
        raise RuntimeError(f"Unbound parameter {name!r}")

    def _eval_constant(self, node: Node) -> Value:
        return Value(getattr(node, "value", None),
                     getattr(node, "const_type", None))

    def _eval_cast(self, node: Node) -> Value:
        value = self._get_input(node, "value")
        if value is None:
            raise RuntimeError("Cast node has no value input")
        target = getattr(getattr(node, "target_type", None), "name", "")
        converters = {"Int": int, "Float": float, "String": str,
                      "Bool": lambda v: Value(v).is_truthy()}
        if target not in converters:
            raise RuntimeError(f"Unsupported cast target {target!r}")
        return Value(converters[target](value.value),
                     getattr(node, "target_type", None))

    def _eval_index(self, node: Node) -> Value:
        collection = self._get_input(node, "collection")
        index = self._get_input(node, "index")
        if collection is None or index is None:
            raise RuntimeError("Index node needs collection and index inputs")
        return Value(collection.value[index.value])

    def _eval_field_access(self, node: Node) -> Value:
        obj = self._get_input(node, "object")
        if obj is None:
            raise RuntimeError("Field access node has no object input")
        field_name = getattr(node, "field_name", "")
        if isinstance(obj.value, dict):
            return Value(obj.value[field_name])
        return Value(getattr(obj.value, field_name))

    def _eval_break(self, node: Node) -> Value:
        raise _Break()

    def _eval_continue(self, node: Node) -> Value:
        raise _Continue()

    def _control_target(self, node: Node, port: str):
        for edge in self.graph.edges:
            if (edge.kind == EdgeKind.CONTROL and edge.source == node.id
                    and port in (edge.source_port, edge.target_port)):
                return self.graph.nodes.get(edge.target)
        return None

    def _eval_match(self, node: Node) -> Value:
        scrutinee = self._get_input(node, "scrutinee")
        if scrutinee is None:
            raise RuntimeError("Match node has no scrutinee input")
        for edge in self.graph.edges:
            if edge.kind != EdgeKind.CONTROL or edge.source != node.id:
                continue
            port = edge.source_port or edge.target_port
            if port == "default" or port == f"case_{scrutinee.value}":
                target = self.graph.nodes.get(edge.target)
                if target is not None:
                    return self._eval_node(target)
        return Value(None, UNIT)

    def _eval_try(self, node: Node) -> Value:
        try_node = self._control_target(node, "try")
        if try_node is None:
            raise RuntimeError("Try node has no try branch")
        try:
            return self._eval_node(try_node)
        except (_Break, _Continue, _Return):
            raise
        except Exception:
            catch = self._control_target(node, "catch")
            if catch is None:
                raise
            return self._eval_node(catch)
        finally:
            finally_node = self._control_target(node, "finally")
            if finally_node is not None:
                self._eval_node(finally_node)

    def _eval_io(self, node: Node) -> Value:
        operation = getattr(node, "operation", "")
        value = self._get_input(node, "value")
        if operation in ("print", "println", "write"):
            print("" if value is None else value.value)
            return Value(None, UNIT)
        if operation in ("read", "read_line"):
            return Value(input(), STRING)
        raise RuntimeError(f"Unsupported IO operation {operation!r}")

    def _eval_state(self, node: Node) -> Value:
        location = getattr(node, "location", "") or node.name
        if getattr(node, "is_read", True):
            value = self.state.get_global(location)
            if value is None:
                raise RuntimeError(f"State location {location!r} is unset")
            return value
        value = self._get_input(node, "value")
        if value is None:
            raise RuntimeError("State write node has no value input")
        self.state.set_global(location, value)
        return value

    def _eval_exception(self, node: Node) -> Value:
        if getattr(node, "is_throw", False):
            value = self._get_input(node, "value")
            raise RuntimeError(
                f"OREO exception: {value.value if value else node.name}")
        return Value(None, UNIT)
    
    def _eval_function_def(self, node: Node) -> Value:
        # Function definitions are registered, not executed inline
        return Value(None, UNIT)
    
    def _eval_call(self, node: Node) -> Value:
        from mem20oreo.parser.gir import CallNode
        if not isinstance(node, CallNode):
            return Value(None)
        func = None
        if isinstance(getattr(node, "function", None), FunctionNode):
            func = node.function
        if func is None:
            for edge in self.graph.edges:
                if (edge.kind == EdgeKind.DATA and edge.target == node.id
                        and edge.target_port == "function"):
                    source = self.graph.nodes.get(edge.source)
                    if source is not None and source.kind == NodeKind.FUNCTION:
                        func = source
                        break
                    if source is not None:
                        name = getattr(source, "var_name", "") or source.name
                        func = self._lookup_function(name)
                        break
        if func is None and node.name:
            func = self._lookup_function(node.name)
        if func is None:
            raise RuntimeError("Function not found for call")
        arg_edges = [e for e in self.graph.edges
                     if e.kind == EdgeKind.DATA and e.target == node.id
                     and e.target_port.startswith("arg")]
        def _arg_index(edge):
            suffix = edge.target_port[3:]
            return int(suffix) if suffix.isdigit() else 0
        args = []
        for edge in sorted(arg_edges, key=_arg_index):
            source = self.graph.nodes.get(edge.source)
            if source is not None:
                args.append(self._eval_node(source))
        return self._call_function(func, args)

    def _lookup_function(self, name: str):
        for candidate in self.graph.nodes.values():
            if candidate.kind == NodeKind.FUNCTION and name in (
                    candidate.name, getattr(candidate, "func_name", "")):
                return candidate
        global_val = self.state.get_global(name)
        if global_val is not None and isinstance(global_val.value, FunctionNode):
            return global_val.value
        return None
    
    def _eval_if(self, node: Node) -> Value:
        from mem20oreo.parser.gir import IfNode
        if not isinstance(node, IfNode):
            return Value(None)
        condition_value = self._get_input(node, "condition")
        if condition_value is None:
            raise RuntimeError("If node has no condition input")
        branch = "then" if condition_value.is_truthy() else "else"
        target = self._control_target(node, branch)
        if target is None:  # legacy graphs: branch -> if edges
            for edge in self.graph.edges:
                if (edge.kind == EdgeKind.CONTROL and edge.target == node.id
                        and edge.target_port == branch):
                    target = self.graph.nodes.get(edge.source)
                    break
        if target is not None:
            return self._eval_node(target)
        return Value(None, UNIT)
    
    def _eval_loop(self, node: Node) -> Value:
        from mem20oreo.parser.gir import LoopNode
        if not isinstance(node, LoopNode):
            return Value(None)
        body_node = self._control_target(node, "body")
        if body_node is None:
            children = self.graph.get_children(node.id)
            body_node = children[0] if children else None
        if body_node is None:
            raise RuntimeError("Loop node has no body")
        collection = self._get_input(node, "collection")
        result = Value(None, UNIT)
        if collection is not None:
            if not isinstance(collection.value, (list, tuple, str)):
                raise RuntimeError("Loop collection is not iterable")
            for item in collection.value:
                if node.iterator_var:
                    self.state.set_local(node.iterator_var, Value(item))
                try:
                    result = self._eval_node(body_node)
                except _Continue:
                    continue
                except _Break:
                    break
            return result
        # While loop: re-evaluate the condition input each iteration.
        # A loop with no condition is an infinite loop by construction;
        # cap iterations so a runaway graph fails loud instead of hanging.
        for _ in range(1_000_000):
            condition = self._get_input(node, "condition")
            if condition is not None and not condition.is_truthy():
                break
            try:
                result = self._eval_node(body_node)
            except _Continue:
                continue
            except _Break:
                break
        else:
            raise RuntimeError("Loop exceeded 1000000 iterations")
        return result
    
    def _eval_sequence(self, node: Node) -> Value:
        from mem20oreo.parser.gir import SequenceNode
        if isinstance(node, SequenceNode):
            result = Value(None, UNIT)
            # Execute children in order (composition edges)
            children = self.graph.get_children(node.id)
            for child in children:
                result = self._eval_node(child)
            return result
        return Value(None)
    
    def _eval_parallel(self, node: Node) -> Value:
        from mem20oreo.parser.gir import ParallelNode
        if isinstance(node, ParallelNode):
            children = self.graph.get_children(node.id)
            results = []
            # In real implementation, would run in parallel
            for child in children:
                results.append(self._eval_node(child))
            return Value(results)
        return Value(None)
    
    def _eval_return(self, node: Node) -> Value:
        from mem20oreo.parser.gir import ReturnNode
        if not isinstance(node, ReturnNode):
            return Value(None)
        ret_value = self._get_input(node, "value") or Value(None, UNIT)
        if self.state.call_stack:
            self.state.call_stack[-1].return_value = ret_value
        raise _Return(ret_value)
    
    def _eval_arithmetic(self, node: Node) -> Value:
        from mem20oreo.parser.gir import ArithmeticNode
        if isinstance(node, ArithmeticNode):
            lhs = self._get_input(node, "lhs")
            if lhs is None:
                raise RuntimeError("Arithmetic node has no lhs input")
            if node.op == ArithmeticOp.NEG:
                return Value(-lhs.value, INT)
            rhs = self._get_input(node, "rhs")
            if rhs is None:
                raise RuntimeError("Arithmetic node has no rhs input")
            
            if node.op == ArithmeticOp.ADD:
                result = lhs.value + rhs.value
            elif node.op == ArithmeticOp.SUB:
                result = lhs.value - rhs.value
            elif node.op == ArithmeticOp.MUL:
                result = lhs.value * rhs.value
            elif node.op == ArithmeticOp.DIV:
                if rhs.value == 0:
                    raise ZeroDivisionError("OREO division by zero")
                result = lhs.value / rhs.value
            elif node.op == ArithmeticOp.MOD:
                if rhs.value == 0:
                    raise ZeroDivisionError("OREO modulo by zero")
                result = lhs.value % rhs.value
            elif node.op == ArithmeticOp.POW:
                result = lhs.value ** rhs.value
            else:
                raise RuntimeError(f"Unsupported arithmetic op {node.op}")
            
            return Value(result, INT)
        return Value(None)
    
    def _eval_logic(self, node: Node) -> Value:
        from mem20oreo.parser.gir import LogicNode
        if not isinstance(node, LogicNode):
            return Value(None)
        lhs = self._get_input(node, "lhs")
        lhs_truthy = lhs.is_truthy() if lhs is not None else False
        if node.op == LogicOp.NOT:
            return Value(not lhs_truthy, BOOL)
        if node.op == LogicOp.AND and not lhs_truthy:
            return Value(False, BOOL)
        if node.op == LogicOp.OR and lhs_truthy:
            return Value(True, BOOL)
        rhs = self._get_input(node, "rhs")
        rhs_truthy = rhs.is_truthy() if rhs is not None else False
        if node.op == LogicOp.AND:
            result = lhs_truthy and rhs_truthy
        elif node.op == LogicOp.OR:
            result = lhs_truthy or rhs_truthy
        elif node.op == LogicOp.XOR:
            result = lhs_truthy != rhs_truthy
        else:
            raise RuntimeError(f"Unsupported logic op {node.op}")
        return Value(result, BOOL)
    
    def _eval_comparison(self, node: Node) -> Value:
        from mem20oreo.parser.gir import ComparisonNode
        if isinstance(node, ComparisonNode):
            lhs = self._get_input(node, "lhs")
            rhs = self._get_input(node, "rhs")
            
            if lhs is None or rhs is None:
                raise RuntimeError("Comparison node needs lhs and rhs inputs")
            
            if node.op == ComparisonOp.EQ:
                result = lhs.value == rhs.value
            elif node.op == ComparisonOp.NE:
                result = lhs.value != rhs.value
            elif node.op == ComparisonOp.LT:
                result = lhs.value < rhs.value
            elif node.op == ComparisonOp.LE:
                result = lhs.value <= rhs.value
            elif node.op == ComparisonOp.GT:
                result = lhs.value > rhs.value
            elif node.op == ComparisonOp.GE:
                result = lhs.value >= rhs.value
            else:
                result = False
            
            return Value(result, BOOL)
        return Value(None)
    
    def _get_input(self, node: Node, port: str) -> Optional[Value]:
        """Get input value from a specific port."""
        for edge in self.graph.edges:
            if edge.kind == EdgeKind.DATA and edge.target == node.id and edge.target_port == port:
                source = self.graph.nodes.get(edge.source)
                if source:
                    return self._eval_node(source)
        return None


# --- Built-in Functions ---

BUILTINS = {
    "print": lambda *args: print(*[a.value if isinstance(a, Value) else a for a in args]),
    "println": lambda *args: print(*[a.value if isinstance(a, Value) else a for a in args]),
    "read_line": lambda: Value(input(), STRING),
    "int_parse": lambda s: Value(int(s.value), INT) if isinstance(s, Value) else Value(int(s), INT),
    "float_parse": lambda s: Value(float(s.value), INT) if isinstance(s, Value) else Value(float(s), INT),
    "string_concat": lambda a, b: Value(str(a.value) + str(b.value), STRING),
    "string_length": lambda s: Value(len(s.value), INT) if isinstance(s, Value) else Value(len(s), INT),
}


def create_interpreter(graph: Graph, debug: bool = False) -> Interpreter:
    """Create and configure an interpreter with builtins."""
    interp = Interpreter(graph, debug)
    
    # Register builtins as global functions
    for name, func in BUILTINS.items():
        # Create a function node for each builtin
        func_node = FunctionNode(
            func_name=name,
            params=[],
            return_type=TypeRef("Unit"),
            is_public=True
        )
        func_node._builtin = func
        interp.state.set_global(name, Value(func_node))
    
    return interp


def interpret(graph: Graph, entry: str = "main", args: List = None, debug: bool = False) -> Value:
    """Convenience function to interpret a graph."""
    interp = create_interpreter(graph, debug)
    return interp.run(entry, [Value(a) for a in (args or [])])