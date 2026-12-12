"""Wheel-tag shim (v4.5 slice 7).

All project metadata lives in pyproject.toml. This shim exists for one
reason: the wheel bundles a native `kiln` binary, so it is a platform
wheel, but the Python code is pure and version-independent within
requires-python. The honest tag is therefore `py3-none-<platform>`, with
the platform taken from KILNZ_WHEEL_PLAT (set by tools/build_wheel.py from
the build machine's glibc, or by CI to the runner's manylinux floor).

Without KILNZ_WHEEL_PLAT this is a plain setuptools build and the tag is
whatever setuptools computes — fine for a local source install, not a
publishable wheel. tools/build_wheel.py is the release path.
"""
from __future__ import annotations

import os

from setuptools import setup

_plat = os.environ.get("KILNZ_WHEEL_PLAT", "").strip()

if _plat:
    try:
        from setuptools.command.bdist_wheel import bdist_wheel as _bdist_wheel
    except ImportError:  # setuptools < 70: bdist_wheel lives in wheel
        from wheel.bdist_wheel import bdist_wheel as _bdist_wheel

    class _PlatformWheel(_bdist_wheel):
        def get_tag(self):  # noqa: D102 - setuptools hook
            return ("py3", "none", _plat)

    setup(cmdclass={"bdist_wheel": _PlatformWheel})
else:
    setup()
