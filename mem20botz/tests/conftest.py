"""Provision the real runtimes the bots shell out to.

Dreamer runs ``mem20-dream`` and OrcaBot runs ``mem20orcaz`` -- console
scripts that exist only once mem20dreamz/mem20orcaz are pip-installed.
On a bare checkout they are absent and the against-the-real-runtime
tests fail on the environment, not the bots. When (and only when) a
script is not already on PATH, provision a wrapper in a tmp bin that
execs the real CLI from this checkout and prepend it to PATH. The tests
still answer from the real runtimes, never a mock.
"""

import os
import shutil
import sys
from pathlib import Path

import pytest

ESTATE = Path(__file__).resolve().parents[2]

SCRIPTS = {
    "mem20-dream": (ESTATE / "mem20dreamz", "mem20dreamz.__main__"),
    "mem20orcaz": (ESTATE / "mem20orcaz", "mem20orcaz.cli"),
}


@pytest.fixture(scope="session", autouse=True)
def _real_runtimes(tmp_path_factory):
    missing = {n: v for n, v in SCRIPTS.items() if not shutil.which(n)}
    if not missing:
        yield
        return
    bin_dir = tmp_path_factory.mktemp("botz-bin")
    for name, (path, module) in missing.items():
        script = bin_dir / name
        script.write_text(
            f"#!{sys.executable}\n"
            f"import sys; sys.path.insert(0, {str(path)!r})\n"
            f"from {module} import main\n"
            "sys.exit(main())\n")
        script.chmod(0o755)
    with pytest.MonkeyPatch.context() as mp:
        mp.setenv("PATH", str(bin_dir) + os.pathsep + os.environ.get("PATH", ""))
        yield
