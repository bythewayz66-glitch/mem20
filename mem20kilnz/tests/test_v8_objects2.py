"""v8 slice 6 — objects & transforms round 2.

Re-audit strong/possible candidates (15 left) inspected against the
v7 slice 9 surface: collection exporter/importer add/remove, ocean
bake, hair-curve adds, paths update, shaderfx stack, subdivision_set,
holdout clear, forcefield toggle, lightprobe add are CRUD/toggles/
gestures or other domains' state — struck (TODO.md). The measurable
territory underneath ships: export manifest, light-probe coverage,
instance realization, scale bake, transform reset, grid snap,
copy-transform, census/inheritance/dependency/pivot/proximity/
alignment audits, composed round-2 audit/repair.
15 new own-design ops: 1497 -> 1497, AI-only 1212 -> 1227.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

OPS = (
    "object_type_census_report", "transform_inheritance_report",
    "object_dependency_report", "pivot_orientation_report",
    "object_proximity_report", "object_alignment_audit",
    "export_manifest_report", "light_probe_coverage_report",
    "object_round2_audit", "instance_realize_solve",
    "object_scale_bake_solve", "transform_reset_solve",
    "object_grid_snap_solve", "object_copy_transform_solve",
    "object_round2_repair_pass",
)


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _cube(kiln, name, size=2.0, at=None):
    kiln.op({"op": "create", "primitive": "cube", "name": name,
             "size": [size, size, size]})
    if at is not None:
        kiln.op({"op": "set_translation", "target": name, "translation": at})


def test_op_surface(kiln):
    assert kiln.ping()["ops"] == 1497
    names = kiln.op_names()
    for n in OPS:
        assert n in names


def test_census_dependency_manifest(kiln):
    kiln.reset()
    _cube(kiln, "A", at=[0, 1, 0])
    _cube(kiln, "B", at=[5, 1, 0])
    census = op(kiln, {"op": "object_type_census_report"})
    assert census["by_type"]["mesh"] == 2
    assert census["total_node_faces"] == 12
    dep = op(kiln, {"op": "object_dependency_report", "target": "A"})
    kinds = {d["kind"] for d in dep["nodes"][0]["dependencies"]}
    assert "mesh" in kinds
    assert dep["dangling_count"] == 0
    manifest = op(kiln, {"op": "export_manifest_report"})
    assert manifest["mesh_nodes"] == 2
    assert manifest["vertices"] == 16
    assert manifest["estimated_payload_bytes"] > 0
    with pytest.raises(OpFailed):
        kiln.op({"op": "object_dependency_report", "target": "Nope"})


def test_inheritance_mirror_and_pivot(kiln):
    kiln.reset()
    _cube(kiln, "Parent", at=[0, 1, 0])
    _cube(kiln, "Child", at=[3, 1, 0])
    kiln.op({"op": "parent", "target": "Child", "parent": "Parent"})
    kiln.op({"op": "set_scale", "target": "Parent", "scale": [-1, 1, 1]})
    inh = op(kiln, {"op": "transform_inheritance_report"})
    rows = {r["name"]: r for r in inh["nodes"]}
    assert rows["Child"]["mirrored_world"] is True
    assert rows["Child"]["mirror_inherited"] is True
    assert inh["inherited_mirror_nodes"] >= 1
    # Elongated box: principal axis along x, pivot aligned.
    kiln.reset()
    kiln.op({"op": "create", "primitive": "cube", "name": "Bar",
             "size": [6, 1, 1]})
    kiln.op({"op": "set_translation", "target": "Bar",
             "translation": [0, 0.5, 0]})
    piv = op(kiln, {"op": "pivot_orientation_report", "target": "Bar"})
    assert piv["closest_axis"] == "x"
    assert piv["closest_axis_angle_deg"] == pytest.approx(0.0, abs=1.0)
    assert piv["principal_variance_fraction"] > 0.8
    assert piv["aligned"] is True


def test_proximity_alignment(kiln):
    kiln.reset()
    for i, x in enumerate([0, 3, 6]):
        _cube(kiln, f"C{i}", size=1.0, at=[x, 0.5, 0])
    _cube(kiln, "Far", size=1.0, at=[100, 0.5, 0])
    prox = op(kiln, {"op": "object_proximity_report",
                     "near_gap": 2.5, "isolated_gap": 10.0})
    assert prox["near_pair_count"] == 2
    assert prox["isolated_count"] == 1
    align = op(kiln, {"op": "object_alignment_audit"})
    assert align["collinear"] is True
    assert align["coplanar"] is True
    with pytest.raises(OpFailed):
        kiln.op({"op": "object_proximity_report", "isolated_gap": 0})


def test_light_probe_coverage(kiln):
    kiln.reset()
    _cube(kiln, "A", at=[0, 1, 0])
    kiln.op({"op": "light_add", "type": "point", "name": "Lamp", "intensity": 100.0})
    kiln.op({"op": "set_translation", "target": "Lamp",
             "translation": [0, 5, 0]})
    probe = op(kiln, {"op": "light_probe_coverage_report",
                      "points": [[0, 1, 0], [50, 1, 0]],
                      "threshold": 0.001})
    assert probe["probe_count"] == 2
    assert probe["probes"][0]["irradiance_estimate"] > \
        probe["probes"][1]["irradiance_estimate"]
    assert probe["coverage_fraction"] >= 0.5


def test_realize_scale_bake_reset_snap_copy(kiln):
    kiln.reset()
    _cube(kiln, "A", at=[0.03, 1, 0])
    kiln.op({"op": "duplicate", "target": "A", "name": "B"})
    kiln.op({"op": "set_translation", "target": "B", "translation": [5, 1, 0]})
    sharing = op(kiln, {"op": "instance_sharing_report"})
    assert len(sharing["shared_meshes"]) >= 1
    realized = op(kiln, {"op": "instance_realize_solve"})
    assert realized["realized_count"] == 1
    assert realized["bounds_deviation"] == pytest.approx(0.0, abs=1e-6)
    # Scale bake preserves bounds, resets scale.
    kiln.op({"op": "set_scale", "target": "A", "scale": [2, 1, 1]})
    before = op(kiln, {"op": "world_bounds_report", "target": "A"})
    baked = op(kiln, {"op": "object_scale_bake_solve", "target": "A"})
    assert baked["bounds_deviation"] == pytest.approx(0.0, abs=1e-5)
    after = op(kiln, {"op": "world_bounds_report", "target": "A"})
    assert after["bounds"]["size"] == pytest.approx(before["bounds"]["size"])
    # Grid snap moves the near-grid origin exactly onto the grid.
    snap = op(kiln, {"op": "object_grid_snap_solve", "target": "A",
                     "grid": 1.0})
    assert snap["nodes"][0]["origin_after"][0] == pytest.approx(0.0)
    # Reset dry-run measures without moving; real reset moves.
    dry = op(kiln, {"op": "transform_reset_solve", "target": "B",
                    "dry_run": True})
    assert dry["origin_displacement"] == pytest.approx(5.0, abs=0.6)
    bounds = op(kiln, {"op": "world_bounds_report", "target": "B"})
    assert bounds["bounds"]["center"][0] == pytest.approx(5.0)
    # Copy transform from B to A.
    copied = op(kiln, {"op": "object_copy_transform_solve",
                       "target": "A", "source": "B"})
    assert copied["after"]["translation"][0] == pytest.approx(5.0)
    with pytest.raises(OpFailed):
        kiln.op({"op": "object_copy_transform_solve",
                 "target": "A", "source": "A"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "object_grid_snap_solve", "grid": 0})


def test_round2_audit_repair(kiln):
    kiln.reset()
    _cube(kiln, "A", at=[0.02, 1, 0])
    kiln.op({"op": "duplicate", "target": "A", "name": "B"})
    kiln.op({"op": "set_translation", "target": "B",
             "translation": [4.01, 1, 0]})
    audit = op(kiln, {"op": "object_round2_audit"})
    assert "issue_count" in audit
    repair = op(kiln, {"op": "object_round2_repair_pass",
                       "grid": 1.0, "snap_tolerance": 0.05})
    actions = {a["action"] for a in repair["actions"]}
    assert "realize_instances" in actions
    assert "grid_snap" in actions
    bounds = op(kiln, {"op": "world_bounds_report", "target": "A"})
    assert bounds["bounds"]["center"][0] == pytest.approx(0.0, abs=1e-6)
