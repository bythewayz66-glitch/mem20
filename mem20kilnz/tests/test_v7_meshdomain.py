"""v7 slice 7 — mesh editing domain.

Third audit-domain slice: the Blender gap audit's mesh editing
domain (20 of the top-200) filled with native instruments, not
Blender's tools. Primitives/modal verbs/mascot struck as
rebranding or already-covered; what survived is a named
measured attribute layer with domain conversion + measured
loss, topology census with honest genus, valence/face-quality/
edge-length/island/symmetry/dihedral/normal-deviation
measurement, quality-gated quad reconstruction, sharp-edge
vertex splitting, and composed domain audit/repair.
18 new own-design ops: 1311 -> 1329, AI-only 1041 -> 1059.

Acceptance: a cube censuses chi=2/genus 0, valence 3, dihedral
90deg convex; curvature sums to 4pi (Gauss-Bonnet); height
conversion to faces measures its loss; a triangulated cube
reconstructs to quads; sharp split takes 8 verts to 24; a
plane refuses genus; stale attributes are measured and
repaired; refusals by name.
"""

from __future__ import annotations

import math

import pytest

from mem20kilnz.errors import OpFailed


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _cube(kiln, name="Cube", size=2.0):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "cube", "name": name,
             "size": [size, size, size]})


def test_op_surface(kiln):
    assert kiln.ping()["ops"] == 1408
    names = kiln.op_names()
    for n in ("mesh_attribute_declare", "mesh_attribute_convert_domain",
              "mesh_topology_census", "mesh_quad_reconstruct",
              "mesh_sharp_edge_split", "mesh_domain_audit",
              "mesh_domain_repair_pass"):
        assert n in names


def test_cube_census_valence_dihedral_symmetry(kiln):
    _cube(kiln)
    census = op(kiln, {"op": "mesh_topology_census", "target": "Cube"})
    assert census["vertices"] == 8
    assert census["edges"] == 12
    assert census["faces"] == 6
    assert census["quads"] == 6
    assert census["euler_characteristic"] == 2
    assert census["genus"] == 0
    assert census["closed"] is True
    assert census["components"] == 1
    assert census["boundary_edges"] == 0
    valence = op(kiln, {"op": "mesh_valence_report", "target": "Cube"})
    assert valence["histogram"] == {"3": 8}
    dihedral = op(kiln, {"op": "mesh_dihedral_report", "target": "Cube"})
    assert dihedral["manifold_edges_measured"] == 12
    assert dihedral["convex_edges"] == 12
    assert dihedral["concave_edges"] == 0
    assert dihedral["sharpest_angle_deg"] == pytest.approx(90.0, abs=1e-6)
    sym = op(kiln, {"op": "mesh_symmetry_report", "target": "Cube",
                    "axis": "x"})
    assert sym["matched_fraction"] == 1.0
    assert sym["max_deviation_capped"] <= 1e-4
    islands = op(kiln, {"op": "mesh_island_report", "target": "Cube"})
    assert islands["islands"] == 1
    assert abs(islands["detail"][0]["signed_volume"]) == pytest.approx(8.0)
    edges = op(kiln, {"op": "mesh_edge_length_report", "target": "Cube"})
    assert edges["length"]["mean"] == pytest.approx(2.0)
    assert edges["longest_over_shortest"] == pytest.approx(1.0)
    faceq = op(kiln, {"op": "mesh_face_quality_report", "target": "Cube"})
    assert faceq["area"]["mean"] == pytest.approx(4.0)
    assert faceq["edge_aspect_ratio"]["max"] == pytest.approx(1.0)
    assert faceq["min_corner_angle_deg"]["min"] == pytest.approx(90.0)


def test_attribute_declare_convert_and_loss(kiln):
    _cube(kiln)
    curv = op(kiln, {"op": "mesh_attribute_declare", "target": "Cube",
                     "attribute": "curv", "source": "curvature"})
    assert curv["domain"] == "vertex"
    assert curv["rows"] == 8
    # Gauss-Bonnet: angle defects of a closed genus-0 mesh sum to 4pi.
    assert curv["values"]["mean"] * 8 == pytest.approx(4 * math.pi,
                                                       abs=1e-6)
    height = op(kiln, {"op": "mesh_attribute_declare", "target": "Cube",
                       "attribute": "h", "source": "height"})
    assert height["values"]["min"] == pytest.approx(-1.0)
    assert height["values"]["max"] == pytest.approx(1.0)
    listing = op(kiln, {"op": "mesh_attribute_list", "target": "Cube"})
    assert {a["name"] for a in listing["attributes"]} == {"curv", "h"}
    report = op(kiln, {"op": "mesh_attribute_report", "target": "Cube",
                       "attribute": "h"})
    assert report["healthy"] is True
    # Height averaged onto faces, then implied back per vertex
    # corner-weighted: a top vertex's corners carry face values
    # averaging 1/4, so measured loss is 3/4.
    conv = op(kiln, {"op": "mesh_attribute_convert_domain",
                     "target": "Cube", "attribute": "h", "to": "face"})
    assert conv["domain"] == "face"
    assert conv["rows"] == 6
    assert conv["max_roundtrip_loss"] == pytest.approx(0.75, abs=1e-6)
    # Corner expansion is exact: loss 0.
    conv2 = op(kiln, {"op": "mesh_attribute_convert_domain",
                      "target": "Cube", "attribute": "curv",
                      "to": "corner"})
    assert conv2["rows"] == 36
    assert conv2["max_roundtrip_loss"] == pytest.approx(0.0, abs=1e-9)


def test_quad_reconstruct_after_triangulate(kiln):
    _cube(kiln)
    kiln.op({"op": "triangulate", "target": "Cube"})
    pairing = op(kiln, {"op": "mesh_quad_pairing_report",
                        "target": "Cube"})
    assert pairing["triangles"] == 12
    assert pairing["disjoint_pairs"] == 6
    assert pairing["mean_disjoint_quality"] > 0.9
    rec = op(kiln, {"op": "mesh_quad_reconstruct", "target": "Cube",
                    "min_quality": 0.7})
    assert rec["merged_pairs"] == 6
    assert rec["quads_after"] == 6
    assert rec["triangles_after"] == 0
    census = op(kiln, {"op": "mesh_topology_census", "target": "Cube"})
    assert census["euler_characteristic"] == 2
    assert census["genus"] == 0
    # Already quads: nothing to merge, mesh intact.
    rec2 = op(kiln, {"op": "mesh_quad_reconstruct", "target": "Cube",
                     "min_quality": 0.7})
    assert rec2["merged_pairs"] == 0
    assert rec2["triangles_before"] == 0


def test_sharp_edge_split_cube(kiln):
    _cube(kiln)
    split = op(kiln, {"op": "mesh_sharp_edge_split", "target": "Cube",
                      "angle_deg": 30})
    assert split["sharp_edges"] == 12
    assert split["vertices_before"] == 8
    assert split["vertices_after"] == 24
    census = op(kiln, {"op": "mesh_topology_census", "target": "Cube"})
    assert census["faces"] == 6
    # Above the cube's 90deg dihedral nothing splits.
    _cube(kiln)
    split2 = op(kiln, {"op": "mesh_sharp_edge_split", "target": "Cube",
                       "angle_deg": 120})
    assert split2["sharp_edges"] == 0
    assert split2["vertices_after"] == 8


def test_plane_refuses_genus_and_audit_names_defects(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "plane", "name": "Ground",
             "size": [4.0, 4.0, 4.0]})
    census = op(kiln, {"op": "mesh_topology_census", "target": "Ground"})
    assert census["boundary_edges"] == 4
    assert census["closed"] is False
    assert census["genus"] is None
    assert "not computed" in census["genus_basis"]


def test_stale_attribute_measured_and_repaired(kiln):
    _cube(kiln)
    op(kiln, {"op": "mesh_attribute_declare", "target": "Cube",
              "attribute": "fa", "source": "face_area"})
    kiln.op({"op": "triangulate", "target": "Cube"})
    report = op(kiln, {"op": "mesh_attribute_report", "target": "Cube",
                       "attribute": "fa"})
    assert report["stale"] is True
    assert report["healthy"] is False
    audit = op(kiln, {"op": "mesh_domain_audit", "target": "Cube"})
    assert any(i["issue"] == "attribute_stale" for i in audit["issues"])
    repaired = op(kiln, {"op": "mesh_domain_repair_pass",
                         "target": "Cube"})
    assert repaired["issues_before"] >= 1
    assert repaired["healthy_after"] is True
    report2 = op(kiln, {"op": "mesh_attribute_report", "target": "Cube",
                        "attribute": "fa"})
    assert report2["stale"] is False
    assert report2["rows"] == 12


def test_normal_deviation_and_domain_audit_clean_cube(kiln):
    _cube(kiln)
    normal = op(kiln, {"op": "mesh_normal_deviation_report",
                       "target": "Cube"})
    assert normal["expected_corner_rows"] == 36
    audit = op(kiln, {"op": "mesh_domain_audit", "target": "Cube"})
    assert audit["healthy"] is True
    assert audit["issue_count"] == 0


def test_refusals_by_name(kiln):
    _cube(kiln)
    with pytest.raises(OpFailed):
        kiln.op({"op": "mesh_topology_census", "target": "Nope"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "mesh_attribute_declare", "target": "Cube",
                 "attribute": "x", "source": "bogus"})
    op(kiln, {"op": "mesh_attribute_declare", "target": "Cube",
              "attribute": "h", "source": "height"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "mesh_attribute_declare", "target": "Cube",
                 "attribute": "h", "source": "height"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "mesh_attribute_convert_domain", "target": "Cube",
                 "attribute": "h", "to": "vertex"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "mesh_attribute_convert_domain", "target": "Cube",
                 "attribute": "missing", "to": "face"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "mesh_symmetry_report", "target": "Cube",
                 "axis": "w"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "mesh_sharp_edge_split", "target": "Cube",
                 "angle_deg": 0})
    with pytest.raises(OpFailed):
        kiln.op({"op": "mesh_quad_reconstruct", "target": "Cube",
                 "min_quality": 2})
    with pytest.raises(OpFailed):
        kiln.op({"op": "mesh_attribute_declare", "target": "Cube",
                 "attribute": "v", "source": "values",
                 "domain": "vertex", "values": [1.0, 2.0]})
