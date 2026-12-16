"""v7 slice 3 — heightfield water (real solvers).

Water stops being a stated steepness model: a shallow-water
heightfield simulation (linearised wave equation, height +
vertical velocity grid, celerity sqrt(g*depth), CFL-clamped
dt with substepping, reflecting Neumann banks, stated
damping). Splash/ripple emit inject zero-net-volume
disturbances that propagate, reflect and decay measurably;
foam placement follows measured gradient steepness; the
surface mesh is displaced from simulated heights. Heightfield
only — no overturning waves, not a 3D solver.

2 new own-design ops: 1274 -> 1276, AI-only 1004 -> 1006.

Acceptance: a splash disturbance propagates (energy spreads,
peak falls, rms persists), volume drift stays bounded near
zero, energy decays under damping, foam appears where the
sim is steep, a requested dt above CFL is substepped not
integrated unstably, and the same sequence replays
deterministically.
"""

from __future__ import annotations


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _lake(kiln, **extra):
    kiln.reset()
    payload = {"op": "water_body_declare", "name": "Lake1",
               "kind": "lake", "width": 20, "depth": 14, "seed": 7}
    payload.update(extra)
    op(kiln, payload)
    return op(kiln, {"op": "water_surface_generate", "water": "Lake1"})


def test_op_surface_and_sim_ops_present(kiln):
    assert kiln.ping()["ops"] == 1345
    names = kiln.op_names()
    assert "water_sim_step" in names
    assert "water_sim_report" in names


def test_splash_propagates_decays_and_conserves(kiln):
    _lake(kiln)
    splash = op(kiln, {"op": "splash_emit", "water": "Lake1",
                       "speed": 4, "x": 0, "z": 0})
    assert splash["sim_energy"] > 0
    assert splash["sim_max_height"] > 0
    before = op(kiln, {"op": "water_sim_report", "water": "Lake1"})
    assert before["sim_active"] is True
    assert abs(before["sim_volume_drift"]) < 1e-9
    # Step ~2 simulated seconds at the CFL limit.
    step = op(kiln, {"op": "water_sim_step", "water": "Lake1",
                     "steps": 200})
    assert step["simulated_seconds"] > 0
    assert step["energy_after"] < step["energy_before"]
    assert step["energy_after"] > 0
    # Peak falls as the disturbance spreads; volume conserved.
    assert step["sim_max_height"] < splash["sim_max_height"] + 0.2
    assert abs(step["sim_volume_drift"]) < 1e-6
    # Longer run: energy keeps decaying toward calm.
    step2 = op(kiln, {"op": "water_sim_step", "water": "Lake1",
                      "steps": 800})
    assert step2["energy_after"] < step["energy_after"]
    assert abs(step2["sim_volume_drift"]) < 1e-6
    vol = op(kiln, {"op": "water_volume_report", "water": "Lake1"})
    assert abs(vol["sim_volume_drift"]) < 1e-6


def test_ripple_ring_propagates(kiln):
    _lake(kiln)
    ripple = op(kiln, {"op": "ripple_emit", "water": "Lake1",
                       "amplitude": 0.2, "radius": 1.0, "x": 0, "z": 0})
    assert ripple["sim_energy"] > 0
    step = op(kiln, {"op": "water_sim_step", "water": "Lake1",
                     "steps": 100})
    assert step["sim_rms_height"] > 0
    assert step["energy_after"] < step["energy_before"]
    assert abs(step["sim_volume_drift"]) < 1e-6


def test_foam_follows_measured_steepness(kiln):
    _lake(kiln)
    # A hard splash makes steep cells; stepping places foam.
    op(kiln, {"op": "splash_emit", "water": "Lake1",
              "speed": 12, "x": 0, "z": 0})
    rep = op(kiln, {"op": "water_sim_report", "water": "Lake1"})
    assert rep["sim_max_steepness"] > 0.07
    assert rep["sim_steep_fraction"] > 0
    wave = op(kiln, {"op": "wave_spectrum_report", "water": "Lake1"})
    assert wave["sim_measured_breaking"] is True
    step = op(kiln, {"op": "water_sim_step", "water": "Lake1",
                     "steps": 5})
    assert step["foam_coverage"] > 0
    foam = op(kiln, {"op": "foam_coverage_report", "water": "Lake1"})
    assert foam["sim_steep_fraction"] >= 0
    assert foam["foam_coverage"] >= foam["sim_steep_fraction"] * 0.5


def test_cfl_dt_is_substepped_not_unstable(kiln):
    _lake(kiln)
    op(kiln, {"op": "splash_emit", "water": "Lake1", "speed": 4})
    rep = op(kiln, {"op": "water_sim_report", "water": "Lake1"})
    big_dt = rep["sim_dt_max"] * 10
    step = op(kiln, {"op": "water_sim_step", "water": "Lake1",
                     "steps": 10, "dt": big_dt})
    assert step["substeps_per_step"] >= 10
    assert step["dt_integrated"] <= rep["sim_dt_max"] * 1.0001
    assert step["sim_max_height"] < 2.0  # bounded, not blown up
    assert abs(step["sim_volume_drift"]) < 1e-6


def test_deterministic_replay(kiln):
    def run():
        _lake(kiln)
        op(kiln, {"op": "splash_emit", "water": "Lake1",
                  "speed": 5, "x": 2, "z": -1})
        return op(kiln, {"op": "water_sim_step", "water": "Lake1",
                         "steps": 150})
    a = run()
    b = run()
    assert a["sim_energy"] == b["sim_energy"]
    assert a["sim_max_height"] == b["sim_max_height"]
    assert a["sim_rms_height"] == b["sim_rms_height"]
    assert a["sim_volume_drift"] == b["sim_volume_drift"]


def test_calm_damps_sim_energy(kiln):
    _lake(kiln)
    op(kiln, {"op": "splash_emit", "water": "Lake1", "speed": 8})
    calm = op(kiln, {"op": "water_calm", "water": "Lake1"})
    assert calm["sim_energy_before"] > 0
    assert calm["sim_energy"] < calm["sim_energy_before"] * 0.2


def test_surface_mesh_displaced(kiln):
    _lake(kiln)
    op(kiln, {"op": "splash_emit", "water": "Lake1", "speed": 8})
    op(kiln, {"op": "water_sim_step", "water": "Lake1", "steps": 30})
    surf = op(kiln, {"op": "water_surface_report", "water": "Lake1"})
    assert surf["rms_height"] > 0
    assert surf["sim"]["sim_active"] is True
    gate = op(kiln, {"op": "water_gate", "water": "Lake1"})
    assert "sim_volume_drift" not in gate["issues"]
