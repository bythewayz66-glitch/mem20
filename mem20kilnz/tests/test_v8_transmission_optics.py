"""v8 slice 3 — transmission optics (multi-interface solver).

Deepens the v5 slice 6 transmission surface: probe_ray stopped at one
part's entry/exit with TIR trapped at fraction 0. The optics solver
traces one declared ray through ALL scene transmissive interfaces
with a medium stack (nested/overlapping bodies), Snell refraction at
real triangle interfaces, exact unpolarized Fresnel per interface,
Beer-Lambert over the measured segment path in each medium, TIR
reflecting and continuing, opaque hits terminating named, escape to
background named. optics_deviation_report sweeps incidence angles
with an analytic parallel-slab comparison where it applies;
optics_focus_report sends a deterministic parallel grid bundle
through a target and fits the exit rays' least-squares focal point.

Measured: interface points/incidence, segment paths, deviation,
lateral shift, focal spread. Stated: material ior/transmission/
attenuation, background air ior 1. Geometric optics only — no
dispersion, no polarization beyond unpolarized Fresnel, no roughness
scatter; faceted triangles (sphere deviation carries facet error,
tolerance stated in the test); closed meshes for the medium stack,
open sheet = single thin interface.

Acceptance: glass slab at 45 deg deviation ~0 with lateral shift
matching analytic; sphere deviation matching 2*(i-r) Snell analytic
within facet tolerance; TIR named and continuing out another face;
absorption monotonic in thickness and attenuation_distance with
colour-channel ordering; nested glass-in-water medium stack;
deterministic replay; refusals by name.
"""

from __future__ import annotations

import math

import pytest

from mem20kilnz.errors import OpFailed

OPTICS_OPS = ("optics_trace_report", "optics_deviation_report",
              "optics_focus_report")


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _glass(kiln, name, size, translation=(0, 0, 0), ior=1.5, **extra):
    kiln.op({"op": "create", "primitive": "box", "name": name,
             "size": list(size), "translation": list(translation)})
    kiln.op({"op": "transmission_set", "target": name,
             "transmission": 1.0, "ior": ior, **extra})


def test_op_surface(kiln):
    assert kiln.ping()["ops"] == 1558
    names = kiln.op_names()
    for name in OPTICS_OPS:
        assert name in names


def test_glass_slab_deviation_and_shift(kiln):
    kiln.reset()
    _glass(kiln, "Slab", [4, 4, 0.5])
    d = op(kiln, {"op": "optics_deviation_report", "target": "Slab",
                  "angles": [0, 30, 45, 60]})
    rows = {r["incidence_deg"]: r for r in d["by_angle"]}
    for deg, row in rows.items():
        assert row["terminated"] == "escaped_to_background"
        assert row["interface_count"] == 2
        assert row["tir"] is False
        assert row["analytic_model"] == "parallel_face_slab"
        # Parallel slab: exit ray parallel to incident.
        assert row["deviation_deg"] < 0.5
        assert row["measured_incidence_deg"] == pytest.approx(deg, abs=0.1)
    # Analytic shift at 45 deg: t*sin(i-r)/cos(r), t=0.5, ior 1.5.
    i = math.radians(45)
    r = math.asin(math.sin(i) / 1.5)
    analytic = 0.5 * math.sin(i - r) / math.cos(r)
    assert rows[45]["lateral_shift"] == pytest.approx(analytic, abs=0.01)
    assert rows[45]["analytic_lateral_shift"] == pytest.approx(
        analytic, abs=0.01)
    assert d["max_abs_deviation_error_deg"] < 0.5
    assert d["max_abs_lateral_shift_error"] < 0.01
    assert rows[0]["lateral_shift"] == pytest.approx(0.0, abs=1e-6)
    # Transmitted fraction: two Fresnel interfaces at 45 deg.
    assert 0.85 < rows[45]["transmitted_fraction"] < 0.95


def test_trace_report_segments_and_interfaces(kiln):
    kiln.reset()
    _glass(kiln, "Slab", [4, 4, 0.5])
    s = math.sin(math.radians(45))
    d = op(kiln, {"op": "optics_trace_report", "target": "Slab",
                  "origin": [-2, 0, 2], "direction": [s, 0, -s]})
    assert d["terminated"] == "escaped_to_background"
    assert [f["event"] for f in d["interfaces"]] == ["refract", "refract"]
    assert d["interfaces"][0]["ior_from"] == pytest.approx(1.0)
    assert d["interfaces"][0]["ior_to"] == pytest.approx(1.5)
    assert d["interfaces"][1]["ior_from"] == pytest.approx(1.5)
    assert d["interfaces"][1]["ior_to"] == pytest.approx(1.0)
    assert [seg["medium"] for seg in d["segments"]] == [
        "air", "Slab", "air"]
    # Inside path = 0.5 / cos(r), r = asin(sin45/1.5).
    r = math.asin(s / 1.5)
    assert d["segments"][1]["path_length"] == pytest.approx(
        0.5 / math.cos(r), abs=0.01)
    assert d["deviation_deg"] < 0.5
    assert d["exit_direction"][0] == pytest.approx(s, abs=0.01)
    assert "geometric optics" in d["model"]


def test_sphere_deviation_matches_snell(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball",
             "size": [2, 2, 2], "segments": 128,
             "translation": [0, 0, 0]})
    kiln.op({"op": "transmission_set", "target": "Ball",
             "transmission": 1.0, "ior": 1.5})
    # Impact parameter 0.5 on radius 1: i = 30 deg,
    # deviation = 2*(i - r), r = asin(sin(i)/1.5). Faceted sphere:
    # loose 1.5 deg tolerance, stated.
    d = op(kiln, {"op": "optics_trace_report", "target": "Ball",
                  "origin": [0.5, 0, 5], "direction": [0, 0, -1]})
    i = math.asin(0.5)
    r = math.asin(math.sin(i) / 1.5)
    analytic = math.degrees(2 * (i - r))
    assert d["terminated"] == "escaped_to_background"
    assert d["interface_count"] == 2
    assert d["interfaces"][0]["incidence_deg"] == pytest.approx(
        30.0, abs=1.5)
    assert d["deviation_deg"] == pytest.approx(analytic, abs=1.5)


def test_tir_reflects_and_continues(kiln):
    kiln.reset()
    # Narrow slab: enter front at 60 deg near the right edge, inside
    # angle 35.3 deg from -z hits the side face at 54.7 deg > critical
    # 41.8 deg: TIR, then exits the back face.
    _glass(kiln, "Prism", [1.0, 2, 0.4])
    d60 = [math.sin(math.radians(60)), 0, -math.cos(math.radians(60))]
    # Entry point (0.4, 0, 0.2); back the origin off along -dir.
    origin = [0.4 - 2 * d60[0], 0, 0.2 - 2 * d60[2]]
    d = op(kiln, {"op": "optics_trace_report", "target": "Prism",
                  "origin": origin, "direction": d60})
    events = [f["event"] for f in d["interfaces"]]
    assert events == ["refract", "tir_reflect", "refract"]
    assert d["tir_events"] == 1
    assert d["interfaces"][1]["fresnel_reflectance"] == pytest.approx(1.0)
    assert d["interfaces"][1]["incidence_deg"] > 41.8
    assert d["terminated"] == "escaped_to_background"
    assert d["transmitted_fraction"] > 0.5
    # Bounded: one bounce allowed stops the same ray by name.
    capped = op(kiln, {"op": "optics_trace_report", "target": "Prism",
                       "origin": origin, "direction": d60,
                       "max_bounces": 1})
    assert capped["terminated"] == "max_bounces"
    assert capped["transmitted_fraction"] == 0.0


def test_absorption_monotonic_and_colour_order(kiln):
    def fraction(thickness, att_dist):
        kiln.reset()
        _glass(kiln, "Slab", [4, 4, thickness],
               attenuation_color=[0.2, 0.5, 0.9],
               attenuation_distance=att_dist)
        return op(kiln, {"op": "optics_trace_report", "target": "Slab",
                         "origin": [0, 0, 5], "direction": [0, 0, -1]})
    thin = fraction(0.25, 1.0)
    thick = fraction(1.0, 1.0)
    denser = fraction(0.25, 0.25)
    assert thin["transmitted_fraction"] > thick["transmitted_fraction"]
    assert thin["transmitted_fraction"] > denser["transmitted_fraction"]
    colour = thick["transmitted_colour"]
    # Attenuation colour [0.2, 0.5, 0.9]: red absorbed most.
    assert colour[0] < colour[1] < colour[2]


def test_nested_bodies_medium_stack(kiln):
    kiln.reset()
    _glass(kiln, "Water", [2, 2, 2], ior=1.33)
    _glass(kiln, "GlassCore", [1, 1, 1], ior=1.5)
    d = op(kiln, {"op": "optics_trace_report",
                  "origin": [0, 0, 5], "direction": [0, 0, -1]})
    assert d["terminated"] == "escaped_to_background"
    assert [f["node"] for f in d["interfaces"]] == [
        "Water", "GlassCore", "GlassCore", "Water"]
    assert [f["ior_to"] for f in d["interfaces"]] == pytest.approx(
        [1.33, 1.5, 1.33, 1.0])
    assert [seg["medium"] for seg in d["segments"]] == [
        "air", "Water", "GlassCore", "Water", "air"]
    assert [seg["path_length"] for seg in d["segments"][1:4]] == \
        pytest.approx([0.5, 1.0, 0.5], abs=0.01)


def test_opaque_stop_named(kiln):
    kiln.reset()
    _glass(kiln, "Slab", [4, 4, 0.5])
    kiln.op({"op": "create", "primitive": "box", "name": "Wall",
             "size": [4, 4, 0.5], "translation": [0, 0, -2]})
    d = op(kiln, {"op": "optics_trace_report",
                  "origin": [0, 0, 5], "direction": [0, 0, -1]})
    assert d["terminated"] == "opaque_stop"
    assert d["stopped_by"] == "Wall"
    assert d["interfaces"][-1]["event"] == "opaque_stop"
    assert d["transmitted_fraction"] == 0.0
    assert d["throughput_fraction"] > 0.8


def test_focus_sphere_concentrates_slab_does_not(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball",
             "size": [2, 2, 2], "segments": 96,
             "translation": [0, 0, 0]})
    kiln.op({"op": "transmission_set", "target": "Ball",
             "transmission": 1.0, "ior": 1.5})
    d = op(kiln, {"op": "optics_focus_report", "target": "Ball",
                  "direction": [0, 0, -1], "count": 9,
                  "aperture_fraction": 0.4})
    assert d["rays_total"] == 81
    assert d["escaped"] > 40
    assert d["focal_status"] == "least_squares"
    # Ball lens n=1.5 R=1: paraxial focal length 1.5 from centre
    # along -z; spherical aberration pulls the fit closer, so a
    # stated loose band.
    assert 0.8 < d["focal_distance_from_centre"] < 1.8
    assert d["focal_spread_rms"] < d["entry_spread_rms"]
    assert d["concentration_ratio"] > 2.0

    kiln.reset()
    _glass(kiln, "Slab", [4, 4, 0.5])
    flat = op(kiln, {"op": "optics_focus_report", "target": "Slab",
                     "direction": [0, 0, -1], "count": 5})
    assert flat["escaped"] == 25
    # Parallel in, parallel out: no focal point is invented.
    assert flat["focal_status"] == "parallel_exit_rays"
    assert flat["focal_point"] is None


def test_deterministic_replay(kiln):
    kiln.reset()
    _glass(kiln, "Water", [2, 2, 2], ior=1.33)
    _glass(kiln, "GlassCore", [1, 1, 1], ior=1.5)
    payload = {"op": "optics_trace_report", "origin": [0.3, 0.1, 5],
               "direction": [0.1, 0, -1]}
    first = op(kiln, payload)
    second = op(kiln, payload)
    assert first == second
    sweep = {"op": "optics_deviation_report", "target": "Water",
             "angles": [10, 45]}
    assert op(kiln, sweep) == op(kiln, sweep)


def test_refusals_by_name(kiln):
    kiln.reset()
    _glass(kiln, "Slab", [4, 4, 0.5])
    with pytest.raises(OpFailed, match="no target node"):
        kiln.op({"op": "optics_trace_report", "target": "Nope"})
    with pytest.raises(OpFailed, match="direction must be non-zero"):
        kiln.op({"op": "optics_trace_report", "target": "Slab",
                 "direction": [0, 0, 0]})
    with pytest.raises(OpFailed, match="max_bounces must be"):
        kiln.op({"op": "optics_trace_report", "target": "Slab",
                 "max_bounces": 0})
    with pytest.raises(OpFailed, match="max_bounces must be"):
        kiln.op({"op": "optics_trace_report", "target": "Slab",
                 "max_bounces": 65})
    with pytest.raises(OpFailed, match="pass origin"):
        kiln.op({"op": "optics_trace_report"})
    with pytest.raises(OpFailed, match="angles must be"):
        kiln.op({"op": "optics_deviation_report", "target": "Slab",
                 "angles": [95]})
    with pytest.raises(OpFailed, match="angles must be"):
        kiln.op({"op": "optics_deviation_report", "target": "Slab",
                 "angles": []})
    with pytest.raises(OpFailed, match="angles must be"):
        kiln.op({"op": "optics_deviation_report", "target": "Slab",
                 "angles": [-5]})
    with pytest.raises(OpFailed, match="distance must be"):
        kiln.op({"op": "optics_deviation_report", "target": "Slab",
                 "distance": 0})
    with pytest.raises(OpFailed, match="count must be"):
        kiln.op({"op": "optics_focus_report", "target": "Slab",
                 "count": 1})
    with pytest.raises(OpFailed, match="count must be"):
        kiln.op({"op": "optics_focus_report", "target": "Slab",
                 "count": 100})
    with pytest.raises(OpFailed, match="aperture_fraction must be"):
        kiln.op({"op": "optics_focus_report", "target": "Slab",
                 "aperture_fraction": 2})
    with pytest.raises(OpFailed, match="no target node"):
        kiln.op({"op": "optics_focus_report", "target": "Nope"})
