"""v8 slice 4 — loft repair + tube-sweep (issues #579/#580).

#579: lofting nurbs_circle profiles along X/Y failed, only Z worked.
Root cause: nurbs_circle_curve rotated centre+offset, so the centre
itself moved (declared x=pos landed at z=-pos, profiles coplanar).
Fixed by rotating the offset then adding the centre; nurbs_circle
now reports measured_center/center_error and loft reports measured
profile_centers/max_off_axis_offset/max_twist_deg/
max_profile_deviation (#580: an offset middle profile bends the
loft — volume is unchanged by Cavalieri, so the bbox/deviation are
the proof, and they are now reported instead of silent).

New ops: loft_audit_report (measured deviation through declared
profiles, correspondence twist, orientation, tessellation
self-intersection, defects named), loft_repair_pass (geometry-
preserving cyclic shift/reversal correspondence repair with
before/after numbers), tube_sweep_solve (capped constant/tapered
tube along a curve, parallel-transport frames, measured radius/
frame twist, volume/area vs analytic).

Measured: deviation/twist/radius on samples of the exact NURBS
evaluation; self-intersection on the tessellation (coplanar
overlaps not counted); tube volume/area from the built mesh.
Stated: analytic tube formulas (exact constant-radius Weyl,
straight-frustum approximation for tapered curved paths).
"""

from __future__ import annotations

import math

import pytest

from mem20kilnz.errors import OpFailed

LOFT_OPS = ("loft_audit_report", "loft_repair_pass", "tube_sweep_solve")
CIRCLE_KNOTS = [0, 0, 0, 0.25, 0.25, 0.5, 0.5, 0.75, 0.75, 1, 1, 1]
W = math.sqrt(2.0) / 2.0
CIRCLE_WEIGHTS = [1, W, 1, W, 1, W, 1, W, 1]


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _circles(kiln, axis, centers, radius=0.5, prefix="P"):
    names = []
    for i, center in enumerate(centers):
        name = f"{prefix}{i}"
        names.append(name)
        d = op(kiln, {"op": "nurbs_circle", "name": name, "radius": radius,
                      "center": list(center), "axis": axis})
        assert d["center_error"] < 1e-6
        assert d["measured_center"] == pytest.approx(list(center), abs=1e-6)
    return names


def _circle_points(radius, z, shift=0, reversed_=False):
    r = radius
    pts = [(r, 0), (r, r), (0, r), (-r, r), (-r, 0), (-r, -r),
           (0, -r), (r, -r)]
    if reversed_:
        pts = [pts[0]] + list(reversed(pts[1:]))
    pts = pts[shift:] + pts[:shift]
    pts = pts + [pts[0]]
    return [[x, y, z] for x, y in pts]


def _planted(kiln, name, z, shift=0, reversed_=False, radius=0.5):
    op(kiln, {"op": "nurbs_curve", "name": name, "degree": 2,
              "points": _circle_points(radius, z, shift, reversed_),
              "knots": CIRCLE_KNOTS, "weights": CIRCLE_WEIGHTS})


def test_op_surface(kiln):
    assert kiln.ping()["ops"] == 1590
    names = kiln.op_names()
    for name in LOFT_OPS:
        assert name in names


def test_loft_all_axes_equal_volume_579(kiln):
    volumes = {}
    for axis, centers in (
            ("x", [(-1, 0, 0), (0, 0, 0), (1, 0, 0)]),
            ("y", [(0, -1, 0), (0, 0, 0), (0, 1, 0)]),
            ("z", [(0, 0, -1), (0, 0, 0), (0, 0, 1)])):
        kiln.reset()
        profs = _circles(kiln, axis, centers)
        d = op(kiln, {"op": "loft", "name": f"Loft{axis}",
                      "profiles": profs, "nu": 18})
        volumes[axis] = d["volume"]
        assert d["max_profile_deviation"] < 1e-5
        assert d["max_off_axis_offset"] < 1e-6
        for got, want in zip(d["profile_centers"], centers):
            assert got == pytest.approx(list(want), abs=1e-6)
    # Issue #579 acceptance: identical solid on all three axes.
    assert volumes["x"] == pytest.approx(volumes["z"], rel=1e-6)
    assert volumes["y"] == pytest.approx(volumes["z"], rel=1e-6)
    assert volumes["z"] == pytest.approx(1.538921, abs=1e-4)


def test_loft_offset_profile_measured_580(kiln):
    kiln.reset()
    straight = _circles(kiln, "z", [(0, 0, -1), (0, 0, 0), (0, 0, 1)],
                        prefix="S")
    bent = _circles(kiln, "z", [(0, 0, -1), (0.3, 0, 0), (0, 0, 1)],
                    prefix="B")
    d_straight = op(kiln, {"op": "loft", "name": "Straight",
                           "profiles": straight, "nu": 18})
    d_bent = op(kiln, {"op": "loft", "name": "Bent",
                       "profiles": bent, "nu": 18})
    # The offset is honoured and reported: centre path + off-axis.
    assert d_bent["profile_centers"][1] == pytest.approx([0.3, 0, 0],
                                                          abs=1e-6)
    assert d_bent["max_off_axis_offset"] == pytest.approx(0.3, abs=1e-6)
    assert d_straight["max_off_axis_offset"] < 1e-6
    assert d_bent["max_profile_deviation"] < 1e-5
    # Audit proves the surface passes through the offset profile and
    # the bbox actually moves (volume alone cannot show it).
    a_straight = op(kiln, {"op": "loft_audit_report", "profiles": straight})
    a_bent = op(kiln, {"op": "loft_audit_report", "profiles": bent})
    assert a_bent["verdict"] == "pass"
    assert a_bent["max_profile_deviation"] < 1e-5
    assert a_bent["profiles"][1]["off_axis_offset"] == pytest.approx(
        0.3, abs=1e-6)
    assert a_bent["bbox_max"][0] > a_straight["bbox_max"][0] + 0.2
    assert a_bent["bbox_max"][0] == pytest.approx(0.8, abs=0.02)


def test_loft_audit_twisted_and_reversed_named(kiln):
    kiln.reset()
    _circles(kiln, "z", [(0, 0, 0)], prefix="A")
    _planted(kiln, "Twisted", 1.0, shift=2)  # start point +90 deg
    d = op(kiln, {"op": "loft_audit_report", "profiles": ["A0", "Twisted"]})
    assert d["verdict"] == "fail"
    assert d["max_abs_twist_deg"] == pytest.approx(90.0, abs=0.5)
    assert any("twisted_correspondence" in x for x in d["defects"])
    assert d["pairs"][0]["best_cyclic_shift_rms"] < \
        0.2 * d["pairs"][0]["correspondence_rms"]

    kiln.reset()
    _circles(kiln, "z", [(0, 0, 0)], prefix="A")
    _planted(kiln, "Reversed", 1.0, reversed_=True)
    d = op(kiln, {"op": "loft_audit_report", "profiles": ["A0", "Reversed"]})
    assert d["verdict"] == "fail"
    assert any("reversed_orientation" in x for x in d["defects"])
    assert d["nonmanifold_edges"] > 0  # pinched, not crossing


def test_loft_repair_twisted(kiln):
    kiln.reset()
    _circles(kiln, "z", [(0, 0, 0)], prefix="A")
    _planted(kiln, "Twisted", 1.0, shift=2)
    d = op(kiln, {"op": "loft_repair_pass", "name": "Fixed",
                  "profiles": ["A0", "Twisted"]})
    assert d["before"]["max_abs_twist_deg"] == pytest.approx(90.0, abs=0.5)
    assert d["after"]["max_abs_twist_deg"] < 0.5
    assert d["after"]["defects"] == []
    action = d["actions"][1]
    assert action["action"] == "correspondence_repaired"
    assert action["shift"] == 6  # +2 planted, +6 repair = full turn
    assert action["geometry_deviation"] < 1e-4
    assert action["control_rms_after"] < action["control_rms_before"]
    # Straight cylinder r=0.5 h=1: pi r^2 h, tessellated slightly under.
    assert d["volume"] == pytest.approx(math.pi * 0.25, rel=0.01)
    assert d["solid"] == "Fixed"


def test_loft_repair_reversed(kiln):
    kiln.reset()
    _circles(kiln, "z", [(0, 0, 0)], prefix="A")
    _planted(kiln, "Reversed", 1.0, reversed_=True)
    d = op(kiln, {"op": "loft_repair_pass", "name": "Fixed",
                  "profiles": ["A0", "Reversed"]})
    assert d["before"]["nonmanifold_edges"] > 0
    assert d["after"]["nonmanifold_edges"] == 0
    assert d["after"]["self_intersection_pairs"] == 0
    assert d["actions"][1]["reversed"] is True
    assert d["volume"] == pytest.approx(math.pi * 0.25, rel=0.01)


def test_tube_sweep_straight_vs_analytic(kiln):
    kiln.reset()
    op(kiln, {"op": "nurbs_curve", "name": "Path", "degree": 1,
              "points": [[0, 0, 0], [0, 0, 2]]})
    d = op(kiln, {"op": "tube_sweep_solve", "name": "Tube", "curve": "Path",
                  "radius": 0.5, "sides": 64, "stations": 8})
    assert d["length"] == pytest.approx(2.0, abs=1e-9)
    assert d["analytic_volume"] == pytest.approx(math.pi * 0.25 * 2)
    assert d["volume"] == pytest.approx(d["polygon_volume_expected"],
                                         rel=1e-6)
    assert 0.99 < d["volume_ratio"] < 1.0
    assert 0.99 < d["area_ratio"] < 1.0
    assert d["radius_deviation_max"] < 1e-6
    assert abs(d["frame_twist_total_deg"]) < 1e-6
    assert d["solid_volume"] == pytest.approx(d["volume"], rel=1e-9)


def test_tube_sweep_tapered_and_curved(kiln):
    kiln.reset()
    op(kiln, {"op": "nurbs_curve", "name": "Path", "degree": 1,
              "points": [[0, 0, 0], [0, 0, 2]]})
    d = op(kiln, {"op": "tube_sweep_solve", "name": "Cone", "curve": "Path",
                  "radius": 0.5, "radius_end": 0.25, "sides": 64,
                  "stations": 16})
    analytic = math.pi * 2 * (0.25 + 0.125 + 0.0625) / 3
    assert d["analytic_volume"] == pytest.approx(analytic)
    assert 0.99 < d["volume_ratio"] < 1.0
    assert d["measured_radius_min"] == pytest.approx(0.25, abs=1e-6)
    assert d["measured_radius_max"] == pytest.approx(0.5, abs=1e-6)

    kiln.reset()
    op(kiln, {"op": "nurbs_circle", "name": "Ring", "radius": 2.0})
    d = op(kiln, {"op": "tube_sweep_solve", "name": "Torus", "curve": "Ring",
                  "radius": 0.25, "sides": 32, "stations": 128})
    assert d["closed_path"] is True
    assert d["length"] == pytest.approx(4 * math.pi, rel=1e-6)
    assert d["analytic_volume"] == pytest.approx(
        math.pi * 0.0625 * 4 * math.pi)
    assert 0.97 < d["volume_ratio"] < 1.005
    assert abs(d["closure_twist_deg"]) < 1.0
    assert d["normal_turn_total_deg"] == pytest.approx(360.0, abs=2.0)
    assert d["min_radius_of_curvature"] == pytest.approx(2.0, rel=0.01)
    assert d["radius_headroom"] == pytest.approx(1.75, abs=0.05)


def test_dsl_verbs(kiln):
    kiln.reset()
    kiln.command("nurbs_circle P0 radius 0.5 center 0 0 0 axis z")
    kiln.command("nurbs_circle P1 radius 0.5 center 0 0 1 axis z")
    r = kiln.command("loft_audit_report P0 P1")
    assert "verdict pass" in r["message"]
    r = kiln.command("loft_repair_pass Fixed P0 P1")
    assert "solid volume" in r["message"]
    kiln.command("nurbs_curve Path degree 1 points 0 0 0 0 0 2")
    r = kiln.command("tube_sweep_solve Tube Path radius 0.25 sides 16 "
                     "stations 8")
    assert "volume" in r["message"]


def test_deterministic(kiln):
    def run():
        kiln.reset()
        profs = _circles(kiln, "x", [(-1, 0, 0), (0, 0.2, 0), (1, 0, 0)])
        a = op(kiln, {"op": "loft_audit_report", "profiles": profs})
        op(kiln, {"op": "nurbs_curve", "name": "Path", "degree": 3,
                  "points": [[0, 0, 0], [1, 0, 0.5], [1, 1, 1],
                             [0, 1, 1.5], [0, 0, 2]]})
        t = op(kiln, {"op": "tube_sweep_solve", "name": "Tube",
                      "curve": "Path", "radius": 0.1, "sides": 12,
                      "stations": 32})
        return a, t
    a1, t1 = run()
    a2, t2 = run()
    assert a1 == a2
    assert t1 == t2
    assert abs(t1["frame_twist_total_deg"]) < 0.01


def test_refusals_by_name(kiln):
    kiln.reset()
    profs = _circles(kiln, "z", [(0, 0, 0), (0, 0, 1)])
    with pytest.raises(OpFailed, match="at least two"):
        kiln.op({"op": "loft_audit_report", "profiles": [profs[0]]})
    with pytest.raises(OpFailed, match="no curve 'Missing'"):
        kiln.op({"op": "loft_audit_report", "profiles": [profs[0], "Missing"]})
    with pytest.raises(OpFailed, match="samples must be"):
        kiln.op({"op": "loft_audit_report", "profiles": profs, "samples": 8})
    with pytest.raises(OpFailed, match="twist_tol_deg"):
        kiln.op({"op": "loft_audit_report", "profiles": profs,
                 "twist_tol_deg": 200})
    op(kiln, {"op": "loft_repair_pass", "name": "Fixed", "profiles": profs})
    with pytest.raises(OpFailed, match="already exists"):
        kiln.op({"op": "loft_repair_pass", "name": "Fixed",
                 "profiles": profs})
    # Degenerate axis: same centre twice.
    _circles(kiln, "z", [(0, 0, 5), (0, 0, 5)], prefix="D")
    with pytest.raises(OpFailed, match="centres coincide"):
        kiln.op({"op": "loft_repair_pass", "name": "Deg",
                 "profiles": ["D0", "D1"]})
    # Tube refusals.
    op(kiln, {"op": "nurbs_circle", "name": "Ring", "radius": 1.0})
    with pytest.raises(OpFailed, match="no curve 'Nope'"):
        kiln.op({"op": "tube_sweep_solve", "name": "T", "curve": "Nope",
                 "radius": 0.1})
    with pytest.raises(OpFailed, match="radius must be positive"):
        kiln.op({"op": "tube_sweep_solve", "name": "T", "curve": "Ring",
                 "radius": 0})
    with pytest.raises(OpFailed, match="sides must be"):
        kiln.op({"op": "tube_sweep_solve", "name": "T", "curve": "Ring",
                 "radius": 0.1, "sides": 2})
    with pytest.raises(OpFailed, match="stations must be"):
        kiln.op({"op": "tube_sweep_solve", "name": "T", "curve": "Ring",
                 "radius": 0.1, "stations": 1})
    with pytest.raises(OpFailed, match="cannot taper"):
        kiln.op({"op": "tube_sweep_solve", "name": "T", "curve": "Ring",
                 "radius": 0.1, "radius_end": 0.2})
    with pytest.raises(OpFailed, match="self-intersect"):
        kiln.op({"op": "tube_sweep_solve", "name": "T", "curve": "Ring",
                 "radius": 1.5})
    d = op(kiln, {"op": "tube_sweep_solve", "name": "Fat", "curve": "Ring",
                  "radius": 1.5, "allow_self_intersection": True,
                  "sides": 16, "stations": 32})
    assert any("self_intersection_risk" in x for x in d["defects"])
    with pytest.raises(OpFailed, match="already exists"):
        kiln.op({"op": "tube_sweep_solve", "name": "Fat", "curve": "Ring",
                 "radius": 0.1})
