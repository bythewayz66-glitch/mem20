"""v7 slice 9 — objects & transforms domain.

Fifth audit-domain slice: the Blender gap audit's largest domain
(objects & transforms, 105 real gaps, 18 of the top-200) filled with
native instruments, not Blender's tools. Collection/view-layer
toggles, add-a-thing verbs and modal transform gestures struck as
rebranding or already covered (TODO.md). What survived measures the
territory underneath — including real defects found in the existing
surface: `parent` accepts cycles, `apply`/`origin` mutate shared
meshes under every instance, reparenting jumps the object.
18 new own-design ops: 1345 -> 1363, AI-only 1075 -> 1093.

Acceptance: planted parent cycle is named without hanging; negative
scale is measured and normalized with world vertices invariant;
floating/sunk/overlapping placement is audited and ground-snapped;
reparenting preserves the world matrix and shear is refused;
distribution evens spacing; shared mesh is censused and unshared;
refusals by name.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

OPS = (
    "transform_health_report", "hierarchy_report", "world_bounds_report",
    "object_overlap_report", "origin_offset_report",
    "instance_sharing_report", "transform_distance_report",
    "placement_audit", "subtree_mass_report", "naming_audit",
    "object_domain_audit", "reparent_preserve_world",
    "transform_mirror_normalize", "object_ground_snap",
    "object_align_bounds", "object_distribute", "mesh_unshare",
    "object_domain_repair_pass",
)


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _cube(kiln, name, size=2.0, at=None):
    payload = {"op": "create", "primitive": "cube", "name": name,
               "size": [size, size, size]}
    kiln.op(payload)
    if at is not None:
        kiln.op({"op": "set_translation", "target": name, "translation": at})


def test_op_surface(kiln):
    assert kiln.ping()["ops"] == 1542
    names = kiln.op_names()
    for n in OPS:
        assert n in names


def test_bounds_overlap_distance_mass(kiln):
    kiln.reset()
    _cube(kiln, "A", size=2.0, at=[0, 1, 0])
    _cube(kiln, "B", size=2.0, at=[1, 1, 0])  # overlaps A by half
    bounds = op(kiln, {"op": "world_bounds_report", "target": "A"})
    assert bounds["bounds"]["min"] == pytest.approx([-1, 0, -1])
    assert bounds["bounds"]["max"] == pytest.approx([1, 2, 1])
    assert bounds["bounds"]["size"] == pytest.approx([2, 2, 2])
    overlap = op(kiln, {"op": "object_overlap_report"})
    assert overlap["intersecting_pairs"] == 1
    pair = overlap["pairs"][0]
    assert pair["overlap_volume"] == pytest.approx(1 * 2 * 2)
    assert pair["iou"] == pytest.approx(4 / 12)
    dist = op(kiln, {"op": "transform_distance_report",
                     "target": "A", "other": "B"})
    assert dist["origin_distance"] == pytest.approx(1.0)
    assert dist["rotation_angle_deg"] == pytest.approx(0.0, abs=1e-4)
    mass = op(kiln, {"op": "subtree_mass_report", "density": 2.0})
    assert mass["total_volume"] == pytest.approx(16.0)
    assert mass["total_mass"] == pytest.approx(32.0)
    assert mass["total_surface_area"] == pytest.approx(48.0)
    assert mass["open_meshes"] == 0
    assert mass["mass_centroid_world"] == pytest.approx([0.5, 1, 0])


def test_health_cycle_and_hierarchy(kiln):
    kiln.reset()
    _cube(kiln, "A", at=[0, 1, 0])
    _cube(kiln, "B", at=[5, 1, 0])
    kiln.op({"op": "set_scale", "target": "B", "scale": [-1, 2, 1]})
    health = op(kiln, {"op": "transform_health_report"})
    assert health["negative_scale_nodes"] == 1
    assert health["mirrored_nodes"] == 1
    assert health["non_uniform_nodes"] == 1
    # Planted defect: `parent` accepts a cycle. The audit must name it
    # and terminate (recursive world_matrix would not).
    kiln.op({"op": "parent", "target": "A", "parent": "B"})
    kiln.op({"op": "parent", "target": "B", "parent": "A"})
    hier = op(kiln, {"op": "hierarchy_report"})
    assert sorted(hier["cycle_nodes"]) == ["A", "B"]
    audit = op(kiln, {"op": "object_domain_audit"})
    assert audit["issue_count"] >= 2
    repair = op(kiln, {"op": "object_domain_repair_pass"})
    assert any(a["action"] == "break_parent_cycle" for a in repair["actions"])
    hier2 = op(kiln, {"op": "hierarchy_report"})
    assert hier2["cycle_nodes"] == []


def test_mirror_normalize_world_invariant_and_shared_refusal(kiln):
    kiln.reset()
    _cube(kiln, "M", size=2.0, at=[3, 1, 0])
    kiln.op({"op": "set_scale", "target": "M", "scale": [-2, 1, 1]})
    before = op(kiln, {"op": "world_bounds_report", "target": "M"})
    fixed = op(kiln, {"op": "transform_mirror_normalize", "target": "M"})
    assert fixed["changed"] is True
    assert fixed["flipped_axes"] == [True, False, False]
    assert fixed["winding_reversed"] is True
    assert fixed["world_vertex_deviation"] == pytest.approx(0.0, abs=1e-5)
    after = op(kiln, {"op": "world_bounds_report", "target": "M"})
    assert after["bounds"]["min"] == pytest.approx(before["bounds"]["min"])
    assert after["bounds"]["max"] == pytest.approx(before["bounds"]["max"])
    health = op(kiln, {"op": "transform_health_report", "target": "M"})
    assert health["mirrored_nodes"] == 0
    # Shared mesh: refuse rather than mutate under the other instance.
    kiln.op({"op": "duplicate", "target": "M", "name": "M2"})
    kiln.op({"op": "set_scale", "target": "M", "scale": [-1, 1, 1]})
    with pytest.raises(OpFailed, match="shared"):
        kiln.op({"op": "transform_mirror_normalize", "target": "M"})
    sharing = op(kiln, {"op": "instance_sharing_report"})
    assert sharing["shared_mesh_nodes"] == 2
    unshared = op(kiln, {"op": "mesh_unshare", "target": "M"})
    assert unshared["changed"] is True
    assert unshared["users_before"] == 2
    fixed2 = op(kiln, {"op": "transform_mirror_normalize", "target": "M"})
    assert fixed2["changed"] is True


def test_placement_audit_ground_snap_align_distribute(kiln):
    kiln.reset()
    _cube(kiln, "Float", size=2.0, at=[0, 5, 0])   # gap 4 above ground
    _cube(kiln, "Sunk", size=2.0, at=[10, 0, 0])   # sunk 1 below
    audit = op(kiln, {"op": "placement_audit", "ground_y": 0})
    kinds = {(i["node"], i["issue"]) for i in audit["issues"]}
    assert ("Float", "floating") in kinds
    assert ("Sunk", "sunk_below_ground") in kinds
    snapped = op(kiln, {"op": "object_ground_snap", "target": "Float"})
    assert snapped["gap_before"] == pytest.approx(4.0)
    assert snapped["gap_after"] == pytest.approx(0.0, abs=1e-6)
    aligned = op(kiln, {"op": "object_align_bounds", "target": "Sunk",
                        "reference": "Float", "axis": "y", "mode": "min"})
    assert aligned["residual"] == pytest.approx(0.0, abs=1e-6)
    # Distribution: uneven centers 0, 1, 10 -> even 0, 5, 10.
    kiln.reset()
    for name, x in (("P", 0), ("Q", 1), ("R", 10)):
        _cube(kiln, name, size=1.0, at=[x, 0.5, 0])
    dist = op(kiln, {"op": "object_distribute",
                     "targets": ["P", "Q", "R"], "axis": "x"})
    assert dist["spacing_std_before"] > 1.0
    assert dist["spacing_std_after"] == pytest.approx(0.0, abs=1e-5)
    assert dist["spacing_mean_after"] == pytest.approx(5.0)


def test_reparent_preserve_world_and_shear_refusal(kiln):
    kiln.reset()
    _cube(kiln, "Parent", size=1.0, at=[10, 0, 0])
    kiln.op({"op": "set_rotation", "target": "Parent", "rotation": [0, 90, 0]})
    _cube(kiln, "Child", size=2.0, at=[0, 1, 0])
    before = op(kiln, {"op": "world_bounds_report", "target": "Child"})
    moved = op(kiln, {"op": "reparent_preserve_world",
                      "target": "Child", "parent": "Parent"})
    assert moved["world_matrix_deviation"] < 1e-4
    after = op(kiln, {"op": "world_bounds_report", "target": "Child"})
    assert after["bounds"]["center"] == pytest.approx(before["bounds"]["center"],
                                                      abs=1e-4)
    # Cycle creation refused by name.
    with pytest.raises(OpFailed, match="cycle"):
        kiln.op({"op": "reparent_preserve_world",
                 "target": "Parent", "parent": "Child"})
    # Shear: non-uniform parent scale + rotated child cannot decompose.
    kiln.reset()
    _cube(kiln, "Squash", size=1.0, at=[0, 0, 0])
    kiln.op({"op": "set_scale", "target": "Squash", "scale": [2, 1, 1]})
    _cube(kiln, "Tilted", size=1.0, at=[5, 0, 0])
    kiln.op({"op": "set_rotation", "target": "Tilted", "rotation": [0, 0, 45]})
    with pytest.raises(OpFailed, match="shear"):
        kiln.op({"op": "reparent_preserve_world",
                 "target": "Tilted", "parent": "Squash"})


def test_origin_offset_and_naming(kiln):
    kiln.reset()
    _cube(kiln, "Box", size=2.0, at=[0, 1, 0])
    off = op(kiln, {"op": "origin_offset_report", "target": "Box"})
    assert off["centroid_offset"] == pytest.approx(0.0, abs=1e-6)
    assert off["origin_inside_bbox"] is True
    assert off["signed_volume"] == pytest.approx(8.0)
    naming = op(kiln, {"op": "naming_audit"})
    assert naming["clean"] is True
    with pytest.raises(OpFailed, match="no node"):
        kiln.op({"op": "origin_offset_report", "target": "Nope"})
    with pytest.raises(OpFailed, match="at least 3"):
        kiln.op({"op": "object_distribute", "targets": ["Box"], "axis": "x"})
    with pytest.raises(OpFailed, match="density"):
        kiln.op({"op": "subtree_mass_report", "density": 0})
