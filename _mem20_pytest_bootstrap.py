"""Shared pytest import bootstrap for absorbed-package suites.

Absorbed suites live at <host>/absorbed/<pkg>/.../tests. When pytest
collects them, the collected paths share a deeper common ancestor than
the estate root, so the estate-root conftest.py never loads -- and with
it go the import invariants every estate suite relies on:

1. Absorbed packages are importable by their bare mem20<name>z names
   only through _mem20_absorbed_finder (map-driven,
   .mem20-absorbed-map.json).
2. Top-level estate projects (mem20secretz, mem20sitemapz, mem20ops,
   ...) resolve to their real inner package, not to the outer project
   directory matched as a namespace package. The root conftest fixes
   this with a meta-path finder for namespace-shadowed projects plus
   each project's package parent on sys.path; mirror that here.
3. NO_PROXY entries with bracketed IPv6 literals are dropped: curl
   accepts them, httpx misparses them and raises while merely
   constructing a client (same sanitisation as the root conftest).

Each <host>/absorbed/conftest.py loads this module by file location
and calls install(). Idempotent: safe to call from several conftests
in one session.
"""

from __future__ import annotations

import importlib.abc
import importlib.util
import os
import sys

_SKIP = {
    ".git", ".venv", "venv", "node_modules", "__pycache__",
    "site-packages", "secrets", "backups", "data", "store", "build",
    "dist", "mem", "packaging", "roadmaps", "notes", "proof",
    "verification", "systemd", "docs",
}

_INSTALLED = False


def _sanitize_no_proxy():
    for var in ("NO_PROXY", "no_proxy"):
        entries = [e.strip() for e in os.environ.get(var, "").split(",")]
        entries = [e for e in entries if e and "[" not in e and "]" not in e]
        for loop in ("localhost", "127.0.0.1"):
            if loop not in entries:
                entries.append(loop)
        os.environ[var] = ",".join(entries)


def _project_roots(estate_root):
    roots = []
    for name in sorted(os.listdir(estate_root)):
        if name in _SKIP or name.startswith("."):
            continue
        path = os.path.join(estate_root, name)
        if not os.path.isdir(path):
            continue
        if os.path.exists(os.path.join(path, "pyproject.toml")) or \
                os.path.isfile(os.path.join(path, "__init__.py")) or \
                os.path.isdir(os.path.join(path, "tests")):
            roots.append(path)
    return roots


def _importable(project):
    mod = os.path.basename(project).replace("-", "_")
    for candidate in (os.path.join(project, "src", mod),
                      os.path.join(project, mod)):
        if os.path.isfile(os.path.join(candidate, "__init__.py")):
            return mod, os.path.dirname(candidate)
    return None


class _EstatePackageFinder(importlib.abc.MetaPathFinder):
    """Resolve namespace-shadowed estate projects to the real package.

    Mirrors the finder in the estate-root conftest.py: projects whose
    outer directory has no __init__.py can be matched by Python as a
    namespace portion when the estate root is on sys.path; resolving
    the top-level name straight to the real inner package makes the
    outcome independent of sys.path order and import timing.
    """

    def __init__(self, packages):
        self._packages = packages

    def find_spec(self, fullname, path=None, target=None):
        if "." in fullname:
            return None
        package_dir = self._packages.get(fullname)
        if package_dir is None:
            return None
        init = os.path.join(package_dir, "__init__.py")
        if not os.path.isfile(init):
            return None
        return importlib.util.spec_from_file_location(
            fullname, init, submodule_search_locations=[package_dir]
        )


def _activate_absorbed_finder(estate_root):
    if any(type(f).__name__ == "AbsorbedFinder" for f in sys.meta_path):
        return
    candidate = os.path.join(estate_root, "_mem20_absorbed_finder.py")
    if not os.path.isfile(candidate):
        return
    spec = importlib.util.spec_from_file_location(
        "_mem20_absorbed_finder", candidate
    )
    if spec and spec.loader:
        mod = importlib.util.module_from_spec(spec)
        sys.modules.setdefault("_mem20_absorbed_finder", mod)
        spec.loader.exec_module(mod)


def install(estate_root=None):
    global _INSTALLED
    if estate_root is None:
        estate_root = os.path.dirname(os.path.abspath(__file__))
    estate_root = os.path.abspath(estate_root)

    _sanitize_no_proxy()

    packages = {}
    for project in _project_roots(estate_root):
        found = _importable(project)
        if not found:
            continue
        mod, parent = found
        if parent not in sys.path:
            sys.path.append(parent)
        if not os.path.isfile(os.path.join(project, "__init__.py")):
            packages[mod] = os.path.join(parent, mod)

    if packages and not any(
        isinstance(f, _EstatePackageFinder) for f in sys.meta_path
    ):
        sys.meta_path.insert(0, _EstatePackageFinder(packages))

    # Evict namespace portions cached before the finders were installed;
    # the next import then resolves through a finder to the real package.
    for name, module in list(sys.modules.items()):
        if name.startswith("mem20") and \
                getattr(module, "__file__", None) is None and \
                getattr(module, "__path__", None) is not None:
            del sys.modules[name]

    # Estate root LAST: root-level modules (mem20path, memory_engine,
    # llm, ...) import from inside test modules, while project parents
    # earlier on sys.path and the finders above keep outer project
    # directories from winning as namespace packages.
    if estate_root not in sys.path:
        sys.path.append(estate_root)

    _activate_absorbed_finder(estate_root)
    _INSTALLED = True
