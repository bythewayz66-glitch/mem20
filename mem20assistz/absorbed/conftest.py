"""Absorbed-suite conftest: estate import bootstrap for this subtree.

Pytest does not load the estate-root conftest when the collected paths
share a deeper common ancestor (as absorbed suites do), so the import
invariants estate suites rely on -- absorbed-package finder,
namespace-shadow resolution for top-level projects, NO_PROXY
sanitisation -- are installed here via the shared bootstrap module at
the estate root. See _mem20_pytest_bootstrap.py for the full rationale.
"""

import importlib.util
import os
import sys


def _install_bootstrap():
    here = os.path.dirname(os.path.abspath(__file__))
    estate_root = os.path.dirname(os.path.dirname(here))
    candidate = os.path.join(estate_root, "_mem20_pytest_bootstrap.py")
    if not os.path.isfile(candidate):
        return
    spec = importlib.util.spec_from_file_location(
        "_mem20_pytest_bootstrap", candidate
    )
    if spec and spec.loader:
        mod = importlib.util.module_from_spec(spec)
        sys.modules.setdefault("_mem20_pytest_bootstrap", mod)
        spec.loader.exec_module(mod)
        mod.install(estate_root)


_install_bootstrap()
