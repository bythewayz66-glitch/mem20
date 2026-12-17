"""Package conftest: the Wave 0 test-wiring fix, in one place.

Three defects the ccorpz audit found in every member suite, fixed here once:

1. Outer/inner shadowing: the estate root holds the outer project directory
   ``mem20ccorpz/`` (a shim package). When pytest runs with the estate root
   on sys.path, Python matches that outer directory as a namespace package
   and it shadows the real installed package. Drop the estate root (and the
   bare "" / "." entries), lead with this project root, then put the estate
   root back FIRST at the end: the hosts this package imports resolve their
   outer real/shim packages through it, while a project root first would
   resolve their hollow inner packages instead.
2. Absorbed members unimportable under plain pytest: the estate
   ``_mem20_absorbed_finder`` is only installed when a host imports it.
   Activate it here, by file location, so ``import
   mem20dynamicnarrativeenginez.domain`` works in every test in this package.
3. Missing src parents: sibling projects in src/ layout (toolchest,
   mem20sitemapz) and shared packages (mem20core) are not on sys.path when
   this package is the pytest rootdir. Mirror the estate-root conftest's
   sibling scan so ``from mem20sitemapz.policy import ...`` resolves the
   same way it does from the repo root.
"""

import importlib.util
import os
import sys

_PROJECT_ROOT = os.path.dirname(os.path.abspath(__file__))
_ESTATE_ROOT = os.path.dirname(_PROJECT_ROOT)


def _activate_absorbed_finder():
    """Install the estate absorbed-package finder (idempotent)."""
    if any(type(f).__name__ == "AbsorbedFinder" for f in sys.meta_path):
        return
    try:
        import _mem20_absorbed_finder  # noqa: F401
        return
    except Exception:
        pass
    for parent in (_ESTATE_ROOT, _PROJECT_ROOT):
        candidate = os.path.join(parent, "_mem20_absorbed_finder.py")
        if os.path.isfile(candidate):
            spec = importlib.util.spec_from_file_location(
                "_mem20_absorbed_finder", candidate
            )
            if spec and spec.loader:
                mod = importlib.util.module_from_spec(spec)
                sys.modules["_mem20_absorbed_finder"] = mod
                spec.loader.exec_module(mod)
            return


def _fix_paths():
    sys.path[:] = [p for p in sys.path if p not in ("", ".", _ESTATE_ROOT)]

    if _PROJECT_ROOT not in sys.path:
        sys.path.insert(0, _PROJECT_ROOT)

    # Purge cached namespace-package entries: a hollow inner package that
    # resolved before this file ran (no __file__, only __path__) must not
    # survive as a cache hit.
    for _name, _module in list(sys.modules.items()):
        if _name.startswith("mem20"):
            _file = getattr(_module, "__file__", None)
            if _file is None and getattr(_module, "__path__", None) is not None:
                del sys.modules[_name]

    _mod = sys.modules.get("mem20ccorpz")
    if (_mod is not None and getattr(_mod, "__file__", None) is None
            and getattr(_mod, "__path__", None) is not None):
        del sys.modules["mem20ccorpz"]

    # Sibling projects this package imports (estate_context probes
    # mem20sitemapz and others) live at the estate root, several in src/
    # layout. The estate-root conftest puts each project's package parent on
    # sys.path, but it only loads when the estate root is the pytest rootdir.
    # Standalone runs use this package as rootdir, so mirror that step here.
    _SKIP = {".git", ".venv", "venv", "node_modules", "__pycache__",
             "site-packages", "secrets", "backups", "data", "store", "build",
             "dist", "docs"}

    for _name in sorted(os.listdir(_ESTATE_ROOT)):
        if _name in _SKIP or _name.startswith("."):
            continue
        _project = os.path.join(_ESTATE_ROOT, _name)
        if not os.path.isdir(_project):
            continue
        _mod_name = _name.replace("-", "_")
        for _candidate in (os.path.join(_project, "src", _mod_name),
                           os.path.join(_project, _mod_name)):
            if os.path.isfile(os.path.join(_candidate, "__init__.py")):
                _parent = os.path.dirname(_candidate)
                if _parent not in sys.path:
                    sys.path.append(_parent)
                break

    for _extra in (os.path.join(_ESTATE_ROOT, "toolchest", "src"),
                   os.path.join(_ESTATE_ROOT, "mem20core")):
        if os.path.isdir(_extra) and _extra not in sys.path:
            sys.path.append(_extra)

    # The estate root goes FIRST, last. The hosts this package imports
    # (mem20labz, mem20pipez, mem20enginez, mem20muse.dreamz) all have hollow
    # inner packages that shadow the real outer package whenever a project
    # root precedes the estate root on sys.path: `import mem20labz` then
    # resolves to an inner package with no domain.py. With the estate root
    # first, the outer real/shim package wins and the inner submodules
    # resolve through it. This is the shadowing defect the audit found,
    # fixed here instead of worked around per import. A peer host's own
    # bootstrap can re-poison sys.path after this runs and leave a hollow
    # inner copy cached in sys.modules, so also purge any such cached
    # shadow (see mem20ccorpz.ecosystem._purge_inner_shadows) or the next
    # import in this process keeps resolving to the hollow copy.
    if _ESTATE_ROOT in sys.path:
        sys.path.remove(_ESTATE_ROOT)
    sys.path.insert(0, _ESTATE_ROOT)
    for _name, _module in list(sys.modules.items()):
        if "." in _name or not _name.startswith("mem20"):
            continue
        _file = getattr(_module, "__file__", None)
        if not _file:
            continue
        _inner = os.path.join(_ESTATE_ROOT, _name, _name, "__init__.py")
        _outer = os.path.join(_ESTATE_ROOT, _name, "__init__.py")
        if (os.path.isfile(_outer)
                and os.path.abspath(_file) == os.path.abspath(_inner)):
            del sys.modules[_name]


_fix_paths()
_activate_absorbed_finder()
