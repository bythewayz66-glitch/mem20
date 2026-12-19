"""Root package for mem20corez. Implementation in mem20corez.mem20corez.

The outer directory is the project root; the real package (mlp, cli, ...)
lives in the inner mem20corez/ directory. Extend __path__ to the inner
package like the sibling subsystems (mem20dreamz, mem20cliz, mem20agentz)
do, so ``from mem20corez import mlp`` resolves the same whether the estate
root or the project root comes first on sys.path. Without this, the outer
package shadowed the inner one and every submodule import failed with
"cannot import name 'mlp' from 'mem20corez'".
"""
from __future__ import annotations

import os as _os

_inner = _os.path.join(_os.path.dirname(__file__), "mem20corez")
__path__ = [_inner] + list(__path__)  # type: ignore

__version__ = "0.2.0"
