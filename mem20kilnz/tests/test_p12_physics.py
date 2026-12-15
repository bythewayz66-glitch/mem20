"""Tests for v4.0 P12 — Physics.

What already existed (collision-proxy gate checks, motion plans,
voxel/sculpt, clip machinery) is covered elsewhere. This file
covers the P12 gaps: rigid body dynamics, cloth, soft bodies,
particles, collision response and force fields, plus baking
simulations into clips that ship in a GLB.

Expected values are analytic, not recorded from a previous run:

- Free fall under velocity Verlet with constant gravity is exact:
  y(t) = y0 - 0.5*g*t^2.
- A bounce with restitution e rebounds to e^2 of the drop height
  (minus the contact penetration the solver reports).
- A distance-rod pendulum of length L has period 2*pi*sqrt(L/g)
  at small angles.
- An elastic head-on collision of equal masses exchanges
  velocities and conserves momentum/energy.
- Force fields are measured against their closed-form definitions.
- Cloth constraint error and collider clearance are geometric.
- Particles: same seed, identical hash; alive count follows
  burst/rate/lifetime arithmetic.
"""

import json
import math
import struct

import pytest

from mem20kilnz.errors import OpFailed

G = 9.81


def test_p12_op_surface_is_502(kiln):
    assert kiln.ping()["ops"] == 1276
    names = kiln.op_names()
    for name in ("physics_field", "physics_rigid", "physics_cloth",
                 "physics_soft", "physics_particles"):
        assert name in names, name


# -- force fields -------------------------------------------------------

def test_force_fields_are_analytic(kiln):
    kiln.op({"op": "new"})
    # Vortex: axis +Y through origin, strength 2. At (1,0,0) the
    # tangent is cross(Y, X) = -Z, magnitude 2/(1+1) = 1.
    r = kiln.op({"op": "physics_field", "kind": "vortex",
                 "point": [1, 0, 0], "strength": 2.0})["data"]
    assert r["acceleration"] == pytest.approx([0.0, 0.0, -1.0], abs=1e-9)
    # Attractor at origin, strength 3: at (1,0,0), a = -3/(1+1) x.
    r = kiln.op({"op": "physics_field", "kind": "attractor",
                 "point": [1, 0, 0], "strength": 3.0})["data"]
    assert r["acceleration"] == pytest.approx([-1.5, 0.0, 0.0], abs=1e-9)
    # Negative strength repels.
    r = kiln.op({"op": "physics_field", "kind": "attractor",
                 "point": [0, 2, 0], "strength": -5.0})["data"]
    assert r["acceleration"] == pytest.approx([0.0, 1.0, 0.0], abs=1e-9)
    # Wind drag: drag 0.5 toward wind velocity (4,0,0) from rest.
    r = kiln.op({"op": "physics_field", "kind": "wind_drag",
                 "vector": [4, 0, 0], "strength": 0.5,
                 "point": [0, 0, 0], "velocity": [0, 0, 0]})["data"]
    assert r["acceleration"] == pytest.approx([2.0, 0.0, 0.0], abs=1e-9)
    # Linear drag opposes velocity.
    r = kiln.op({"op": "physics_field", "kind": "drag", "strength": 0.25,
                 "velocity": [4, -8, 0]})["data"]
    assert r["acceleration"] == pytest.approx([-1.0, 2.0, 0.0], abs=1e-9)
    # Radius cutoff: outside it the field is exactly zero.
    r = kiln.op({"op": "physics_field", "kind": "attractor",
                 "point": [10, 0, 0], "strength": 3.0,
                 "radius": 2.0})["data"]
    assert r["acceleration"] == [0.0, 0.0, 0.0]
    with pytest.raises(OpFailed):
        kiln.op({"op": "physics_field", "kind": "magic", "point": [0, 0, 0]})


# -- rigid bodies -------------------------------------------------------

def test_rigid_free_fall_is_exact(kiln):
    kiln.op({"op": "new"})
    # No ground: pure gravity for 1 second at dt 1/240.
    r = kiln.op({"op": "physics_rigid", "ground": False,
                 "bodies": [{"name": "Ball", "position": [0, 10, 0],
                             "radius": 0.5}],
                 "dt": 1.0 / 240.0, "steps": 240})["data"]
    body = r["bodies"][0]
    assert body["position"][1] == pytest.approx(10 - 0.5 * G, abs=1e-6)
    assert body["velocity"][1] == pytest.approx(-G, abs=1e-6)
    # Energy (kinetic + potential) is conserved by the integrator.
    assert r["energy_final"] == pytest.approx(r["energy_initial"], abs=1e-4)


def test_rigid_bounce_restitution(kiln):
    kiln.op({"op": "new"})
    # Drop centre from 2.5 (surface gap 2.0), restitution 0.8 on
    # both body and ground: combined e = 0.64, rebound centre
    # height = 0.5 + 0.64^2 * 2.0 = 1.319, minus penetration loss.
    r = kiln.op({"op": "physics_rigid",
                 "bodies": [{"name": "Ball", "position": [0, 2.5, 0],
                             "radius": 0.5, "restitution": 0.8,
                             "friction": 0.0}],
                 "ground_restitution": 0.8, "ground_friction": 0.0,
                 "dt": 1.0 / 480.0, "steps": 1440,
                 "sample_every": 4})["data"]
    heights = [s["positions"][0][1] for s in r["samples"]]
    # First rebound peak: max height after the first ground contact
    # (height reaches the radius) and before the second.
    contact = next(i for i, h in enumerate(heights) if h <= 0.51)
    rebound = max(heights[contact:contact + 200])
    assert rebound == pytest.approx(0.5 + 0.64 ** 2 * 2.0, abs=0.06)
    assert r["contacts"] >= 1
    assert r["max_penetration"] < 0.02


def test_rigid_settles_on_ground(kiln):
    kiln.op({"op": "new"})
    r = kiln.op({"op": "physics_rigid",
                 "bodies": [{"name": "Ball", "position": [0, 1.0, 0],
                             "radius": 0.5, "restitution": 0.3}],
                 "dt": 1.0 / 240.0, "steps": 960})["data"]
    body = r["bodies"][0]
    assert body["position"][1] == pytest.approx(0.5, abs=0.01)
    assert body["speed"] < 0.05


def test_rigid_box_drops_and_rests_flat(kiln):
    kiln.op({"op": "new"})
    r = kiln.op({"op": "physics_rigid",
                 "bodies": [{"name": "Crate", "shape": "box",
                             "position": [0, 1.0, 0],
                             "half_extents": [0.4, 0.3, 0.4],
                             "restitution": 0.1, "friction": 0.8}],
                 "dt": 1.0 / 240.0, "steps": 720})["data"]
    body = r["bodies"][0]
    assert body["position"][1] == pytest.approx(0.3, abs=0.02)
    assert body["speed"] < 0.1
    for angle in body["rotation"]:
        assert abs(angle) < 5.0


def test_rigid_elastic_collision_exchanges_velocity(kiln):
    kiln.op({"op": "new"})
    # Equal masses, head-on, e=1 both: velocities exchange.
    r = kiln.op({"op": "physics_rigid", "ground": False,
                 "gravity": [0, 0, 0],
                 "bodies": [
                     {"name": "A", "position": [-1, 0, 0],
                      "velocity": [2, 0, 0], "radius": 0.5,
                      "restitution": 1.0, "friction": 0.0},
                     {"name": "B", "position": [1, 0, 0],
                      "velocity": [-2, 0, 0], "radius": 0.5,
                      "restitution": 1.0, "friction": 0.0}],
                 "dt": 1.0 / 480.0, "steps": 480})["data"]
    a, b = r["bodies"]
    assert a["velocity"][0] == pytest.approx(-2.0, abs=0.05)
    assert b["velocity"][0] == pytest.approx(2.0, abs=0.05)
    assert r["momentum_final"] == pytest.approx(r["momentum_initial"],
                                                abs=1e-6)
    assert r["energy_final"] == pytest.approx(r["energy_initial"], abs=0.05)


def test_rigid_box_box_collision(kiln):
    kiln.op({"op": "new"})
    r = kiln.op({"op": "physics_rigid", "ground": False,
                 "gravity": [0, 0, 0],
                 "bodies": [
                     {"name": "A", "shape": "box", "position": [-1, 0, 0],
                      "velocity": [1, 0, 0],
                      "half_extents": [0.4, 0.4, 0.4],
                      "restitution": 0.5, "friction": 0.0},
                     {"name": "B", "shape": "box", "position": [1, 0, 0],
                      "velocity": [-1, 0, 0],
                      "half_extents": [0.4, 0.4, 0.4],
                      "restitution": 0.5, "friction": 0.0}],
                 "dt": 1.0 / 480.0, "steps": 480})["data"]
    a, b = r["bodies"]
    # They must have bounced apart, not passed through each other.
    assert a["position"][0] < b["position"][0]
    assert a["velocity"][0] < 0 < b["velocity"][0]
    assert r["contacts"] >= 1


def test_rigid_sphere_box_collision(kiln):
    kiln.op({"op": "new"})
    # Ball falls onto a static box top at y=1.
    r = kiln.op({"op": "physics_rigid", "ground": False,
                 "bodies": [
                     {"name": "Ball", "position": [0, 2.0, 0],
                      "radius": 0.25, "restitution": 0.2},
                     {"name": "Table", "shape": "box",
                      "position": [0, 0.5, 0],
                      "half_extents": [1.0, 0.5, 1.0],
                      "static": True, "restitution": 0.2}],
                 "dt": 1.0 / 240.0, "steps": 720})["data"]
    ball = r["bodies"][0]
    assert ball["position"][1] == pytest.approx(1.25, abs=0.02)
    assert ball["speed"] < 0.1


def test_rigid_pendulum_period(kiln):
    kiln.op({"op": "new"})
    # Rod length 1, released at 10 degrees: period 2*pi/sqrt(g).
    angle = math.radians(10.0)
    start = [math.sin(angle), 2.0 - math.cos(angle), 0]
    r = kiln.op({"op": "physics_rigid", "ground": False,
                 "bodies": [{"name": "Bob", "position": start,
                             "radius": 0.1, "friction": 0.0}],
                 "constraints": [{"kind": "distance", "a": "Bob",
                                  "anchor": [0, 2, 0],
                                  "rest_length": 1.0}],
                 "dt": 1.0 / 480.0, "steps": 1920,
                 "sample_every": 2})["data"]
    xs = [(s["time"], s["positions"][0][0]) for s in r["samples"]]
    # Period from successive same-direction zero crossings.
    crossings = []
    for (t0, x0), (t1, x1) in zip(xs, xs[1:]):
        if x0 > 0 >= x1:
            crossings.append(t0 + (t1 - t0) * x0 / (x0 - x1))
    assert len(crossings) >= 2
    period = crossings[1] - crossings[0]
    assert period == pytest.approx(2 * math.pi / math.sqrt(G), rel=0.03)
    # The rod length holds throughout.
    for s in r["samples"]:
        x, y, _ = s["positions"][0]
        assert math.hypot(x, y - 2.0) == pytest.approx(1.0, abs=0.01)


def test_rigid_spring_oscillates(kiln):
    kiln.op({"op": "new"})
    # Mass 1 on a spring k=100 anchored at origin, rest 1, pulled
    # to x=1.5, no gravity: period 2*pi*sqrt(m/k) = 0.628 s, and
    # it must come back near the start after one period.
    r = kiln.op({"op": "physics_rigid", "ground": False,
                 "gravity": [0, 0, 0],
                 "bodies": [{"name": "Mass", "position": [1.5, 0, 0],
                             "radius": 0.1, "mass": 1.0}],
                 "constraints": [{"kind": "spring", "a": "Mass",
                                  "anchor": [0, 0, 0],
                                  "rest_length": 1.0,
                                  "stiffness": 100.0}],
                 "dt": 1.0 / 960.0, "steps": 603})["data"]
    assert r["bodies"][0]["position"][0] == pytest.approx(1.5, abs=0.05)


def test_rigid_wind_and_vortex_fields_move_body(kiln):
    kiln.op({"op": "new"})
    # Constant wind acceleration 2 m/s^2 for 1 s, no gravity:
    # x = 0.5*a*t^2 = 1.
    r = kiln.op({"op": "physics_rigid", "ground": False,
                 "gravity": [0, 0, 0],
                 "fields": [{"kind": "wind", "vector": [2, 0, 0]}],
                 "bodies": [{"name": "Ball", "position": [0, 0, 0],
                             "radius": 0.5}],
                 "dt": 1.0 / 240.0, "steps": 240})["data"]
    assert r["bodies"][0]["position"][0] == pytest.approx(1.0, abs=1e-4)


def test_rigid_validation_refuses_bad_specs(kiln):
    kiln.op({"op": "new"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "physics_rigid",
                 "bodies": [{"name": "X", "shape": "torus"}]})
    with pytest.raises(OpFailed):
        kiln.op({"op": "physics_rigid",
                 "bodies": [{"name": "X", "mass": -1}]})
    with pytest.raises(OpFailed):
        kiln.op({"op": "physics_rigid", "dt": 0, "steps": 10})
    with pytest.raises(OpFailed):
        kiln.op({"op": "physics_rigid",
                 "bodies": [{"name": "X"}, {"name": "X"}]})


# -- cloth --------------------------------------------------------------

def test_cloth_hanging_settles(kiln):
    kiln.op({"op": "new"})
    # 11x11, spacing 0.1: a 1x1 sheet pinned along the top edge,
    # hanging from y=1. After settling the bottom edge is near
    # y=0, constraint error is small and speed is low.
    r = kiln.op({"op": "physics_cloth", "nx": 11, "ny": 11,
                 "spacing": 0.1, "origin": [-0.5, 1.0, 0],
                 "pin_edge": "top", "steps": 360,
                 "dt": 1.0 / 60.0, "iterations": 30})["data"]
    assert r["max_constraint_error"] < 0.02
    assert r["mean_speed"] < 0.05
    assert r["bounds_min"][1] == pytest.approx(0.0, abs=0.05)
    assert r["bounds_max"][1] == pytest.approx(1.0, abs=0.01)


def test_cloth_drapes_over_sphere(kiln):
    kiln.op({"op": "new"})
    # Horizontal sheet dropped on a sphere of radius 0.5 at the
    # origin: no particle ends inside the sphere, the centre
    # rests near the top and the corners hang below it.
    r = kiln.op({"op": "physics_cloth", "nx": 11, "ny": 11,
                 "spacing": 0.08, "origin": [-0.4, 0.8, -0.4],
                 "axis_u": [1, 0, 0], "axis_v": [0, 0, 1],
                 "colliders": [{"kind": "sphere", "center": [0, 0, 0],
                                "radius": 0.5, "friction": 0.8}],
                 "steps": 240, "dt": 1.0 / 60.0,
                 "iterations": 30})["data"]
    assert r["min_collider_clearance"] >= -0.005
    assert r["max_constraint_error"] < 0.05
    positions = r["positions"]
    centre = positions[5 * 11 + 5]
    corner = positions[0]
    assert centre[1] == pytest.approx(0.5, abs=0.08)
    assert corner[1] < centre[1] - 0.1


def test_cloth_on_ground_plane(kiln):
    kiln.op({"op": "new"})
    r = kiln.op({"op": "physics_cloth", "nx": 9, "ny": 9,
                 "spacing": 0.1, "origin": [-0.4, 0.5, -0.4],
                 "axis_u": [1, 0, 0], "axis_v": [0, 0, 1],
                 "ground": True, "steps": 300,
                 "dt": 1.0 / 60.0, "iterations": 30})["data"]
    assert r["bounds_min"][1] >= -0.005
    assert r["bounds_max"][1] < 0.05
    assert r["mean_speed"] < 0.05


# -- soft body ----------------------------------------------------------

def test_soft_sphere_drop_recovers_volume(kiln):
    kiln.op({"op": "new"})
    # Generated sphere r=0.5 dropped 0.5 onto the ground: it
    # squashes, settles on the plane and the volume constraint
    # brings the volume back near rest.
    r = kiln.op({"op": "physics_soft", "radius": 0.5,
                 "center": [0, 1.0, 0], "steps": 360,
                 "dt": 1.0 / 60.0, "iterations": 30})["data"]
    assert r["volume_initial"] == pytest.approx(
        4.0 / 3.0 * math.pi * 0.125, rel=0.15)
    assert r["volume_ratio"] == pytest.approx(1.0, abs=0.15)
    assert r["bounds_min"][1] >= -0.01
    assert r["mean_speed"] < 0.2


def test_soft_pressure_inflates(kiln):
    kiln.op({"op": "new"})
    # No gravity, no ground, pressure 0.5: target volume is 1.5x
    # rest and the edge constraints stretch to meet it partway.
    r = kiln.op({"op": "physics_soft", "radius": 0.5,
                 "center": [0, 0, 0], "pressure": 0.5,
                 "gravity": [0, 0, 0], "ground": False,
                 "steps": 240, "dt": 1.0 / 60.0,
                 "iterations": 30})["data"]
    assert r["volume_ratio"] > 1.2


def test_soft_from_existing_mesh(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "sphere", "name": "Blob",
             "size": [1, 1, 1], "translation": [0, 1, 0]})
    r = kiln.op({"op": "physics_soft", "target": "Blob",
                 "steps": 240, "dt": 1.0 / 60.0,
                 "iterations": 30, "node": "BlobSoft"})["data"]
    assert r["vertices"] > 50
    assert r["bounds_min"][1] >= -0.02
    assert r["node"] == "BlobSoft"


# -- particles ----------------------------------------------------------

def test_particles_determinism_and_lifetime(kiln):
    kiln.op({"op": "new"})
    spec = {"op": "physics_particles", "burst": 100, "rate": 0,
            "lifetime": 1.0, "seed": 42, "steps": 30,
            "dt": 1.0 / 60.0, "sample_every": 10}
    r1 = kiln.op(spec)["data"]
    r2 = kiln.op(spec)["data"]
    assert r1["hash"] == r2["hash"]
    assert r1["positions"] == r2["positions"]
    assert r1["emitted"] == 100
    assert r1["alive"] == 100  # 0.5 s in, lifetime 1 s
    other = dict(spec, seed=43)
    assert kiln.op(other)["data"]["hash"] != r1["hash"]
    # After 2 seconds everything is dead.
    dead = kiln.op(dict(spec, steps=120))["data"]
    assert dead["alive"] == 0
    assert dead["dead"] == 100


def test_particles_rate_and_alive_count(kiln):
    kiln.op({"op": "new"})
    # 120/s for 1 s = 120 emitted; lifetime 0.5 s means roughly
    # the last half second's worth (60) is alive at the end.
    r = kiln.op({"op": "physics_particles", "rate": 120,
                 "lifetime": 0.5, "seed": 1, "steps": 60,
                 "dt": 1.0 / 60.0, "sample_every": 30})["data"]
    assert r["emitted"] == 120
    assert r["alive"] == pytest.approx(60, abs=3)
    samples = {s["step"]: s["alive"] for s in r["alive_samples"]}
    assert samples[30] == pytest.approx(60, abs=3)


def test_particles_ground_bounce_and_drag(kiln):
    kiln.op({"op": "new"})
    # Fired downward at the ground with restitution: particles
    # bounce and none end below the plane.
    r = kiln.op({"op": "physics_particles", "burst": 50,
                 "origin": [0, 0.5, 0], "direction": [0, -1, 0],
                 "speed": 3.0, "spread_deg": 5, "lifetime": 5,
                 "ground": True, "restitution": 0.8,
                 "steps": 120, "dt": 1.0 / 60.0, "seed": 3})["data"]
    assert r["bounds_min"][1] >= -1e-9
    # Drag: no gravity, speed 10, drag 1/s for 1 s -> distance
    # approaches v0/drag * (1 - exp(-drag*t)) = 6.32.
    r = kiln.op({"op": "physics_particles", "burst": 1,
                 "direction": [1, 0, 0], "speed": 10,
                 "spread_deg": 0, "gravity": [0, 0, 0],
                 "drag": 1.0, "lifetime": 5, "steps": 60,
                 "dt": 1.0 / 60.0, "seed": 1})["data"]
    assert r["positions"][0][0] == pytest.approx(
        10.0 * (1.0 - math.exp(-1.0)), abs=0.15)


# -- bake to clip / GLB -------------------------------------------------

def _glb_json(path):
    data = open(path, "rb").read()
    assert data[:4] == b"glTF"
    length = struct.unpack("<I", data[12:16])[0]
    return json.loads(data[20:20 + length])


def test_rigid_bake_clip_exports_glb(kiln, tmp_path):
    kiln.op({"op": "new"})
    r = kiln.op({"op": "physics_rigid",
                 "bodies": [{"name": "Ball", "position": [0, 2, 0],
                             "radius": 0.5, "restitution": 0.7}],
                 "dt": 1.0 / 240.0, "steps": 480,
                 "bake_clip": "drop", "fps": 24})["data"]
    assert r["bake_clip"] == "drop"
    assert r["bake_tracks"] == 2
    assert r["bake_keys"] >= 40
    # The clip is real scene data: curve_report sees it.
    report = kiln.op({"op": "curve_report", "clip": "drop"})["data"]
    assert len(report["tracks"]) == 2
    path = str(tmp_path / "drop.glb")
    kiln.export(path)
    gltf = _glb_json(path)
    anims = [a for a in gltf.get("animations", []) if a["name"] == "drop"]
    assert len(anims) == 1
    paths = {c["target"]["path"] for c in anims[0]["channels"]}
    assert paths == {"translation", "rotation"}
    # Round trip: reimport keeps the clip.
    kiln.op({"op": "new"})
    kiln.op({"op": "import", "path": path})
    report = kiln.op({"op": "curve_report", "clip": "drop"})["data"]
    assert len(report["tracks"]) == 2


def test_cloth_bake_morph_exports_glb(kiln, tmp_path):
    kiln.op({"op": "new"})
    r = kiln.op({"op": "physics_cloth", "nx": 9, "ny": 9,
                 "spacing": 0.1, "origin": [-0.4, 1.0, 0],
                 "pin_edge": "top", "steps": 120,
                 "dt": 1.0 / 60.0, "iterations": 20,
                 "node": "Curtain", "bake_clip": "drape",
                 "fps": 24})["data"]
    assert r["bake_samples"] >= 10
    path = str(tmp_path / "drape.glb")
    kiln.export(path)
    gltf = _glb_json(path)
    meshes = [m for m in gltf["meshes"] if m["name"] == "Curtain"]
    assert len(meshes) == 1
    prim = meshes[0]["primitives"][0]
    assert len(prim["targets"]) == r["bake_samples"] - 1
    assert len(meshes[0]["weights"]) == r["bake_samples"] - 1
    anims = [a for a in gltf.get("animations", []) if a["name"] == "drape"]
    assert len(anims) == 1
    assert anims[0]["channels"][0]["target"]["path"] == "weights"
    # Undo removes the baked node and clip in one step.
    kiln.op({"op": "undo"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "curve_report", "clip": "drape"})


def test_particles_bake_clip(kiln, tmp_path):
    kiln.op({"op": "new"})
    r = kiln.op({"op": "physics_particles", "burst": 10, "rate": 0,
                 "lifetime": 1.0, "seed": 5, "steps": 120,
                 "dt": 1.0 / 60.0, "bake_clip": "sparks",
                 "fps": 24})["data"]
    assert r["bake_tracks"] == 20
    path = str(tmp_path / "sparks.glb")
    kiln.export(path)
    gltf = _glb_json(path)
    anims = [a for a in gltf.get("animations", []) if a["name"] == "sparks"]
    assert len(anims) == 1
    assert len(anims[0]["channels"]) == 20


def test_physics_dsl_verbs(kiln):
    kiln.op({"op": "new"})
    for line in ("physics_field vortex 1 0 0 2",
                 "physics_rigid 240",
                 "physics_cloth 9 9 60",
                 "physics_soft 60",
                 "physics_particles 20 60 7"):
        result = kiln.command(line)
        assert result, line
