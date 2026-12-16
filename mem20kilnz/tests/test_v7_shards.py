"""v7 slice 2 — fracture shards (real solvers).

fracture_generate cuts the target's real mesh: power-diagram
(weighted Voronoi) clipping produces shard mesh nodes whose
measured volumes sum to the target mesh volume. Debris from a
detached cell is the shard itself, not a cube. One new op,
shard_report: 1273 -> 1276, AI-only 1003 -> 1004.

Acceptance: stone wall shards conserve volume; glass breaks into
more, smaller shards than metal on the same pane; planted damage
detaches real shard geometry and debris conserves measured
volume; refine re-cuts and still conserves; fracture on a
mesh-less target refuses by name.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _body(kiln, name, size, material, seed=7):
    kiln.op({"op": "create", "primitive": "cube", "name": name,
             "size": size})
    op(kiln, {"op": "destruction_body_declare", "name": name + "Body",
              "target": name, "material": material, "seed": seed})


def test_op_surface(kiln):
    assert kiln.ping()["ops"] == 1558
    assert "shard_report" in kiln.op_names()


def test_shards_conserve_target_volume(kiln):
    kiln.reset()
    _body(kiln, "Wall", [4.0, 3.0, 0.4], "stone")
    gen = op(kiln, {"op": "fracture_generate", "body": "WallBody"})
    assert gen["cells"] == 32
    assert gen["shards"] == 32
    assert gen["seeds_dropped"] == 0
    # Wall volume 4*3*0.4 = 4.8, measured from the mesh.
    assert abs(gen["target_mesh_volume"] - 4.8) < 1e-6
    assert gen["conservation_error_frac"] < 1e-9
    assert abs(gen["volume_frac_sum"] - 1.0) < 1e-9

    report = op(kiln, {"op": "shard_report", "body": "WallBody"})
    assert report["shards"] == 32
    assert report["shard_nodes_missing"] == 0
    assert report["shard_faces_total"] > 32 * 4
    assert report["conservation_error_frac"] < 1e-9
    assert report["largest_shard_volume"] > report["smallest_shard_volume"] > 0


def test_glass_shards_finer_than_metal(kiln):
    kiln.reset()
    means = {}
    for name, material in (("Pane", "glass"), ("Beam", "metal")):
        _body(kiln, name, [1.0, 1.0, 0.1], material)
        gen = op(kiln, {"op": "fracture_generate", "body": name + "Body"})
        report = op(kiln, {"op": "shard_report", "body": name + "Body"})
        assert report["conservation_error_frac"] < 1e-9
        means[material] = (gen["cells"], report["mean_shard_volume"])
    assert means["glass"][0] == 64
    assert means["metal"][0] == 12
    assert means["glass"][1] < means["metal"][1]


def test_damage_detaches_real_shard_debris(kiln):
    kiln.reset()
    _body(kiln, "Wall", [4.0, 3.0, 0.4], "stone")
    op(kiln, {"op": "fracture_generate", "body": "WallBody"})
    hit = op(kiln, {"op": "damage_apply", "body": "WallBody",
                    "kind": "impact", "magnitude": 60})
    assert hit["cells_detached"] > 0
    spawned = op(kiln, {"op": "debris_spawn", "body": "WallBody",
                        "speed": 2.0})
    assert spawned["spawned"] == hit["cells_detached"]
    assert spawned["conserved"] is True
    assert spawned["conservation_error_frac"] < 1e-9
    report = op(kiln, {"op": "shard_report", "body": "WallBody"})
    assert report["debris_shard_pieces"] == hit["cells_detached"]
    assert report["debris_cube_pieces"] == 0

    settled = op(kiln, {"op": "debris_settle", "body": "WallBody"})
    assert settled["settled_frac"] == 1.0
    # Repair returns shard debris home; gate passes after reset.
    op(kiln, {"op": "fracture_repair", "body": "WallBody", "fraction": 1.0})
    reset = op(kiln, {"op": "destruction_reset", "body": "WallBody"})
    assert reset["integrity_after"] == 1.0
    report = op(kiln, {"op": "shard_report", "body": "WallBody"})
    assert report["shards"] == 32
    assert report["shard_nodes_missing"] == 0


def test_refine_recuts_and_conserves(kiln):
    kiln.reset()
    _body(kiln, "Block", [2.0, 2.0, 2.0], "concrete")
    gen = op(kiln, {"op": "fracture_generate", "body": "BlockBody"})
    before = gen["cells"]
    refined = op(kiln, {"op": "fracture_refine", "body": "BlockBody",
                        "splits": 4})
    assert refined["cells_before"] == before
    assert refined["cells_after"] == before + 4 - refined["seeds_dropped"]
    assert refined["conservation_error_frac"] < 1e-9
    report = op(kiln, {"op": "shard_report", "body": "BlockBody"})
    assert report["shards"] == refined["cells_after"]
    assert abs(report["target_mesh_volume"] - 8.0) < 1e-6


def test_fracture_refuses_without_real_mesh(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "cube", "name": "Gone",
             "size": [1.0, 1.0, 1.0]})
    op(kiln, {"op": "destruction_body_declare", "name": "GoneBody",
              "target": "Gone", "material": "stone"})
    kiln.op({"op": "delete", "target": "Gone"})
    with pytest.raises(OpFailed):
        op(kiln, {"op": "fracture_generate", "body": "GoneBody"})
    with pytest.raises(OpFailed):
        op(kiln, {"op": "shard_report", "body": "GoneBody"})
