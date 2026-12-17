# OREO implementation status (Dec 17, 2026)

What runs today, verified by the test suite in `mem20oreo/tests/` plus
`mem20agentz/tests/test_oreo.py`, `test_oreditor.py`, `test_graphstore.py`
(79 passed on Dec 17, 2026; baseline was 40 passed, 2 xfailed, 1 failed
on the missing React build).

## Pipeline

Natural language → GIR → validate → interpret, and GIR → Python backend
→ exec, agree on the standard integration cases
(`test_harness/integration`), including recursion (factorial(5) = 120
through both paths).

```python
from mem20oreo.parser.nl_parser.semantic_parser import parse_nl
from mem20oreo.runtime.interpreter.evaluator import interpret

program = """
define function fact(n: Int) -> Int {
  if n <= 1 then { return 1 } else { return n * fact(n - 1) }
}
define function main() -> Int { return fact(5) }
"""
assert interpret(parse_nl(program)).value == 120
```

Grammar notes: functions need parentheses and typed parameters
(`define function main() -> Int { ... }`); operator words (`add`,
`plus`, …) are reserved and cannot be function names; the
`returns`-keyword form is not supported — use a brace body with
`return`.

## Subsystems

- **GIR** (`parser/gir`): nodes/edges are identity-hashable, the
  validator re-checks edge endpoints (`DANGLING_EDGE`), port types are
  compatibility-checked on data edges, trait bounds resolve through the
  type environment and unknown traits are errors.
- **Runtime** (`runtime/interpreter`): full graph interpreter — calls
  (incl. builtins and recursion), if/else, for-each and while loops
  with break/continue, match, try/catch/finally, cast, index, field
  access, IO and state nodes. Division/modulo by zero and undefined
  variables fail loud. Loop iteration is capped at 1,000,000.
- **Compiler** (`runtime/compiler`): the Python backend emits runnable
  code for every function (not just the entry point). Bytecode and
  LLVM-IR backends emit their respective text forms; they are not
  executed by the test suite.
- **AI integration** (`ai_integration/codegen`): all generation modes
  work — NL, formal JSON spec, merge-from-examples, deterministic
  completion of partial graphs, and constant-folding refactor. LLM
  enhancement is accepted only when the model program parses,
  validates, and defines at least as many functions as the
  deterministic parse. Contract verification evaluates decidable
  contracts with the interpreter; undecidable contracts are reported
  unverified with reduced confidence, never fake-passed.
- **Visual editor** (`visual_editor`): canvas renderer with
  auto-layout, node registry/palette (every palette kind constructs),
  interaction handler. The architecture talk+draw web editor is served
  by `mem20agentz.oreditor` together with the React editor at
  `/react`, health at `/healthz`.
- **Test harness** (`test_harness`): seeded property tests, seeded
  parser fuzzer (parse-or-ParseError invariant), integration runner,
  and a model checker (reachability, branch deadlock, unbounded-loop
  termination risk, dangling edges).

## Install from a bare checkout

```bash
pip install ./mem20oreo ./mem20agentz
cd mem20agentz/web && npm ci && npm run build   # React bundle into the package
python -m pytest mem20oreo/tests mem20agentz/tests/test_oreditor.py
mem20agentz oreo editor --forever --port 8765   # /editor, /react, /healthz
```

The editor runs standalone with an in-memory graph store when no mem20
substrate backend is attached (`/healthz` reports `"store":
"in-memory"`); attach a backend for durable storage.

As a service: `sudo mem20agentz/scripts/install_oreo_editor.sh`
installs `/opt/oreo-editor` + `oreo-editor.service` with start-limit
protection against crash loops.

## Known limits (honest list)

- The Rust IDE toolchain under `mem20oreo/IDE/` is not built or tested
  by the Python suite.
- Bytecode/LLVM backends are text emitters, not executed targets.
- Contract verification is decidable-expression evaluation, not SMT
  proof; contracts over unbound variables are unverified.
- The NL grammar is the documented subset above; architecture NL
  (pages/databases/includes) is the separate GraphLang engine.
