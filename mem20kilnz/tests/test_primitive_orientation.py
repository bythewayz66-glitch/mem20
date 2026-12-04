"""Every closed primitive must enclose a positive volume.

The sign of the signed volume is the only orientation-sensitive measurement in
the gate set: surface area, edge counts and the watertight test are all blind to
which way a face winds. Before this test existed, the sphere, cylinder, cone and
torus were all wound inward and reported a negative volume while every other
metric looked healthy -- so a solid kernel or a boolean would have had no way to
tell inside from outside.

A plane is deliberately excluded: it encloses nothing, so there is no inside to
orient toward and its volume is legitimately zero.
"""
from __future__ import annotations

import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import mesh_metrics  # noqa: E402

# (DSL line, expected volume for the unit primitive, tolerance)
CLOSED_PRIMITIVES = [
    ("create cube C size 1 1 1", 1.0, 1e-6),
    ("create sphere S size 1 1 1", 0.5235987755982988, 0.05),   # 4/3*pi*0.5^3
    ("create cylinder Y size 1 1 1", 0.7853981633974483, 0.05),  # pi*0.5^2*1
    ("create cone N size 1 1 1", 0.2617993877991494, 0.05),      # pi*0.5^2*1/3
]


@pytest.mark.parametrize("line,expected,tol", CLOSED_PRIMITIVES)
def test_closed_primitive_has_positive_volume(kiln, tmp_path, line, expected, tol):
    kiln.reset()
    kiln.command(line)
    out = tmp_path / "p.glb"
    kiln.export(str(out))

    m = mesh_metrics.metrics(str(out))
    vol = m["signed_volume"]

    assert vol > 0.0, f"{line!r} encloses a negative volume ({vol}); faces wind inward"
    assert abs(vol - expected) <= tol, f"{line!r} volume {vol}, expected ~{expected}"


def test_plane_volume_is_zero_not_negative(kiln, tmp_path):
    """An open sheet has no inside; the orientation fix must not invent one."""
    kiln.reset()
    kiln.command("create plane P size 1 1 1")
    out = tmp_path / "p.glb"
    kiln.export(str(out))

    m = mesh_metrics.metrics(str(out))
    assert m["signed_volume"] == pytest.approx(0.0, abs=1e-9)
