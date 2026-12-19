"""Package conftest: make ``import mem20ops`` resolve to the real package.

The repository root holds the outer project directory ``mem20ops/`` (no
``__init__.py``). When pytest puts that root on ``sys.path``, Python matches
the outer directory as a namespace package and the real package at
``mem20ops/src/mem20ops/`` is never found, so collection fails with a missing-module error
for a module that exists. The root conftest repairs this for
whole-repository runs, but it does not load when this package is the pytest
rootdir (it declares its own ``testpaths`` in ``pyproject.toml``). Apply the
same correction here, idempotently: lead with the ``src/`` directory and drop the
repository root so it cannot contribute a namespace portion.
"""

import os
import sys

_PROJECT_ROOT = os.path.dirname(os.path.abspath(__file__))
_ESTATE_ROOT = os.path.dirname(_PROJECT_ROOT)
_LEAD = os.path.join(_PROJECT_ROOT, "src")

sys.path[:] = [p for p in sys.path if p not in ("", ".", _ESTATE_ROOT)]

if _LEAD not in sys.path:
    sys.path.insert(0, _LEAD)

_mod = sys.modules.get("mem20ops")
if (
    _mod is not None
    and getattr(_mod, "__file__", None) is None
    and getattr(_mod, "__path__", None) is not None
):
    del sys.modules["mem20ops"]


# --- fleet console-script provisioning -----------------------------------
# fleet/clicheck audit the console scripts installed beside the running
# interpreter. CI's console-scripts job pip-installs mem20ops+mem20corez
# so fs-ops/mem20corez really exist there; a bare checkout venv may not
# have them, and the tests then fail on the environment, not the code.
# When (and only when) they are absent, provision wrappers in a tmp bin
# that exec the real CLIs from this checkout, and point both modules at
# it. The dispatch/probe tests still run the real child processes.
import pytest  # noqa: E402


@pytest.fixture(scope="session", autouse=True)
def _fleet_console_scripts(tmp_path_factory):
    from mem20ops import clicheck, fleet

    real = clicheck.installed_binaries()
    if "fs-ops" in real and "mem20corez" in real:
        yield
        return
    bin_dir = tmp_path_factory.mktemp("fleet-bin")
    wrappers = {
        "fs-ops": (os.path.join(_PROJECT_ROOT, "src"), "mem20ops.cli"),
        "mem20corez": (os.path.join(_ESTATE_ROOT, "mem20corez"),
                       "mem20corez.cli"),
    }
    for name, (path, module) in wrappers.items():
        script = bin_dir / name
        script.write_text(
            f"#!{sys.executable}\n"
            f"import sys; sys.path.insert(0, {path!r})\n"
            f"from {module} import main\n"
            "sys.exit(main())\n")
        script.chmod(0o755)
    with pytest.MonkeyPatch.context() as mp:
        mp.setattr(fleet, "VENV_BIN", str(bin_dir))
        mp.setattr(clicheck, "VENV_BIN", str(bin_dir))
        yield
